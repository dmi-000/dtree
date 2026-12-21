#pragma once
// block: one leaf's rows held as their serialised bytes.
//
// A block's bytes are exactly what `rows::lex_t` (lex::vector<lex::vector<lex::scalar>>)
// holds for the same rows, so a saved leaf is the block's bytes unchanged and a database
// written before blocks existed reads as blocks. Nothing is kept per row: no scalars, no
// heap objects. Rows are unordered; insert appends and erase rewrites the bytes.
//
// Every column prefix is empty in this form. The format keeps the room for them (see
// PREFIX_COMPRESSION_PLAN.md, sections 3 and 6); phase 4 fills them in.
#include "row.h"
#include "container.h"
#include <memory>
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
  const lex_t &bytes() const { return r_; }
private:
  lex_t r_;
};

class block {
public:
  using lex_t = rows::lex_t;
  // The bytes are shared between copies and cloned by the first writer. A query takes a
  // copy of the block (a pointer) and reads it while the store is free to insert or erase.
  block() : p_(std::make_shared<lex_t>()) {}
  explicit block(const rows &rs) : block() { for( auto const &r : rs ){ insert(r); } }
  // adopt serialised bytes (a loaded leaf); counts the rows once
  explicit block(lex_t bytes) : p_(std::make_shared<lex_t>(std::move(bytes))) {
    for( auto it = p_->begin(), e = p_->end(); it != e; ++it ){ ++n_; }
  }

  std::size_t size() const { return n_; }
  bool empty() const { return n_ == 0; }
  const lex_t &bytes() const { return *p_; }

  void insert(const row &r){
    row::lex_t l;
    for( auto const &x : r ){ l.push_back(x); }
    own().push_back(l);
    ++n_;
  }

  // removes every row equal to r; returns how many
  std::size_t erase(const row &r){
    std::size_t gone = 0;
    lex_t keep;
    for( auto c : *this ){
      if( c.expand() == r ){ ++gone; } else { keep.push_back(c.bytes()); }
    }
    if( gone ){ p_ = std::make_shared<lex_t>(std::move(keep)); n_ -= gone; }
    return gone;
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
  const_iterator begin() const { return const_iterator(p_->begin()); }
  const_iterator end()   const { return const_iterator(p_->end()); }

  rows expand() const {
    rows ret;
    for( auto c : *this ){ ret.push_back(c.expand()); }
    return ret;
  }

  // Partition by `lower`: rows for which it is true go to the first block, the rest to the
  // second. The caller passes the router's rule (store::below) so insert, delete and split
  // cannot disagree.
  template<class F>
  std::pair<block, block> split(F lower) const {
    std::pair<block, block> ret;
    for( auto c : *this ){
      auto r = c.expand();
      (lower(r) ? ret.first : ret.second).append(c.bytes());
    }
    return ret;
  }

private:
  void append(const row::lex_t &r){ own().push_back(r); ++n_; }
  lex_t &own(){ if( p_.use_count() > 1 ){ p_ = std::make_shared<lex_t>(*p_); } return *p_; }
  std::shared_ptr<lex_t> p_;
  std::size_t n_ = 0;
};

} // end namespace qtl

#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1 + defined TEST_H
#include <iostream>
#include <set>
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
  // empty block
  { block e; expect("empty", e.empty() && e.expand().empty() && e.begin().operator!=(e.end()) == false); }
  if( bad ){ std::cerr << "block tests FAILED: " << bad << "\n"; return 1; }
  std::cerr << "block tests PASSED (" << rs.size() << " rows)\n";
  return 0;
}
#endif
