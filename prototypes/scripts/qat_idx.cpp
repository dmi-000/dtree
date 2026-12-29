// Qat-style word queries through explicit lookup tables in ONE store, each row (key, word) with the key a tagged string in column 0, so a lookup is a prefix range on column 0:
//   F: first+last letter        "F" a b           (l.......v, x*a)
//   P: position and letter      "P" pos letter    (..i[sz]e, .j*k*)      one row per word per position
//   S: sorted letters           "S" sig           (anagrams; sub- and super-anagrams by enumerating the sorted letters of the candidates)
//   T: a letter in the word     "T" letter        (words containing q; one row per distinct letter)
// A query = a few lookups (prefix ranges), then the Qat pattern checked on the candidates with MATCH/SEARCH.
//   qat_idx WORDFILE OUTDIR [ROUNDS]
#include "qtl/store.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  std::vector<std::string> words;
  { std::ifstream in(argv[1]); std::string w; while( std::getline(in, w) ){ if( !w.empty() && w.size() <= 40 && std::all_of(w.begin(), w.end(), [](char c){ return c >= 'a' && c <= 'z'; }) ){ words.push_back(w); } } }
  const std::string outdir = argv[2]; const int rounds = argc > 3 ? std::atoi(argv[3]) : 3;
  if( auto e = std::getenv("MIN_ROWS") ){ store::split_min_rows = std::atoi(e); }
  auto C = [](int i){ return expr(op::column, std::to_string(i)); };
  auto S = [](const std::string &s){ return expr(op::lit, interval(lex::scalar(s))); };
  store s; store::root.clear();
  double t0 = now(); std::size_t nrows = 0;
  auto put = [&](const std::string &k, const std::string &w){ s[std::vector<lex::scalar>{}] = row{lex::scalar(k), lex::scalar(w)}; ++nrows; };
  for( auto const &w : words ){
    put(std::string("F") + w.front() + w.back(), w);
    for( std::size_t i = 0; i < w.size() && i < 12; ++i ){ put(std::string("P") + (char)('a' + i) + w[i], w); }       // position as a letter (a = 1st)
    std::string sig = w; std::sort(sig.begin(), sig.end()); put("S" + sig, w);
    std::set<char> seen(w.begin(), w.end()); for( char c : seen ){ put(std::string("T") + c, w); }
  }
  #ifdef HAVE_SPLIT_COUNTERS
  #endif
  std::printf("%zu words, %zu index rows loaded in %.2f s\n", words.size(), nrows, now() - t0);
  auto key_eq = [&](const std::string &k){ return C(0) == S(k); };
  auto key_prefix = [&](const std::string &k){ std::string hi = k; ++hi.back(); return C(0) >= S(k) && C(0) < S(hi); };
  auto MATCH = [&](const std::string &re){ return expr(op::match, {C(1), S(re)}); };
  auto SEARCH = [&](const std::string &re){ return expr(op::search, {C(1), S(re)}); };
  auto sorted = [](std::string x){ std::sort(x.begin(), x.end()); return x; };
  // each query: a list of candidate predicates (unioned) and the check applied to each lookup's rows
  struct Q { const char *id, *qat; std::function<std::vector<expr>()> look; };
  std::vector<Q> qs = {
    {"Q1", "l.......v",  [&]{ return std::vector<expr>{ key_eq("Flv") && MATCH("l.......v") }; }},
    {"Q2", "..i[sz]e",   [&]{ return std::vector<expr>{ key_eq("Pci") && MATCH("..i[sz]e") }; }},
    {"Q3", "x*a",        [&]{ return std::vector<expr>{ key_eq("Fxa") }; }},
    {"Q4", "*xj*",       [&]{ return std::vector<expr>{ key_eq("Tj") && SEARCH("xj") }; }},
    {"Q5", ".j*k*",      [&]{ return std::vector<expr>{ key_eq("Pbj") && MATCH(".j.*k.*") }; }},
    {"Q6", "/triangle",  [&]{ return std::vector<expr>{ key_eq("S" + sorted("triangle")) }; }},
    {"Q7", "/triangle.", [&]{ std::vector<expr> v; for( char c = 'a'; c <= 'z'; ++c ){ v.push_back(key_eq("S" + sorted(std::string("triangle") + c))); } return v; }},
    {"Q8", "7-:*/rpoyesdif", [&]{ std::vector<expr> v; const std::string L = "rpoyesdif"; for( unsigned m = 1; m < (1u << L.size()); ++m ){ std::string sub; for( std::size_t i = 0; i < L.size(); ++i ){ if( m >> i & 1 ){ sub += L[i]; } } if( sub.size() >= 7 ){ v.push_back(key_eq("S" + sorted(sub))); } } return v; }},
    {"Q9", "/qxz*",      [&]{ return std::vector<expr>{ key_eq("Tq") && SEARCH("x") && SEARCH("z") }; }},
    {"Q10", "-8:/aeiou*", [&]{ return std::vector<expr>{ key_eq("Tu") && MATCH(".?.?.?.?.?.?.?.?") && SEARCH("a") && SEARCH("e") && SEARCH("i") && SEARCH("o") }; }},
  };
  (void)key_prefix;
  for( int round = 1; round <= rounds; ++round ){
    for( auto &q : qs ){
      auto looks = q.look();
      traversal_stats::reset(); unsigned long evaluated = 0, visited = 0, pruned = 0; std::set<std::string> got;
      const double a = now();
      for( auto &e : looks ){ traversal_stats::reset(); for( auto r : s[e] ){ auto it = r.begin(); ++it; got.insert((std::string)(lex::string)(*it)); } evaluated += traversal_stats::leaf_rows_evaluated; visited += traversal_stats::vertices_visited; pruned += traversal_stats::vertices_pruned; }
      const double d = now() - a;
      if( round == rounds ){ std::ofstream o(outdir + "/idx_" + q.id + ".txt"); for( auto &g : got ){ o << g << "\n"; } }
      std::printf("round %d %-4s %-16s lookups %3zu  answers %6zu  rows evaluated %8lu  vertices visited %6lu  subtrees pruned %5lu  %8.2f ms\n", round, q.id, q.qat, looks.size(), got.size(), evaluated, visited, pruned, d * 1000);
    }
  }
  std::size_t leaves = 0; for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ ++leaves; } }
  std::printf("leaves at the end: %zu\n", leaves);
}
