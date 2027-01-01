#pragma once
// block: one leaf's rows held as their serialised bytes.
//
// A block's bytes are exactly what `rows::lex_t` (lex::vector<lex::vector<lex::scalar>>)
// holds for the same rows, so a saved leaf is the block's bytes unchanged and a database
// written before blocks existed reads as blocks. Nothing is kept per row: no scalars, no
// heap objects. Rows are unordered; insert appends and erase rewrites the bytes.
//
// There are no column prefixes: the bytes are exactly rows::lex_t, with no prefix list in them.
// Turning prefix compression on (PREFIX_COMPRESSION_PLAN.md, phase 4) would add a prefix list and
// need a format version; it is not planned (the audit found 0.7% of value bytes from ranges, under
// the plan's 5% gate). In memory the bytes are a plain std::string with a row count and a
// block_summary kept up to date; none of that is written to a file.
#include "row.h"
#include "container.h"
#include <algorithm>
#include <iterator>
#include <numeric>
#include <cstdint>
#include <cstring>
#include <unordered_set>
#include <vector>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace qtl {

// A read-only view of one row of a block. Cheap to hold; expand() builds the rows' scalars.
class row_cursor {
public:
  using lex_t = row::lex_t;
  explicit row_cursor(lex_t r) : r_(std::move(r)) {}
  // The row as the engine and the evaluator see it. A scalar read out of the bytes only
  // views them (lex::string(string_view) does not copy), so each one is copied into a
  // scalar that owns its bytes: the row must outlive the block, the cursor and a split.
  static lex::scalar own(const lex::scalar &viewed){ return lex::scalar(lex::string(viewed)); }
  row expand() const {
    row ret;
    for( auto it = r_.begin(), e = r_.end(); it != e; ++it ){ ret.push_back(own(*it)); }
    return ret;
  }
  // the i'th column; a row with fewer columns has none
  std::optional<lex::scalar> column(std::size_t i) const {
    std::size_t n = 0;
    for( auto it = r_.begin(), e = r_.end(); it != e; ++it, ++n ){
      if( n == i ){ return own(*it); }
    }
    return std::nullopt;
  }
  std::size_t size() const {
    std::size_t n = 0;
    for( auto it = r_.begin(), e = r_.end(); it != e; ++it ){ ++n; }
    return n;
  }
  // calls f(column, encoded bytes) for every column of the row, without expanding it or copying the bytes:
  // the view points into the block's buffer
  template<class F>
  void for_each_column(F f) const {
    std::size_t n = 0;
    for( auto it = r_.begin(), e = r_.end(); it != e; ++it, ++n ){ const auto x = *it; f(n, std::string_view(x._this._this)); }
  }
  // the encoded bytes of column i (a view into the block's buffer), if the row has that column
  std::optional<std::string_view> column_view(std::size_t i) const {
    std::size_t n = 0;
    for( auto it = r_.begin(), e = r_.end(); it != e; ++it, ++n ){ if( n == i ){ const auto x = *it; return std::string_view(x._this._this); } }
    return std::nullopt;
  }
  const lex_t &bytes() const { return r_; }
private:
  lex_t r_;
};

// What is known about a leaf's rows without reading them one by one (DESIGN_NOTES.md section 14d,
// "aggregate caching"). A whole-leaf answer to a query, or an aggregate over a leaf that the query
// covers entirely, reads this instead of the rows.
//
//   HOOK for SUM, AVG, VARIANCE (not implemented): add per-column statistics here, for the
//   columns that hold numbers: n, sum and, for variance, the mean and M2 of Welford's
//   algorithm. combine() below is where two summaries merge (Chan's formula for mean and M2: n=na+nb,
//   mean=(na*ma+nb*mb)/n, M2=M2a+M2b+(ma-mb)^2*na*nb/n); interior nodes would combine their children.
//   Invalidation: block::insert can update a summary incrementally (count, sum, min, max, Welford);
//   block::erase cannot subtract min, max or M2, so it drops the summary and it is recomputed from the
//   rows on the next request (as min_columns already does). A stored '' is a value: it counts when
//   the query matches it; whether it takes part in SUM is the owner's call, not made yet.
struct block_summary {
  std::size_t count = 0;                                              // rows
  std::size_t min_cols = std::numeric_limits<std::size_t>::max();     // the fewest columns in any row
  // For each column, the smallest and largest encoded value among the rows that HAVE that column; none
  // if no row does. Encoded bytes compare in value order, so these are the column's range in this leaf.
  // A query narrows the leaf's path ranges by them: a leaf with no lower bound on a column but a smallest
  // value of 0 is, for the predicate, a leaf that starts at 0.
  std::vector<std::optional<std::string>> lo, hi;
  static block_summary combine(const block_summary &a, const block_summary &b){
    block_summary r;
    r.count = a.count + b.count;
    r.min_cols = std::min(a.min_cols, b.min_cols);
    const std::size_t n = std::max(a.lo.size(), b.lo.size());
    r.lo.resize(n); r.hi.resize(n);
    for( std::size_t c=0;c<n;++c ){
      auto pick = [&](const std::vector<std::optional<std::string>> &x, const std::vector<std::optional<std::string>> &y, bool smaller) -> std::optional<std::string> {
        const std::optional<std::string> *p = c < x.size() ? &x[c] : nullptr, *q = c < y.size() ? &y[c] : nullptr;
        if( !p || !*p ){ return q ? *q : std::optional<std::string>(); }
        if( !q || !*q ){ return *p; }
        return smaller ? std::min(**p, **q) : std::max(**p, **q);
      };
      r.lo[c] = pick(a.lo, b.lo, true);
      r.hi[c] = pick(a.hi, b.hi, false);
    }
    return r;
  }
  // takes one value of column c into the range
  void note(std::size_t c, std::string_view v){
    if( lo.size() <= c ){ lo.resize(c+1); hi.resize(c+1); }
    if( !lo[c] || v < std::string_view(*lo[c]) ){ lo[c] = std::string(v); }
    if( !hi[c] || v > std::string_view(*hi[c]) ){ hi[c] = std::string(v); }
  }
};

// A leaf's rows. The block owns its bytes as a plain std::string: no shared_ptr, no virtual function,
// no pointer into itself, so memory comes from operator new and goes back through (sized) operator
// delete, and an allocator that routes operator new into a mapped file serves it unchanged. Nothing in
// a const member writes to the block: the row count and the summary are kept up to date by insert,
// erase and split, and adoption computes them once, so a reader that only reads dirties no page.
//
// A query BORROWS the block (it iterates over a view of the bytes, never a copy), so the store must
// not be modified while a query is reading it: insert and erase move the bytes. generation() changes
// on every modification and the search checks it, so a violation is an exception, not stale memory.
class block {
public:
  using lex_t = rows::lex_t;
  block() = default;
  explicit block(const rows &rs){ for( auto const &r : rs ){ insert(r); } }
  // adopt serialised bytes (a loaded leaf): one copy, then one pass for the count and the summary
  explicit block(const lex_t &bytes) : bytes_(lex::string::_string(bytes)) {
    recompute_summary();
  }

  std::size_t size() const { return n_; }
  bool empty() const { return n_ == 0; }
  // What is known about the rows without reading them. A leaf may be accepted whole for a predicate that
  // reads column k only if no row has k or fewer columns: such a row gives U however the ranges look.
  const block_summary &summary() const { return summary_; }
  std::size_t min_columns() const { return summary_.min_cols; }
  // the smallest and largest encoded value of column c among the rows that have it, if any row does
  std::optional<std::pair<std::string_view, std::string_view>> column_range(std::size_t c) const {
    if( c >= summary_.lo.size() || !summary_.lo[c] ){ return std::nullopt; }
    return std::make_pair(std::string_view(*summary_.lo[c]), std::string_view(*summary_.hi[c]));
  }
  std::size_t columns_seen() const { return summary_.lo.size(); }

  // ---- order: a sorted part followed by an unsorted tail -------------------------------------------------
  // Rows are numbered 0 .. size()-1 in buffer order. The first sorted_rows() of them are sorted; the rest, the
  // tail, are in the order they arrived. Rows compare column by column on their encoded bytes, a row that is
  // the beginning of a longer one coming first (so a row without columns is the smallest). insert appends to
  // the tail, and merges it into the sorted part when it has grown past a fraction of the block, so an insert
  // changes only the end of the buffer except at a merge, which rewrites it. The saved form is the same
  // whatever the order (any order is a valid leaf); a leaf adopted from a file starts with everything in the
  // tail, and sorted_rows() is not saved.
  inline static bool auto_merge = true;                      // off: only merge() merges
  static constexpr std::size_t merge_min_tail = 64;          // never merge a tail this short
  static constexpr std::size_t merge_fraction = 16;          // merge when the tail passes a sixteenth of the sorted part (a quarter until 2026-12-29: DESIGN_NOTES 66c)
  std::size_t sorted_rows() const { return sorted_; }
  std::size_t tail_rows() const { return n_ - sorted_; }
  // row i as a cursor; i < size()
  row_cursor row_at(std::size_t i) const { return row_cursor(row::lex_t(row_bytes(i))); }
  // the encoded bytes of column c of row i (a view into the buffer), if that row has the column
  std::optional<std::string_view> column(std::size_t i, std::size_t c) const { return row_at(i).column_view(c); }
  // the first row of the SORTED part whose column 0 is not below key / is above key (sorted_rows() if none);
  // a row without column 0 is below every key. key is the encoded bytes of the value.
  std::size_t lower(std::string_view key) const { return bound(key, false); }
  std::size_t upper(std::string_view key) const { return bound(key, true); }
  // the same on column col, within rows [lo, hi) of the sorted part, which must all agree on columns 0 to col-1 (see bound_in)
  std::size_t lower_in(std::size_t col, std::string_view key, std::size_t lo, std::size_t hi) const { return bound_in(col, key, false, lo, hi); }
  std::size_t upper_in(std::size_t col, std::string_view key, std::size_t lo, std::size_t hi) const { return bound_in(col, key, true, lo, hi); }
  std::size_t lower(const lex::scalar &key) const { return lower(std::string_view(key._this._this)); }
  std::size_t upper(const lex::scalar &key) const { return upper(std::string_view(key._this._this)); }
  std::uint64_t generation() const { return generation_; }
  // the encoded bytes (exactly what rows::lex_t holds for these rows), without copying
  std::string_view raw() const { return bytes_; }
  // the same bytes as a lex_t that owns a copy (for saving)
  lex_t bytes() const { return lex_t(lex::raw(bytes_)); }
  // the bytes as a lex_t that only views them; valid while the block is neither modified nor destroyed
  lex_t view() const { std::string_view sv(bytes_); return lex_t(sv); }

  // Writes the row straight into the buffer: each column's bytes and its terminator, then the row's. No
  // lex_t, no string and no scalar is built, so nothing is allocated except the buffer's own growth.
  void insert(const row &r){
    offsets_.push_back(bytes_.size());
    encode_row(bytes_, r);
    bytes_ += row_end();
    ++n_;
    ++summary_.count;
    summary_.min_cols = std::min(summary_.min_cols, r.size());
    for( std::size_t c=0;c<r.size();++c ){ summary_.note(c, std::string_view(r[c]._this._this)); }
    ++generation_;
    if( auto_merge && tail_rows() > merge_min_tail && tail_rows() > sorted_ / merge_fraction ){ merge(); }
  }

  // Removes every row equal to r; returns how many. Rows are compared as encoded bytes (no row is
  // expanded), and the survivors are moved down in place.
  std::size_t erase(const row &r){
    std::string key; encode_row(key, r);
    return erase_matching([&](std::string_view e){ return e == key; });
  }
  // Removes every row equal to any of rs, in one pass over the block (erasing them one by one is
  // quadratic). Returns how many rows went.
  std::size_t erase_rows(const std::vector<row> &rs){
    std::string buf;                                     // every key in one buffer, then sorted views of them
    std::vector<std::pair<std::size_t,std::size_t>> spans; spans.reserve(rs.size());
    for( auto const &r : rs ){ const std::size_t a = buf.size(); encode_row(buf, r); spans.emplace_back(a, buf.size() - a); }
    std::vector<std::string_view> keys; keys.reserve(spans.size());
    for( auto &sp : spans ){ keys.emplace_back(buf.data() + sp.first, sp.second); }
    std::sort(keys.begin(), keys.end());
    return erase_matching([&](std::string_view e){ return std::binary_search(keys.begin(), keys.end(), e); });
  }

  class const_iterator {
  public:
    using inner = lex_t::const_iterator;
    const_iterator(inner i) : i_(i) {}
    row_cursor operator*(){ return row_cursor(*i_); }
    const_iterator &operator++(){ ++i_; return *this; }
    bool operator!=(const const_iterator &o) const { return i_ != o.i_; }
  private:
    inner i_;
  };
  // The iterators point into bytes_ itself (not into the temporary view), so they stay valid until the
  // block is modified.
  const_iterator begin() const { return const_iterator(view().begin()); }
  const_iterator end()   const { return const_iterator(view().end()); }
  // an iterator at row i (end() if i == size()); rows are handed out from there in buffer order
  const_iterator cursor_at(std::size_t i) const {
    if( i >= n_ ){ return end(); }
    const std::string_view rest(bytes_.data() + offsets_[i], bytes_.size() - offsets_[i]);
    return const_iterator(lex_t(rest).begin());
  }

  rows expand() const {
    rows ret;
    for( auto c : *this ){ ret.push_back(c.expand()); }
    return ret;
  }

  // Partition by `lower`: rows for which it is true go to the first block, the rest to the
  // second. The caller passes the router's rule (store::below) so insert, delete and split
  // cannot disagree. This block is not changed.
  template<class F>
  std::pair<block, block> split(F lower) const {
    std::pair<block, block> ret;
    lex_t v = view();
    std::size_t idx = 0;
    for( auto it = v.begin(), e = v.end(); it != e; ++it, ++idx ){
      row_cursor c(*it);
      (lower(c.expand()) ? ret.first : ret.second).append_framed(std::string_view(it.p, it.e1 - it.p), c, idx < sorted_);
    }
    ret.first.sorted_distinct_ = ret.second.sorted_distinct_ = sorted_distinct_;
    return ret;
  }
  // Split on column 0 using the sorted part: the rows of the sorted part below the boundary are a run of bytes, found by
  // binary search, and are copied as one piece (the rest of the sorted part likewise), so the work is the copying and one
  // pass over the offsets, not a walk through every row's columns. Only the tail is decided row by row. `at` is the
  // boundary's value as encoded bytes; rows whose column 0 equals it go low if `equal_goes_low` (a boundary just above the
  // value), else high (just below it); a row without column 0 goes low. This block is not changed.
  // The halves inherit this block's summary ranges and fewest-columns count with their own row counts, except column 0,
  // which is exact (below): a range that is too wide only prunes less (it is tightened by the next recompute), never wrongly,
  // and a fewest-columns count that is too small only withholds the whole-leaf shortcut. The other split functions give
  // exact summaries.
  std::pair<block, block> split_sorted_column0(std::string_view at, bool equal_goes_low) const {
    std::pair<block, block> ret;
    const std::size_t k = equal_goes_low ? upper(at) : lower(at);          // rows [0, k) of the sorted part go low
    auto copy_run = [&](block &dst, std::size_t a, std::size_t b){          // rows [a, b) of the sorted part, as one piece
      if( a >= b ){ return; }
      const std::size_t from = offsets_[a], to = b < n_ ? offsets_[b] : bytes_.size();
      const std::size_t base = dst.bytes_.size();
      dst.bytes_.append(bytes_.data() + from, to - from);
      dst.offsets_.reserve(dst.offsets_.size() + (b - a));
      for( std::size_t i = a; i < b; ++i ){ dst.offsets_.push_back(base + (offsets_[i] - from)); }
      dst.n_ += b - a;
    };
    copy_run(ret.first, 0, k);
    copy_run(ret.second, k, sorted_);
    ret.first.sorted_ = ret.first.n_;
    ret.second.sorted_ = ret.second.n_;
    ret.first.sorted_distinct_ = ret.second.sorted_distinct_ = sorted_distinct_;
    // Column 0 of each half is known exactly, for nothing: the sorted part is ordered by it, so a run's smallest and largest
    // values are those of its first and last rows that have the column, and each tail row's column 0 is read to place it.
    // (Without this a leaf of one value would no longer look like a point range, and the whole-leaf shortcut,
    // which needs it, would be lost after a fast split: store 55.)
    std::optional<std::string_view> lo0[2], hi0[2];                          // [0] the low half, [1] the high half
    auto first_c0 = [&](std::size_t a, std::size_t b){ for( std::size_t i = a; i < b; ++i ){ if( auto c = row_at(i).column_view(0) ){ return c; } } return std::optional<std::string_view>(); };
    auto last_c0  = [&](std::size_t a, std::size_t b){ for( std::size_t i = b; i > a; --i ){ if( auto c = row_at(i-1).column_view(0) ){ return c; } } return std::optional<std::string_view>(); };
    lo0[0] = first_c0(0, k);       hi0[0] = last_c0(0, k);
    lo0[1] = first_c0(k, sorted_); hi0[1] = last_c0(k, sorted_);
    for( std::size_t i = sorted_; i < n_; ++i ){                            // the tail, row by row
      const auto c0 = row_at(i).column_view(0);
      const bool low = !c0 || (equal_goes_low ? *c0 <= at : *c0 < at);
      block &dst = low ? ret.first : ret.second;
      dst.offsets_.push_back(dst.bytes_.size());
      const std::string_view f = framed_bytes(i);
      dst.bytes_.append(f.data(), f.size());
      ++dst.n_;
      if( c0 ){ const int h = low ? 0 : 1; if( !lo0[h] || *c0 < *lo0[h] ){ lo0[h] = c0; } if( !hi0[h] || *hi0[h] < *c0 ){ hi0[h] = c0; } }
    }
    int h = 0;
    for( block *b : {&ret.first, &ret.second} ){
      b->summary_ = summary_;
      b->summary_.count = b->n_;
      if( b->summary_.lo.empty() ){ b->summary_.lo.resize(1); b->summary_.hi.resize(1); }
      b->summary_.lo[0] = lo0[h] ? std::optional<std::string>(std::string(*lo0[h])) : std::nullopt;
      b->summary_.hi[0] = hi0[h] ? std::optional<std::string>(std::string(*hi0[h])) : std::nullopt;
      ++h;
    }
    return ret;
  }
  // The same, deciding by one column and expanding no row: lower(v) is asked about the column's value as a
  // scalar that views the buffer; a row without the column goes to the first block (the router's rule).
  template<class F>
  std::pair<block, block> split_column(std::size_t column, F lower) const {
    std::pair<block, block> ret;
    lex_t v = view();
    std::size_t idx = 0;
    for( auto it = v.begin(), e = v.end(); it != e; ++it, ++idx ){
      row_cursor c(*it);
      const auto bytes = c.column_view(column);
      const bool low = !bytes || lower(lex::scalar(*bytes));
      (low ? ret.first : ret.second).append_framed(std::string_view(it.p, it.e1 - it.p), c, idx < sorted_);
    }
    ret.first.sorted_distinct_ = ret.second.sorted_distinct_ = sorted_distinct_;
    return ret;
  }

private:
  // The terminators: after each column, and after the row. Taken from lex::eof so they follow the library's
  // framing; the block test checks the bytes against lex::vector's own.
  static const std::string &column_end(){ static const std::string t = std::string(lex::eof(lex::scalar::depth)); return t; }
  static const std::string &row_end(){ static const std::string t = std::string(lex::eof(row::lex_t::depth)); return t; }
  // a row as one element of the leaf, without the terminator after it (as the iterators see an element)
  static void encode_row(std::string &out, const row &r){
    for( auto const &x : r ){ const std::string_view b = x._this._this; out.append(b.data(), b.size()); out += column_end(); }
  }
  // Removes the rows whose element bytes satisfy match(), compacting the rest downwards in place. The
  // iterator only reads ahead of what has been moved, so moving is safe. Updates the count, the summary
  // and the generation.
  template<class Match>
  std::size_t erase_matching(Match match){
    lex_t v = view();
    char *base = bytes_.data();
    std::size_t w = 0, gone = 0, fewest_gone = std::numeric_limits<std::size_t>::max();
    bool extreme_gone = false;       // an erased row held the smallest or largest value of some column
    std::size_t idx = 0, kept = 0, kept_sorted = 0;
    for( auto it = v.begin(), e = v.end(); it != e; ++it ){
      const std::size_t a = it.p - base, framed_end = it.e1 - base;     // the element and its terminator
      if( match(std::string_view(it.p, it.e0 - it.p)) ){
        ++gone;
        row_cursor c(*it);
        fewest_gone = std::min(fewest_gone, c.size());
        c.for_each_column([&](std::size_t i, std::string_view v){
          if( i < summary_.lo.size() && ((summary_.lo[i] && v == *summary_.lo[i]) || (summary_.hi[i] && v == *summary_.hi[i])) ){ extreme_gone = true; }
        });
        ++idx;
        continue;
      }
      if( w != a ){ std::memmove(base + w, base + a, framed_end - a); }
      offsets_[kept++] = w;                                              // this row's new place
      if( idx < sorted_ ){ ++kept_sorted; }                              // sorted rows stay sorted, minus the erased
      ++idx;
      w += framed_end - a;
    }
    if( !gone ){ return 0; }
    bytes_.resize(w);
    offsets_.resize(kept);
    sorted_ = kept_sorted;
    n_ -= gone;
    summary_.count = n_;
    ++generation_;
    if( fewest_gone <= summary_.min_cols || extreme_gone ){              // an extreme may be gone: look again
      recompute_summary();
    }
    return gone;
  }
  // add a row that is already framed (an element with its terminator, copied from another block), and keep
  // the count, the fewest columns and the ranges from its columns
  void append_framed(std::string_view framed, const row_cursor &c, bool from_sorted_run = false){
    offsets_.push_back(bytes_.size());
    bytes_.append(framed.data(), framed.size());
    ++n_;
    if( from_sorted_run && sorted_ + 1 == n_ ){ ++sorted_; }          // the sorted rows come first, so they stay a run
    ++summary_.count;
    std::size_t cols = 0;
    c.for_each_column([&](std::size_t i, std::string_view v){ summary_.note(i, v); cols = i + 1; });
    summary_.min_cols = std::min(summary_.min_cols, cols);
  }
  // the summary from the bytes: one pass over every row
  void recompute_summary(){
    summary_ = block_summary();
    offsets_.clear();
    lex_t v = view();
    for( auto it = v.begin(), e = v.end(); it != e; ++it ){
      offsets_.push_back(it.p - bytes_.data());
      row_cursor c(*it);
      ++summary_.count;
      std::size_t cols = 0;
      c.for_each_column([&](std::size_t i, std::string_view x){ summary_.note(i, x); cols = i + 1; });
      summary_.min_cols = std::min(summary_.min_cols, cols);
    }
    n_ = summary_.count;
    if( sorted_ > n_ ){ sorted_ = n_; }
  }
  // ---- the order ----
  // the bytes of row i as the iterators see an element: no terminator after it
  std::string_view row_bytes(std::size_t i) const {
    const std::size_t end = (i + 1 < n_ ? offsets_[i + 1] : bytes_.size()) - row_end().size();
    return std::string_view(bytes_.data() + offsets_[i], end - offsets_[i]);
  }
  // the bytes of row i with the terminator after it, up to the start of the next row
  std::string_view framed_bytes(std::size_t i) const {
    const std::size_t end = i + 1 < n_ ? offsets_[i + 1] : bytes_.size();
    return std::string_view(bytes_.data() + offsets_[i], end - offsets_[i]);
  }
  // column by column on the encoded bytes; a row that is the beginning of a longer one is the smaller
  static int compare_rows(std::string_view a, std::string_view b){
    const row::lex_t ra(a), rb(b);
    auto i = ra.begin(), ie = ra.end(); auto j = rb.begin(), je = rb.end();
    for( ; i != ie && j != je; ++i, ++j ){
      const auto x = *i; const auto y = *j;
      const int c = std::string_view(x._this._this).compare(std::string_view(y._this._this));
      if( c ){ return c < 0 ? -1 : 1; }
    }
    return (i != ie) - (j != je);
  }
  // binary search in rows [lo, hi) of the sorted part on column col. Within a run of rows that agree on columns 0 to col-1 the rows are sorted on column col (the sorted part is ordered by
  // the whole row), so a caller that has narrowed [lo, hi) to such a run may ask about the next column.
  std::size_t bound_in(std::size_t col, std::string_view key, bool upper, std::size_t lo, std::size_t hi) const {
    while( lo < hi ){
      const std::size_t mid = lo + (hi - lo) / 2;
      const auto cv = row_at(mid).column_view(col);
      const bool below = !cv || (upper ? *cv <= key : *cv < key);
      if( below ){ lo = mid + 1; } else { hi = mid; }
    }
    return lo;
  }
  std::size_t bound(std::string_view key, bool upper) const { return bound_in(0, key, upper, 0, sorted_); }
public:
  // Sort the tail and merge it into the sorted part: afterwards every row is in the sorted part. Rewrites the
  // buffer (the one operation that does), and so changes generation().
  void merge(){
    if( sorted_ == n_ ){ return; }
    std::vector<std::size_t> tail(n_ - sorted_), prefix(sorted_), order;
    std::iota(tail.begin(), tail.end(), sorted_);
    std::iota(prefix.begin(), prefix.end(), std::size_t(0));
    // The library's encoding is built so that framed rows compare as bytes in the order of their columns (and
    // a row that begins a longer one first); the block test checks this on awkward bytes, so a plain byte
    // comparison orders the rows without building a view of each.
    auto less = [&](std::size_t a, std::size_t b){ return framed_bytes(a) < framed_bytes(b); };
    std::sort(tail.begin(), tail.end(), less);
    order.reserve(n_);
    std::merge(prefix.begin(), prefix.end(), tail.begin(), tail.end(), std::back_inserter(order), less);
    bool distinct = true;                                  // equal rows are adjacent in the merged order
    for( std::size_t k = 1; k < order.size() && distinct; ++k ){ if( framed_bytes(order[k]) == framed_bytes(order[k - 1]) ){ distinct = false; } }
    std::string nb; nb.reserve(bytes_.size());
    std::vector<std::size_t> no; no.reserve(n_);
    for( std::size_t i : order ){
      no.push_back(nb.size());
      const std::size_t end = i + 1 < n_ ? offsets_[i + 1] : bytes_.size();
      nb.append(bytes_.data() + offsets_[i], end - offsets_[i]);
    }
    bytes_ = std::move(nb);
    offsets_ = std::move(no);
    sorted_ = n_;
    sorted_distinct_ = distinct;
    ++generation_;
  }
  // The number of DIFFERENT rows in the block (insert does not refuse a row that is already there, and a query sees each row once),
  // without reading a row's columns or writing anything: the sorted part counts as its size when merge found no equal rows there, and
  // the tail rows are sorted as views, so each is counted once and only if the sorted part lacks it. Nothing when the sorted part may
  // hold a row twice (then only reading the rows tells).
  std::optional<std::size_t> distinct_rows() const {
    if( !sorted_distinct_ ){ return std::nullopt; }
    std::vector<std::string_view> t; t.reserve(n_ - sorted_);
    for( std::size_t i = sorted_; i < n_; ++i ){ t.push_back(framed_bytes(i)); }
    std::sort(t.begin(), t.end());
    t.erase(std::unique(t.begin(), t.end()), t.end());
    std::size_t extra = 0;
    for( auto f : t ){
      std::size_t lo = 0, hi = sorted_;
      while( lo < hi ){ const std::size_t mid = lo + (hi - lo) / 2; if( framed_bytes(mid) < f ){ lo = mid + 1; } else { hi = mid; } }
      if( !(lo < sorted_ && framed_bytes(lo) == f) ){ ++extra; }
    }
    return sorted_ + extra;
  }
  // Every invariant of the block, checked from the bytes alone: "" when all hold, else the FIRST one violated, named. A test and soak tool (the engine never calls it); it only reads.
  //  1. offsets_ holds one start per row, the first at 0, strictly increasing, all inside bytes_; an empty block has no bytes, no sorted rows, a zero count;
  //  2. the bytes frame exactly n_ rows, and row i starts where offsets_[i] says (the iterator of lex::vector, which is what every reader uses, agrees with offsets_);
  //  3. sorted_ <= n_, and the first sorted_ rows are in ascending order of their framed bytes (strictly when sorted_distinct_ says they are pairwise different);
  //  4. the summary is SOUND against the rows: the count is exact; min_cols is not more than the rows' fewest columns (a larger one would let a leaf holding a short row be accepted
  //     whole); and for every column some row has, the summary has a range that contains the rows' smallest and largest encoded value (a narrower one loses rows). WIDER is allowed,
  //     on purpose: a split gives each half the parent's summary for every column but column 0 (DESIGN_NOTES 66), which costs a shortcut and is safe.
  std::string check() const {
    auto num = [](std::size_t x){ return std::to_string(x); };
    if( offsets_.size() != n_ ){ return "block 1: offsets_ has " + num(offsets_.size()) + " entries for " + num(n_) + " rows"; }
    if( n_ == 0 ){
      if( !bytes_.empty() ){ return "block 1: no rows but " + num(bytes_.size()) + " bytes"; }
      if( sorted_ != 0 ){ return "block 1: no rows but sorted_ = " + num(sorted_); }
      if( summary_.count != 0 ){ return "block 4: no rows but summary count " + num(summary_.count); }
      return "";
    }
    if( offsets_[0] != 0 ){ return "block 1: the first row starts at " + num(offsets_[0]) + ", not 0"; }
    for( std::size_t i = 1; i < n_; ++i ){ if( offsets_[i] <= offsets_[i - 1] ){ return "block 1: row " + num(i) + " starts at " + num(offsets_[i]) + ", not after row " + num(i - 1) + " at " + num(offsets_[i - 1]); } }
    if( offsets_.back() >= bytes_.size() ){ return "block 1: the last row starts at " + num(offsets_.back()) + " but there are only " + num(bytes_.size()) + " bytes"; }
    {
      lex_t v = view(); std::size_t i = 0;
      for( auto it = v.begin(), e = v.end(); it != e; ++it, ++i ){
        if( i >= n_ ){ return "block 2: the bytes frame more than the " + num(n_) + " rows counted"; }
        const std::size_t at = it.p - bytes_.data();
        if( at != offsets_[i] ){ return "block 2: row " + num(i) + " starts at " + num(at) + " in the bytes but offsets_ says " + num(offsets_[i]); }
      }
      if( i != n_ ){ return "block 2: the bytes frame " + num(i) + " rows but " + num(n_) + " are counted"; }
    }
    if( sorted_ > n_ ){ return "block 3: sorted_ = " + num(sorted_) + " exceeds the " + num(n_) + " rows"; }
    for( std::size_t i = 1; i < sorted_; ++i ){
      const std::string_view a = framed_bytes(i - 1), b = framed_bytes(i);
      if( b < a ){ return "block 3: rows " + num(i - 1) + " and " + num(i) + " of the sorted part are out of order"; }
      if( sorted_distinct_ && !(a < b) ){ return "block 3: rows " + num(i - 1) + " and " + num(i) + " of the sorted part are equal, though sorted_distinct_ says they are pairwise different"; }
    }
    {
      block_summary s; s.count = n_; std::size_t cols_max = 0;
      for( std::size_t i = 0; i < n_; ++i ){
        std::size_t cols = 0;
        row_at(i).for_each_column([&](std::size_t c, std::string_view x){ s.note(c, x); cols = c + 1; });
        s.min_cols = std::min(s.min_cols, cols); cols_max = std::max(cols_max, cols);
      }
      if( summary_.count != s.count ){ return "block 4: summary count " + num(summary_.count) + ", rows " + num(s.count); }
      if( summary_.min_cols > s.min_cols ){ return "block 4: summary min_cols " + num(summary_.min_cols) + " is more than the rows' fewest columns " + num(s.min_cols); }
      auto at = [](const std::vector<std::optional<std::string>> &v, std::size_t c) -> const std::optional<std::string> & { static const std::optional<std::string> none; return c < v.size() ? v[c] : none; };
      for( std::size_t c = 0; c < s.lo.size(); ++c ){
        if( !s.lo[c] ){ continue; }                                                // no row has column c: any summary is sound
        if( !at(summary_.lo, c) || !at(summary_.hi, c) ){ return "block 4: some row has column " + num(c) + " but the summary has no range for it"; }
        if( *at(summary_.lo, c) > *s.lo[c] ){ return "block 4: the summary's smallest value of column " + num(c) + " is above the rows' (it must be at or below)"; }
        if( *at(summary_.hi, c) < *s.hi[c] ){ return "block 4: the summary's largest value of column " + num(c) + " is below the rows' (it must be at or above)"; }
      }
    }
    return "";
  }
  friend struct block_test_access;    // the self-test damages a block on purpose, to see check() name the damage
private:
  std::string bytes_;
  std::vector<std::size_t> offsets_;   // where each row starts in bytes_, in buffer order
  std::size_t sorted_ = 0;            // the first sorted_ rows are sorted
  bool sorted_distinct_ = true;       // the first sorted_ rows are pairwise different (no row is stored twice); kept by merge and split
  std::size_t n_ = 0;
  block_summary summary_;
  std::uint64_t generation_ = 0;
};

} // end namespace qtl

#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1 + defined TEST_H
#include <iostream>
#include <random>
#include <set>
#include <cstdlib>
#include <functional>
#include <new>
static std::size_t g_allocations = 0;       // every operator new in this test program
void *operator new(std::size_t n){ ++g_allocations; if( void *p = std::malloc(n ? n : 1) ){ return p; } throw std::bad_alloc(); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
namespace qtl { struct block_test_access {
  static std::vector<std::size_t> &offsets(block &b){ return b.offsets_; }
  static std::size_t &sorted(block &b){ return b.sorted_; }
  static bool &distinct(block &b){ return b.sorted_distinct_; }
  static block_summary &summary(block &b){ return b.summary_; }
}; }
int main(){
  using qtl::row; using qtl::rows; using qtl::block; using std::string;
  block::auto_merge = false;   // the checks below that assume arrival order; the sorted part has its own
  int bad = 0;
  auto expect = [&](const char *what, bool ok){ if( !ok ){ ++bad; std::cerr << "block FAIL " << what << "\n"; } };
  auto S = [](const string &s){ return lex::scalar(s); };
  const std::vector<string> vals{"", string(1,'\0'), string("a\0b",3), "a", "b", string("\0\xff",2), "\xff\xff\xff\xfd", string(70,'\0'), "zz"};
  rows rs;
  for( auto const &a : vals ){
    rs.push_back(row{S(a)});
    for( auto const &b : vals ){ rs.push_back(row{S(a), S(b)}); }
  }
  rs.push_back(row{});                                 // a row with no columns
  rs.push_back(row{S("x"), S("y"), S("z"), S("w")});
  block b(rs);
  expect("size", b.size() == rs.size());
  // the format promise: same bytes as the old leaf encoding
  rows::lex_t old = rs;
  expect("bytes equal rows::lex_t", old.compare(b.bytes()) == 0);
  // round trip
  auto back = b.expand();
  expect("expand", back.size() == rs.size() && std::equal(back.begin(), back.end(), rs.begin()));
  // adopting bytes
  block c(old);
  expect("adopt count", c.size() == rs.size());
  auto cx = c.expand();
  expect("adopt rows", cx.size() == rs.size() && std::equal(cx.begin(), cx.end(), rs.begin()));
  // cursor columns
  { auto it = b.begin(); auto cur = *it;
    expect("column 0", cur.column(0).has_value() && *cur.column(0) == rs[0][0]);
    expect("column past end", !cur.column(5).has_value());
    expect("cursor size", cur.size() == rs[0].size()); }
  // erase removes every equal row, only those
  { block d(rs); row target{S("a"), S("b")};
    size_t want = std::count(rs.begin(), rs.end(), target);
    expect("erase count", d.erase(target) == want && want == 1);
    expect("erase size", d.size() == rs.size() - want);
    for( auto cur : d ){ expect("erase left others", !(cur.expand() == target)); }
    expect("erase absent", d.erase(row{S("nope")}) == 0); }
  // insert after adopt keeps both
  { block d(old); d.insert(row{S("new")}); expect("insert size", d.size() == rs.size() + 1);
    auto e = d.expand(); expect("insert last", e.back() == row{S("new")}); }
  // split by a rule: every row lands on exactly one side, order kept
  { auto rule = [&](const row &r){ return r.size() == 0 || r[0] < S("a"); };
    auto [lo, hi] = b.split(rule);
    expect("split total", lo.size() + hi.size() == b.size());
    for( auto cur : lo ){ expect("lo side", rule(cur.expand())); }
    for( auto cur : hi ){ expect("hi side", !rule(cur.expand())); } }
  // rows read out of a block stay valid after the block is gone or changed (run under ASan)
  { std::vector<row> kept; std::optional<lex::scalar> col;
    { block d(rs); for( auto cur : d ){ kept.push_back(cur.expand()); } col = (*d.begin()).column(0);
      d.erase(rs[1]); d.insert(row{S("later")}); }
    std::vector<char*> junk; for( int k = 0; k < 2000; ++k ){ junk.push_back(new char[64]); std::fill(junk.back(), junk.back()+64, 'Z'); }
    bool same = kept.size() == rs.size() && std::equal(kept.begin(), kept.end(), rs.begin());
    expect("rows outlive block", same && col && *col == rs[0][0]);
    for( auto j : junk ){ delete[] j; } }
  // the summary: row count and the fewest columns, kept through insert, erase, split and adoption
  { block d; expect("empty summary", d.summary().count==0 && d.min_columns()==std::numeric_limits<std::size_t>::max());
    d.insert(row{S("a"),S("b"),S("c")}); expect("one row", d.summary().count==1 && d.min_columns()==3);
    d.insert(row{S("a")}); expect("a shorter row", d.min_columns()==1);
    d.insert(row{S("a"),S("b")}); expect("count 3", d.summary().count==3 && d.min_columns()==1);
    d.erase(row{S("a")}); expect("erase drops the summary, recomputed", d.summary().count==2 && d.min_columns()==2);
    block adopted(d.bytes()); expect("adopted bytes", adopted.summary().count==2 && adopted.min_columns()==2);
    block big(rs); auto [lo,hi] = big.split([&](const row &r){ return r.size()<2; });
    expect("split summaries", lo.summary().count+hi.summary().count==big.summary().count && lo.min_columns()==0 && hi.min_columns()>=2);
    auto c = qtl::block_summary::combine(lo.summary(), hi.summary());
    expect("combine", c.count==big.summary().count && c.min_cols==big.min_columns()); }
  // reading changes nothing: every const member leaves bytes, count, summary and generation as they were;
  // generation() moves on insert and on an erase that removes something, and nowhere else
  { block d(rs); const block &c = d;
    const auto g = c.generation(); const std::string raw0(c.raw()); const auto n0 = c.size(); const auto sum0 = c.summary();
    for( auto cur : c ){ (void)cur.expand(); (void)cur.column(0); (void)cur.size(); }
    (void)c.expand(); (void)c.bytes(); (void)c.view(); (void)c.min_columns();
    auto parts = c.split([&](const row &r){ return r.size() < 2; }); (void)parts;
    expect("reads change nothing", c.generation()==g && c.raw()==raw0 && c.size()==n0
           && c.summary().count==sum0.count && c.summary().min_cols==sum0.min_cols);
    d.insert(row{S("x")});               expect("insert moves the generation", d.generation()!=g);
    const auto g2 = d.generation();
    d.erase(row{S("nothing like this")}); expect("an erase that removes nothing does not", d.generation()==g2);
    d.erase(row{S("x")});                expect("an erase that removes does", d.generation()!=g2);
    static_assert(!std::is_polymorphic_v<block>, "a block must have no vtable");
    block copy = d; expect("a copy is a value of its own", copy.raw()==d.raw() && copy.raw().data()!=d.raw().data()); }
  // erasing moves the survivors down in place: compare erase_rows with erasing the same rows one at a time,
  // over rows of different lengths and with duplicates, taking out the first, the last, adjacent ones, none and all
  { std::mt19937_64 rng(9); int bad = 0;
    for( int trial=0; trial<300; ++trial ){
      std::vector<row> pool; int n = 1 + rng()%30;
      for( int i=0;i<n;++i ){ row r; int w = rng()%4; for( int c=0;c<w;++c ){ r.push_back(S(std::string(1, 'a'+(char)(rng()%4)) + std::string(rng()%3, '\0'))); } pool.push_back(r); }
      for( int i=0;i<n/3;++i ){ pool.push_back(pool[rng()%pool.size()]); }               // duplicates
      block whole(pool);
      std::vector<row> victims; int mode = trial%5;
      for( auto &r : pool ){ bool take = mode==0 ? false : mode==1 ? true : mode==2 ? (rng()%2) : mode==3 ? (&r==&pool.front() || &r==&pool.back()) : (rng()%5==0); if( take ){ victims.push_back(r); } }
      block a = whole, b = whole;
      auto ga = a.erase_rows(victims); std::size_t gb = 0; for( auto &v : victims ){ gb += b.erase(v); }
      std::size_t want = 0; for( auto &r : pool ){ bool hit=false; for( auto &v : victims ){ if( r==v ){ hit=true; break; } } want += hit; }
      block rebuilt; for( auto &r : pool ){ bool hit=false; for( auto &v : victims ){ if( r==v ){ hit=true; break; } } if( !hit ){ rebuilt.insert(r); } }
      bool ok = ga==want && a.size()==whole.size()-want && a.raw()==b.raw() && a.raw()==rebuilt.raw()
             && a.summary().count==a.size() && a.min_columns()==rebuilt.min_columns() && b.min_columns()==rebuilt.min_columns();
      auto back = a.expand(); auto exp = rebuilt.expand();
      ok = ok && back.size()==exp.size() && std::equal(back.begin(), back.end(), exp.begin());
      if( !ok ){ ++bad; }
    }
    expect("erase_rows equals erasing one at a time and rebuilding, 300 trials", bad==0); }
  // the per-column ranges kept by insert, erase, erase_rows and split equal what a pass over the bytes finds
  { std::mt19937_64 rng(21); int bad = 0;
    auto same = [](const qtl::block_summary &x, const qtl::block_summary &y){
      if( x.count != y.count || x.min_cols != y.min_cols ){ return false; }
      const std::size_t n = std::max(x.lo.size(), y.lo.size());
      for( std::size_t c=0;c<n;++c ){
        std::optional<std::string> xl = c<x.lo.size()?x.lo[c]:std::nullopt, yl = c<y.lo.size()?y.lo[c]:std::nullopt,
                                   xh = c<x.hi.size()?x.hi[c]:std::nullopt, yh = c<y.hi.size()?y.hi[c]:std::nullopt;
        if( xl != yl || xh != yh ){ return false; }
      }
      return true; };
    for( int trial=0; trial<300; ++trial ){
      block b; std::vector<row> kept;
      for( int step=0; step<40; ++step ){
        int what = rng()%8;
        if( what < 5 || kept.empty() ){
          row r; int w = rng()%4; for( int c=0;c<w;++c ){ r.push_back(rng()%2 ? S(std::string(1,'a'+(char)(rng()%5))) : lex::scalar((int)(rng()%7))); }
          b.insert(r); kept.push_back(r);
        }else if( what < 7 ){ row r = kept[rng()%kept.size()]; b.erase(r); std::vector<row> k2; for( auto &x : kept ){ if( !(x==r) ){ k2.push_back(x); } } kept = k2; }
        else { std::vector<row> v; for( auto &x : kept ){ if( rng()%3==0 ){ v.push_back(x); } } b.erase_rows(v);
               std::vector<row> k2; for( auto &x : kept ){ bool hit=false; for( auto &y : v ){ if( x==y ){ hit=true; break; } } if( !hit ){ k2.push_back(x); } } kept = k2; }
        if( !same(b.summary(), block(b.bytes()).summary()) ){ ++bad; break; }
      }
      auto [lo, hi] = b.split([&](const row &r){ return r.size() < 2; });
      if( !same(lo.summary(), block(lo.bytes()).summary()) || !same(hi.summary(), block(hi.bytes()).summary()) ){ ++bad; }
    }
    expect("column ranges match a recompute after insert, erase, erase_rows and split, 300 trials", bad==0);
    block e; e.insert(row{S("b"), lex::scalar(3)}); e.insert(row{S("a")}); e.insert(row{S("c"), lex::scalar(1)});
    auto r0 = e.column_range(0), r1 = e.column_range(1);
    expect("column_range", r0 && r1 && std::string(r0->first) == lex::string::_string(lex::string(S("a"))) && std::string(r0->second) == lex::string::_string(lex::string(S("c")))
           && std::string(r1->first) == lex::string::_string(lex::string(lex::scalar(1))) && !e.column_range(2)); }
  // insert writes straight into the buffer: the bytes are those lex::vector builds, for awkward values too
  // (NULs, the empty string, numbers, rows with no columns and short rows), and it allocates only to grow
  { std::mt19937_64 rng(33); rows pool; int bad = 0;
    for( int i=0;i<400;++i ){
      row r; int w = rng()%4;
      for( int c=0;c<w;++c ){
        switch( rng()%5 ){
          case 0: r.push_back(S("")); break;
          case 1: r.push_back(S(std::string("a\0b", 3))); break;
          case 2: r.push_back(S(std::string(rng()%4, '\0') + "z")); break;
          case 3: r.push_back(lex::scalar((int)(rng()%200) - 100)); break;
          default: r.push_back(S(std::string(1 + rng()%30, 'a' + (char)(rng()%26)))); break;
        }
      }
      pool.push_back(r);
    }
    block b; const auto a0 = g_allocations;
    for( auto &r : pool ){ b.insert(r); }
    const auto during = g_allocations - a0;
    rows::lex_t want; for( auto &r : pool ){ row::lex_t l; for( auto &x : r ){ l.push_back(x); } want.push_back(l); }
    expect("insert's bytes are lex::vector's", want.compare(b.bytes()) == 0);
    expect("insert allocates only to grow and to track ranges", during < 120);
    std::cerr << "block: " << pool.size() << " inserts made " << during << " allocations\n";
    // splitting by one column equals splitting by the row predicate, and neither expands a row it copies
    auto less_col0 = [&](const lex::scalar &v){ return v < lex::scalar(0); };
    auto [lo, hi] = b.split_column(0, less_col0);
    auto [lo2, hi2] = b.split([&](const row &r){ return r.size() <= 0 || r[0] < lex::scalar(0); });
    expect("split_column equals split", lo.raw() == lo2.raw() && hi.raw() == hi2.raw() && lo.size() + hi.size() == b.size());
    (void)bad; }
  // the assumption merge() relies on: framed rows compare as bytes in the order of their columns, a row that
  // begins a longer one first, for any bytes in the columns (the bytes the framing itself uses included)
  { std::mt19937_64 rng(5); long agree = 0, total = 0;
    const unsigned char alpha[] = {0, 1, 2, 0x7c, 0x7d, 0x7e, 0x7f, 0x80, 0xff, 'a'};
    auto make = [&](){ row r; int w = rng()%4; for( int c=0;c<w;++c ){ std::string x; int n = rng()%5; for( int k=0;k<n;++k ){ x.push_back((char)alpha[rng()%10]); } r.push_back(S(x)); } return r; };
    auto cols = [](const row &r){ std::vector<std::string> v; for( auto &x : r ){ v.push_back(lex::string::_string(lex::string(x))); } return v; };
    auto framed = [](const row &r){ block one; one.insert(r); return std::string(one.raw()); };
    for( int i=0;i<20000;++i ){
      row a = make(), b = make(); auto ca = cols(a), cb = cols(b);
      const int by_cols = std::lexicographical_compare(ca.begin(), ca.end(), cb.begin(), cb.end()) ? -1 : (ca == cb ? 0 : 1);
      const int c = framed(a).compare(framed(b)); const int by_bytes = c < 0 ? -1 : c > 0 ? 1 : 0;
      ++total; if( by_cols == by_bytes ){ ++agree; }
    }
    expect("framed rows compare as bytes in the order of their columns", agree == total); }
  // the sorted part and the tail. An independent model: each row as its columns' encoded bytes, ordered column by
  // column with a row that begins a longer one first. After every operation the block must agree with the model.
  { using Cols = std::vector<std::string>;
    auto colsof = [](const row &r){ Cols c; for( auto &x : r ){ c.push_back(lex::string::_string(lex::string(x))); } return c; };
    auto rowsof = [&](const block &b){ std::vector<Cols> v; for( auto c : b ){ v.push_back(colsof(c.expand())); } return v; };
    auto less = [](const Cols &a, const Cols &b){ return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end()); };
    std::mt19937_64 rng(77); long bad = 0, checks = 0;
    auto fail = [&](const char *what, int trial, int step){ if( bad++ < 5 ){ std::cerr << "block FAIL sorted part: " << what << " (trial " << trial << " step " << step << ")\n"; } };
    auto make_row = [&](){ row r; int w = rng()%4; for( int c=0;c<w;++c ){ switch( rng()%4 ){
        case 0: r.push_back(S("")); break; case 1: r.push_back(lex::scalar((int)(rng()%9) - 4)); break;
        case 2: r.push_back(S(std::string(1, 'a' + (char)(rng()%4)))); break; default: r.push_back(S(std::string(1,'a') + std::string(rng()%3, '\0') + std::string(1, 'a' + (char)(rng()%3)))); } } return r; };
    auto check = [&](const block &b, int trial, int step){
      ++checks; const auto all = rowsof(b);
      if( all.size() != b.size() || b.sorted_rows() > b.size() ){ fail("count", trial, step); return; }
      for( std::size_t i=0;i<b.size();++i ){                               // random access agrees with iteration
        if( colsof(b.row_at(i).expand()) != all[i] ){ fail("row_at", trial, step); return; }
        for( std::size_t c=0;c<all[i].size();++c ){ auto v = b.column(i, c); if( !v || std::string(*v) != all[i][c] ){ fail("column", trial, step); return; } }
        if( b.column(i, all[i].size()).has_value() ){ fail("column past the end", trial, step); return; }
      }
      for( std::size_t i=1;i<b.sorted_rows();++i ){ if( less(all[i], all[i-1]) ){ fail("sorted part not sorted", trial, step); return; } }
      for( int k=0;k<6;++k ){                                              // lower and upper against a scan
        std::string key;
        if( all.empty() || rng()%3==0 ){ const row probe = make_row(); key = probe.size() ? lex::string::_string(lex::string(probe[0])) : std::string(); }
        else { const auto &pick = all[rng()%all.size()]; key = pick.empty() ? std::string() : pick[0]; }
        std::size_t lo = 0, up = 0;
        for( std::size_t i=0;i<b.sorted_rows();++i ){ if( all[i].empty() || all[i][0] < key ){ ++lo; } if( all[i].empty() || all[i][0] <= key ){ ++up; } }
        if( b.lower(std::string_view(key)) != lo || b.upper(std::string_view(key)) != up ){ fail("lower/upper", trial, step); return; }
      }
      if( b.size() ){ std::size_t i = rng()%b.size(); std::size_t n = 0; for( auto it = b.cursor_at(i), e = b.end(); it != e; ++it, ++n ){ if( colsof((*it).expand()) != all[i+n] ){ fail("cursor_at", trial, step); return; } }
        if( i + n != b.size() ){ fail("cursor_at length", trial, step); return; } }
      if( b.cursor_at(b.size()) != b.end() ){ /* an iterator at the end equals end() */ fail("cursor_at end", trial, step); }
    };
    for( int trial=0; trial<150; ++trial ){
      block b; block::auto_merge = (trial % 2 == 0);
      for( int step=0; step<60 && bad==0; ++step ){
        const int what = rng()%12;
        if( what < 6 ){ b.insert(make_row()); }
        else if( what == 6 && b.size() ){ auto v = rowsof(b); b.erase(make_row()); (void)v; }
        else if( what == 7 && b.size() ){ std::vector<row> vs; for( int k=0;k<3;++k ){ vs.push_back(make_row()); } b.erase_rows(vs); }
        else if( what == 8 ){ const auto before = rowsof(b); const auto gen = b.generation(); auto sorted_before = before; std::sort(sorted_before.begin(), sorted_before.end(), less);
          b.merge(); auto after = rowsof(b);
          if( b.sorted_rows() != b.size() || after != sorted_before ){ fail("merge result", trial, step); }
          if( !before.empty() && b.tail_rows() == 0 && gen == b.generation() && before != after ){ fail("merge changed bytes without the generation", trial, step); } }
        else if( what == 9 ){ block a(b.bytes()); if( rowsof(a) != rowsof(b) || a.sorted_rows() != 0 ){ fail("adoption", trial, step); } check(a, trial, step); }
        else if( what == 10 && b.size() ){ auto [lo, hi] = b.split_column(0, [](const lex::scalar &v){ return v < lex::scalar(0); });
          check(lo, trial, step); check(hi, trial, step);
          auto all = rowsof(b), l = rowsof(lo), h = rowsof(hi); l.insert(l.end(), h.begin(), h.end()); std::sort(all.begin(), all.end(), less); std::sort(l.begin(), l.end(), less);
          if( all != l ){ fail("split keeps every row", trial, step); } }
        check(b, trial, step);
      }
    }
    block::auto_merge = false;
    std::cerr << "block: sorted part and tail checked " << checks << " times\n";
    expect("the sorted part, lower/upper, column, row_at, cursor_at, merge and split agree with the model", bad == 0); }
  // split_sorted_column0 puts every row where split_column puts it, keeps each half's sorted part sorted, and gives
  // summaries that are exact in the counts and never narrower than the truth
  { std::mt19937_64 rng(88); int bad = 0;
    auto cols = [](const row &r){ std::vector<std::string> v; for( auto &x : r ){ v.push_back(lex::string::_string(lex::string(x))); } return v; };
    for( int trial=0; trial<200; ++trial ){
      block b; block::auto_merge = false;
      const int n = 1 + rng()%80;
      for( int i=0;i<n;++i ){ row r; int w = rng()%4; for( int c=0;c<w;++c ){ r.push_back(c==0 && rng()%7==0 ? S("") : lex::scalar((int)(rng()%12) - 4)); } b.insert(r); }
      if( trial%3 ){ b.merge(); }
      if( trial%3 == 2 ){ for( int i=0;i<10;++i ){ row r; r.push_back(lex::scalar((int)(rng()%12) - 4)); b.insert(r); } }   // some tail
      const lex::scalar pivot((int)(rng()%12) - 4);
      const std::string key = lex::string::_string(lex::string(pivot));
      for( bool eq_low : {false, true} ){
        auto [lo, hi] = b.split_sorted_column0(key, eq_low);
        auto [lo2, hi2] = b.split_column(0, [&](const lex::scalar &x){ return eq_low ? !(pivot < x) : x < pivot; });
        std::vector<std::vector<std::string>> a1, a2, b1, b2;
        for( auto c : lo ){ a1.push_back(cols(c.expand())); } for( auto c : lo2 ){ a2.push_back(cols(c.expand())); }
        for( auto c : hi ){ b1.push_back(cols(c.expand())); } for( auto c : hi2 ){ b2.push_back(cols(c.expand())); }
        std::sort(a1.begin(), a1.end()); std::sort(a2.begin(), a2.end()); std::sort(b1.begin(), b1.end()); std::sort(b2.begin(), b2.end());
        if( a1 != a2 || b1 != b2 ){ ++bad; continue; }
        for( block *h : {&lo, &hi} ){
          const block exact(h->bytes());                                       // recomputed from the bytes
          if( h->size() != exact.size() || h->summary().count != exact.size() || h->summary().min_cols > exact.summary().min_cols ){ ++bad; }
          { auto t0 = exact.column_range(0), g0 = h->column_range(0);           // column 0 is exact, not only never narrower
            if( (bool)t0 != (bool)g0 || (t0 && (t0->first != g0->first || t0->second != g0->second)) ){ ++bad; } }
          for( std::size_t c=0;c<exact.columns_seen();++c ){                   // never narrower than the truth
            auto t = exact.column_range(c), g = h->column_range(c);
            if( t && (!g || g->first > t->first || g->second < t->second) ){ ++bad; }
          }
          for( std::size_t i=0;i<h->size();++i ){ if( cols(h->row_at(i).expand()) != cols(exact.row_at(i).expand()) ){ ++bad; } }   // offsets are right
          for( std::size_t i=1;i<h->sorted_rows();++i ){                       // the sorted part is still sorted
            if( cols(h->row_at(i).expand()) < cols(h->row_at(i-1).expand()) ){ ++bad; }
          }
        }
      }
    }
    block::auto_merge = false;
    expect("split_sorted_column0 agrees with split_column", bad == 0); }
  // distinct_rows(): the number of different rows, without reading a column. A model counts the set of encoded rows. Blocks are built
  // with duplicates (a row stored twice, in the sorted part and in the tail), merged, erased from, split three ways; whenever the block
  // answers, the answer is the model's, and over the run it answers often enough to mean something (a block that always said "unknown"
  // would pass).
  { std::mt19937_64 g(8675309);
    long answered=0, asked=0, wrong=0, dup_blocks=0;
    auto row_of=[&](int k){ return row{S(std::to_string(k%97)), S(std::to_string(k/97))}; };
    auto model=[&](const block &bl){ auto v=bl.expand(); std::set<row> t(v.begin(),v.end()); return t.size(); };
    for( int run=0; run<400; ++run ){
      block::auto_merge = (run%3)!=0;
      block bl; const int n=g()%120; const int P = (run%2) ? 30 : 100000;   // half the runs draw from a small pool (rows repeat), half from a large one
      for( int i=0;i<n;++i ){ bl.insert(row_of(g()%P)); if( g()%11==0 ){ bl.merge(); } }
      if( g()%2 ){ bl.merge(); }
      if( g()%4==0 ){ bl.erase(row_of(g()%P)); }
      auto check=[&](const block &x){ ++asked; auto d=x.distinct_rows(); if( d ){ ++answered; if( *d != model(x) ){ ++wrong; } } if( model(x)!=x.size() ){ ++dup_blocks; } };
      check(bl);
      auto [a,b] = bl.split([&](const row &r){ return r.size() && r[0] < S("d"); }); check(a); check(b);
      auto [c,d] = bl.split_column(1, [&](const lex::scalar &v){ return v < S("c"); }); check(c); check(d);
      if( bl.sorted_rows() ){ if( auto c0=bl.row_at(bl.sorted_rows()/2).column_view(0) ){ const std::string at(*c0); auto [e,f]=bl.split_sorted_column0(at,(g()%2)==0); check(e); check(f); } }
    }
    block::auto_merge = false;
    expect("distinct_rows agrees with the model", wrong==0);
    expect("distinct_rows answers on most blocks, and some blocks do hold a row twice", answered*2 > asked && dup_blocks > 20);
    std::cerr << "distinct_rows: " << answered << " of " << asked << " answered, " << dup_blocks << " blocks held a row twice, wrong " << wrong << "\n"; }
  // ---- check(): quiet on every block the engine makes, and it names the damage on one that is damaged (DESIGN_NOTES 70, invariants) ----
  {
    std::mt19937_64 g(7); int checks = 0;
    auto healthy = [&](const block &x, const char *after){ ++checks; const std::string c = x.check(); if( !c.empty() ){ ++bad; std::cerr << "block FAIL check() after " << after << ": " << c << "\n"; } };
    for( int am = 0; am < 2; ++am ){
      block::auto_merge = am;
      for( int trial = 0; trial < 40; ++trial ){
        block x; healthy(x, "construction");
        const int n = 1 + g() % 400, width = 1 + g() % 3;
        for( int i = 0; i < n; ++i ){
          row r; for( int c = 0, w = g() % (width + 1); c < w; ++c ){ const std::size_t len = g() % 3; const char ch = char('a' + g() % 4); r.push_back(S(string(len, ch))); }   // two draws in one argument list run in an order the compiler picks: clang++ and g++ tested different rows (Chris, 2026-12-31)
          x.insert(r); if( i % 37 == 0 ){ healthy(x, "insert"); }
          if( g() % 97 == 0 ){ x.merge(); healthy(x, "merge"); }
          if( g() % 131 == 0 && !r.empty() ){ x.erase(r); healthy(x, "erase"); }
        }
        healthy(x, "inserts");
        x.merge(); healthy(x, "merge");
        auto sp = x.split([&](const row &rw){ return (int)rw.size() <= 0 || rw[0] < S("b"); }); healthy(sp.first, "split (low half)"); healthy(sp.second, "split (high half)");
        auto sc = x.split_sorted_column0(std::string_view("b"), g() % 2); healthy(sc.first, "split_sorted_column0 (low)"); healthy(sc.second, "split_sorted_column0 (high)");
        block adopted(x.bytes()); healthy(adopted, "adoption of saved bytes");
        std::vector<row> some; for( auto const &r : x.expand() ){ if( g() % 5 == 0 ){ some.push_back(r); } }
        x.erase_rows(some); healthy(x, "erase_rows");
      }
    }
    block::auto_merge = false;
    expect("check() ran on many healthy blocks", checks > 1000);
    std::cerr << "block check(): quiet on " << checks << " healthy blocks\n";
  }
  // damage on purpose: each must be reported, under the invariant it breaks
  {
    using qtl::block_test_access;
    auto fresh = [&](bool sorted, bool dup){
      block x; block::auto_merge = false;
      for( int i = 0; i < 8; ++i ){ x.insert(row{S(string(1, char('a' + (7 - i)))), S("v")}); }          // descending: a tail out of order
      if( dup ){ x.insert(row{S("a"), S("v")}); }
      if( sorted ){ x.merge(); }
      return x;
    };
    struct { const char *what; const char *want; std::function<void(block&)> damage; bool sorted; bool dup; } cases[] = {
      {"a row's start moved",                         "block 2", [](block &x){ block_test_access::offsets(x)[3] += 1; }, true, false},
      {"an offset lost",                              "block 1: offsets_ has", [](block &x){ block_test_access::offsets(x).pop_back(); }, true, false},
      {"the first row not at 0",                      "block 1: the first row", [](block &x){ block_test_access::offsets(x)[0] = 1; }, true, false},
      {"sorted_ claims the unsorted tail",            "block 3: rows", [](block &x){ block_test_access::sorted(x) = x.size(); }, false, false},
      {"sorted_ beyond the rows",                     "block 3: sorted_", [](block &x){ block_test_access::sorted(x) = x.size() + 1; }, true, false},
      {"sorted_distinct_ with a row stored twice",    "block 3: rows", [](block &x){ block_test_access::distinct(x) = true; }, true, true},
      {"summary count off",                           "block 4: summary count", [](block &x){ ++block_test_access::summary(x).count; }, true, false},
      {"summary min_cols off",                        "block 4: summary min_cols", [](block &x){ ++block_test_access::summary(x).min_cols; }, true, false},
      {"summary has no range for a column the rows have", "block 4: some row has column 1", [](block &x){ block_test_access::summary(x).lo[1].reset(); block_test_access::summary(x).hi[1].reset(); }, true, false},
      {"summary smallest value of column 0 wrong",    "block 4: the summary's smallest value of column 0 is above", [](block &x){ block_test_access::summary(x).lo[0] = std::string("zzz"); }, true, false},
      {"summary largest value of column 1 wrong",     "block 4: the summary's largest value of column 1 is below", [](block &x){ block_test_access::summary(x).hi[1] = std::string("\x01"); }, true, false},
    };
    for( auto &c : cases ){
      block x = fresh(c.sorted, c.dup);
      { const std::string before = x.check(); if( !before.empty() ){ ++bad; std::cerr << "block FAIL the block for '" << c.what << "' was not healthy to begin with: " << before << "\n"; continue; } }
      c.damage(x); const std::string got = x.check();
      if( got.rfind(c.want, 0) != 0 ){ ++bad; std::cerr << "block FAIL check() on '" << c.what << "': got \"" << got << "\", wanted it to begin \"" << c.want << "\"\n"; }
    }
    {   // a WIDER summary is sound and must not be reported (what a split gives the columns other than column 0)
      block x = fresh(true, false); qtl::block_summary &sm = block_test_access::summary(x);
      sm.min_cols = 0; sm.lo[0] = std::string(""); sm.hi[0] = std::string("\xff\xff\xff"); sm.hi[1] = std::string("\xff\xff\xff");
      expect("a summary wider than the rows is not reported", x.check().empty());
    }
    std::cerr << "block check(): names each of " << sizeof(cases) / sizeof(*cases) << " kinds of damage\n";
  }
  // empty block
  { block e; expect("empty", e.empty() && e.expand().empty() && e.begin().operator!=(e.end()) == false); }
  if( bad ){ std::cerr << "block tests FAILED: " << bad << "\n"; return 1; }
  std::cerr << "block tests PASSED (" << rs.size() << " rows)\n";
  return 0;
}
#endif
