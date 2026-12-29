// Lookup server, version 2: the families are given as DEFINITIONS, expressions over column(0) (the word), and the rows (TAG + key, word) are built by evaluating them through the engine.
//   qat_serve2 WORDFILE TAG=EXPR ...           also the generators `P` (position+letter) and `T` (each distinct letter), coded here
// commands:  E <key>   P <prefix>   (as before)      C <tag>   the keys of one family and how many words each has: "OK <nkeys>" then "key count" lines
#include "qtl/expr.h"
#include "qtl/store.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  std::vector<std::string> words;
  { std::ifstream in(argv[1]); std::string w; while( std::getline(in, w) ){ if( !w.empty() && w.size() <= 40 && std::all_of(w.begin(), w.end(), [](char c){ return c >= 'a' && c <= 'z'; }) ){ words.push_back(w); } } }
  auto C = [](int i){ return expr(op::column, std::to_string(i)); };
  auto S = [](const std::string &s){ return expr(op::lit, interval(lex::scalar(s))); };
  struct Def { std::string tag; qtl::expr e; bool set; }; std::vector<Def> defs; bool gen_p = false, gen_t = false;
  for( int a = 2; a < argc; ++a ){
    std::string arg = argv[a]; if( arg == "P" ){ gen_p = true; continue; } if( arg == "T" ){ gen_t = true; continue; }
    const auto eq = arg.find('='); const std::string tag = arg.substr(0, eq); std::string text = arg.substr(eq + 1);
    bool set = false; if( !text.empty() && text[0] == '*' ){ set = true; text = text.substr(1); }                       // TAG=*EXPR: EXPR is set-valued (a pack): one row per component
    std::string s(text); auto b = s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r;
    if( !(phrase_parse(b, s.end(), qtl::start_rule, sp, r) && b == s.end()) ){ std::printf("BAD-DEFINITION %s\n", tag.c_str()); return 1; }
    defs.push_back({tag, r, set});
  }
  store s; store::root.clear();
  auto put = [&](const std::string &k, const std::string &w){ s[std::vector<lex::scalar>{}] = row{lex::scalar(k), lex::scalar(w)}; };
  double t0 = now(); std::size_t nrows = 0;
  for( auto const &w : words ){
    const std::vector<qtl::interval> cols{ qtl::interval(lex::scalar(w)) };
    for( auto &d : defs ){
      qtl::interval r = d.e.eval({}, qtl::intvec<lex::scalar>(cols));
      if( r.is_null() || !r.is_point() ){ continue; }                                  // an unknown key: no row
      if( d.set ){ std::vector<std::string> items; if( qtl::operation<>::pack_items(r, items) ){ for( auto const &it : items ){ put(d.tag + it, w); ++nrows; } } continue; }
      put(d.tag + (r.l().value().empty() ? std::string() : (std::string)(lex::string)r.l().value()), w); ++nrows;
    }
    if( gen_p ){ for( std::size_t i = 0; i < w.size() && i < 12; ++i ){ put(std::string("P") + (char)('a' + i) + w[i], w); ++nrows; } }
    if( gen_t ){ std::set<char> seen(w.begin(), w.end()); for( char c : seen ){ put(std::string("T") + c, w); ++nrows; } }
  }
  std::printf("READY %zu %zu %.2f\n", words.size(), nrows, now() - t0); std::fflush(stdout);
  std::string line;
  while( std::getline(std::cin, line) ){
    if( line.size() < 3 ){ continue; }
    const char kind = line[0]; const std::string key = line.substr(2);
    if( kind == 'C' ){                                                                    // the keys of a family and their counts
      std::map<std::string, int> counts; std::string hi = key; ++hi.back();
      for( auto r : s[C(0) >= S(key) && C(0) < S(hi)] ){ counts[(std::string)(lex::string)(*r.begin())]++; }
      std::printf("OK %zu\n", counts.size()); for( auto &kv : counts ){ std::printf("%s %d\n", kv.first.c_str(), kv.second); } std::fflush(stdout); continue;
    }
    expr e = kind == 'E' ? (C(0) == S(key)) : [&]{ std::string hi = key; ++hi.back(); return C(0) >= S(key) && C(0) < S(hi); }();
    traversal_stats::reset(); const double a = now(); std::vector<std::string> got;
    for( auto r : s[e] ){ auto it = r.begin(); ++it; got.push_back((std::string)(lex::string)(*it)); }
    const double d = now() - a;
    std::printf("OK %zu %.3f %lu %lu\n", got.size(), d * 1000, traversal_stats::leaf_rows_evaluated, traversal_stats::vertices_visited);
    for( auto &g : got ){ std::printf("%s\n", g.c_str()); }
    std::fflush(stdout);
  }
}
