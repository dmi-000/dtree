#pragma once
// A recorder of the operations a store is asked to do, and a replay of them (2027-01-01; DESIGN_NOTES 75). The point: the right defaults (when a read splits a leaf, how long a tail may grow, ...)
// depend on what queries really come, and the only exact way to compare two settings on a workload is to run the workload under each. So a process can RECORD its queries, inserts and deletes to a
// file, and `recorder::replay` runs such a file against a store, any number of times, under any settings, and reports the deterministic counters. OFF by default: nothing is recorded unless
// DTREE_RECORD=FILE is in the environment or recorder::start(FILE) is called. The log is a separate file; the store's own file is never written by it.
// Levels (DTREE_RECORD=FILE[:LEVEL[:N]]): "full" (default) writes the constants, enough to replay; "shape" replaces every literal and row value by a placeholder (enough to count shapes and repeats,
// NOT enough to replay); N records one operation in N (queries only; inserts and deletes are always kept, because a replay needs the data to evolve as it did). The writer is not thread-safe, and neither is the engine.
// Line format, tab separated: a sequence number, then Q <expression> | I <row> | D <row>.  <expression> is (OPNUM[:hex(identifier)][=hex(lo)/ma,hex(hi)/ma] child...) in prefix form; a row is its columns, each
// "x" followed by the hex of its encoded bytes, joined by ','. A line that cannot be replayed (an operation kind this encoder does not know) is written as U with the reason.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>
namespace qtl{
namespace recorder{
inline std::ofstream &out(){ static std::ofstream f; return f; }
inline bool &on(){ static bool b = false; return b; }
inline bool &shapes_only(){ static bool b = false; return b; }
inline unsigned long &every(){ static unsigned long n = 1; return n; }
inline unsigned long &seq(){ static unsigned long n = 0; return n; }
inline unsigned long &queries_seen(){ static unsigned long n = 0; return n; }
inline std::string hex(std::string_view s){ static const char *d = "0123456789abcdef"; std::string r; for( unsigned char c : s ){ r += d[c >> 4]; r += d[c & 15]; } return r; }
inline std::string unhex(std::string_view h){ std::string r; auto v = [](char c){ return c <= '9' ? c - '0' : c - 'a' + 10; }; for( std::size_t i = 0; i + 1 < h.size(); i += 2 ){ r += (char)(v(h[i]) * 16 + v(h[i + 1])); } return r; }
inline void stop(){ if( out().is_open() ){ out().flush(); out().close(); } on() = false; }
// start: begin recording to path. level "full" or "shape"; every_n: keep one query in n.
inline bool start(const std::string &path, const std::string &level = "full", unsigned long every_n = 1){
  stop(); out().open(path, std::ios::out | std::ios::trunc); if( !out() ){ return false; }
  shapes_only() = level == "shape"; every() = every_n ? every_n : 1; seq() = 0; queries_seen() = 0; on() = true; return true;
}
// DTREE_RECORD=FILE[:LEVEL[:N]]
inline void init_from_environment(){
  static bool done = false; if( done ){ return; } done = true;
  if( const char *e = std::getenv("DTREE_RECORD") ){
    std::string s(e), level = "full"; unsigned long n = 1; std::string path = s;
    const auto c1 = s.find(':'); if( c1 != std::string::npos ){ path = s.substr(0, c1); const auto rest = s.substr(c1 + 1); const auto c2 = rest.find(':'); level = rest.substr(0, c2); if( c2 != std::string::npos ){ n = std::strtoul(rest.c_str() + c2 + 1, nullptr, 10); } }
    start(path, level, n);
  }
}
// ---- the expression tree <-> text. E is qtl::expr (tree<operation<interval>>): o, identifier, cachevalue, branches.
template<class E> inline bool encode_node(const E &e, std::string &o){
  o += "(" + std::to_string((int)e.o);
  if( e.identifier ){ o += ":" + hex(*e.identifier); }
  if( e.cachevalue ){
    const auto &iv = *e.cachevalue;
    if( shapes_only() ){ o += "=_"; }
    else{ o += "=" + hex(std::string_view(iv.l().value()._this._this)) + "/" + std::to_string((int)iv.l().ma()) + "," + hex(std::string_view(iv.u().value()._this._this)) + "/" + std::to_string((int)iv.u().ma()); }
  }
  for( auto const &b : e.branches ){ o += " "; if( !encode_node(b, o) ){ return false; } }
  o += ")"; return true;
}
template<class E> inline std::string encode(const E &e){ std::string o; return encode_node(e, o) ? o : std::string(); }
template<class E, class Interval, class Scalar> inline E decode_node(std::string_view s, std::size_t &i){
  // grammar above; i is at '('
  ++i; std::size_t j = i; while( j < s.size() && s[j] >= '0' && s[j] <= '9' ){ ++j; }
  const int opn = std::atoi(std::string(s.substr(i, j - i)).c_str()); i = j;
  std::optional<std::string> ident; std::optional<Interval> lit;
  if( i < s.size() && s[i] == ':' ){ ++i; j = i; while( j < s.size() && s[j] != '=' && s[j] != ' ' && s[j] != ')' ){ ++j; } ident = unhex(s.substr(i, j - i)); i = j; }
  if( i < s.size() && s[i] == '=' ){
    ++i; auto field = [&](char stop){ std::size_t k = i; while( k < s.size() && s[k] != stop ){ ++k; } auto r = s.substr(i, k - i); i = k + 1; return std::string(r); };
    const std::string lo = field('/'); const int lma = std::atoi(field(',').c_str()); const std::string hi = field('/');
    std::size_t k = i; while( k < s.size() && s[k] != ' ' && s[k] != ')' ){ ++k; } const int uma = std::atoi(std::string(s.substr(i, k - i)).c_str()); i = k;
    lit = Interval(Scalar(lex::raw(unhex(lo))), (decltype(Interval().l().ma()))lma, Scalar(lex::raw(unhex(hi))), (decltype(Interval().u().ma()))uma);
  }
  std::vector<E> kids;
  while( i < s.size() && s[i] == ' ' ){ ++i; kids.push_back(decode_node<E, Interval, Scalar>(s, i)); }
  ++i;                                                                          // ')'
  if( lit ){ return E((enum op)opn, *lit); }
  if( ident ){ return E((enum op)opn, *ident); }
  return E((enum op)opn, kids);
}
// ---- the events. Called by the store; cheap when off (one flag).
inline void line(const char *kind, const std::string &what){ out() << seq()++ << '\t' << kind << '\t' << what << '\n'; }
template<class Row> inline std::string encode_row(const Row &r){ std::string o; bool first = true; for( auto const &c : r ){ if( !first ){ o += ','; } first = false; o += shapes_only() ? std::string("_") : "x" + hex(std::string_view(c._this._this)); } return o; }
template<class Opt> inline void query(const Opt &e){
  init_from_environment(); if( !on() ){ return; }
  if( (queries_seen()++ % every()) != 0 ){ return; }
  if( !e.has_value() ){ line("U", "a query with no expression (prefix only) is not recorded"); return; }
  const std::string t = encode(*e);
  line(t.empty() ? "U" : "Q", t.empty() ? std::string("expression not encodable") : t);
}
template<class Row> inline void insert(const Row &r){ init_from_environment(); if( on() ){ line("I", encode_row(r)); } }
template<class Row> inline void erase(const Row &r){ init_from_environment(); if( on() ){ line("D", encode_row(r)); } }
}} // end namespaces
