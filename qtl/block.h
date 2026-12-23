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
    encode_row(bytes_, r);
    bytes_ += row_end();
    ++n_;
    ++summary_.count;
    summary_.min_cols = std::min(summary_.min_cols, r.size());
    for( std::size_t c=0;c<r.size();++c ){ summary_.note(c, std::string_view(r[c]._this._this)); }
    ++generation_;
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
    for( auto it = v.begin(), e = v.end(); it != e; ++it ){
      row_cursor c(*it);
      (lower(c.expand()) ? ret.first : ret.second).append_framed(std::string_view(it.p, it.e1 - it.p), c);
    }
    return ret;
  }
  // The same, deciding by one column and expanding no row: lower(v) is asked about the column's value as a
  // scalar that views the buffer; a row without the column goes to the first block (the router's rule).
  template<class F>
  std::pair<block, block> split_column(std::size_t column, F lower) const {
    std::pair<block, block> ret;
    lex_t v = view();
    for( auto it = v.begin(), e = v.end(); it != e; ++it ){
      row_cursor c(*it);
      const auto bytes = c.column_view(column);
      const bool low = !bytes || lower(lex::scalar(*bytes));
      (low ? ret.first : ret.second).append_framed(std::string_view(it.p, it.e1 - it.p), c);
    }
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
    for( auto it = v.begin(), e = v.end(); it != e; ++it ){
      const std::size_t a = it.p - base, framed_end = it.e1 - base;     // the element and its terminator
      if( match(std::string_view(it.p, it.e0 - it.p)) ){
        ++gone;
        row_cursor c(*it);
        fewest_gone = std::min(fewest_gone, c.size());
        c.for_each_column([&](std::size_t i, std::string_view v){
          if( i < summary_.lo.size() && ((summary_.lo[i] && v == *summary_.lo[i]) || (summary_.hi[i] && v == *summary_.hi[i])) ){ extreme_gone = true; }
        });
        continue;
      }
      if( w != a ){ std::memmove(base + w, base + a, framed_end - a); }
      w += framed_end - a;
    }
    if( !gone ){ return 0; }
    bytes_.resize(w);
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
  void append_framed(std::string_view framed, const row_cursor &c){
    bytes_.append(framed.data(), framed.size());
    ++n_;
    ++summary_.count;
    std::size_t cols = 0;
    c.for_each_column([&](std::size_t i, std::string_view v){ summary_.note(i, v); cols = i + 1; });
    summary_.min_cols = std::min(summary_.min_cols, cols);
  }
  // the summary from the bytes: one pass over every row
  void recompute_summary(){
    summary_ = block_summary();
    for( auto c : *this ){
      ++summary_.count;
      std::size_t cols = 0;
      c.for_each_column([&](std::size_t i, std::string_view v){ summary_.note(i, v); cols = i + 1; });
      summary_.min_cols = std::min(summary_.min_cols, cols);
    }
    n_ = summary_.count;
  }
  std::string bytes_;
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
#include <new>
static std::size_t g_allocations = 0;       // every operator new in this test program
void *operator new(std::size_t n){ ++g_allocations; if( void *p = std::malloc(n ? n : 1) ){ return p; } throw std::bad_alloc(); }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
int main(){
  using qtl::row; using qtl::rows; using qtl::block; using std::string;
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
  // empty block
  { block e; expect("empty", e.empty() && e.expand().empty() && e.begin().operator!=(e.end()) == false); }
  if( bad ){ std::cerr << "block tests FAILED: " << bad << "\n"; return 1; }
  std::cerr << "block tests PASSED (" << rs.size() << " rows)\n";
  return 0;
}
#endif
