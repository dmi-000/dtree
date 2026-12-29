// Can the store be indexed for Qat-style word queries (quinapalus.com/qat.html)? A word list with DERIVED COLUMNS, so that each Qat feature becomes ranges and prefixes on columns:
//   col 0 length, 1 word, 2 reversed word, 3 sorted letters (the anagram key), 4..29 the count of each letter a..z, 30..41 the letter at positions 1..12 ("-" past the end)
// mode "derived": those rows, queries as predicates on the derived columns (with a MATCH/SEARCH check where the columns only narrow). mode "base": one column (the word), queries as MATCH/SEARCH only.
//   build/qat_exp MODE WORDFILE OUTDIR [ROUNDS]            env MIN_ROWS: store::split_min_rows
#include "qtl/store.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <functional>
#include <iostream>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  const bool derived = std::string(argv[1]) == "derived";
  std::vector<std::string> words;
  { std::ifstream in(argv[2]); std::string w; while( std::getline(in, w) ){ if( !w.empty() && w.size() <= 40 && std::all_of(w.begin(), w.end(), [](char c){ return c >= 'a' && c <= 'z'; }) ){ words.push_back(w); } } }
  const std::string outdir = argv[3]; const int rounds = argc > 4 ? std::atoi(argv[4]) : 3;
  if( auto e = std::getenv("MIN_ROWS") ){ store::split_min_rows = std::atoi(e); }
  auto C = [](int i){ return expr(op::column, std::to_string(i)); };
  auto N = [](double v){ return expr(op::lit, interval(lex::scalar(lex::number(v)))); };
  auto S = [](const std::string &s){ return expr(op::lit, interval(lex::scalar(s))); };
  auto prefix = [&](int c, std::string p){ std::string hi = p; ++hi.back(); return C(c) >= S(p) && C(c) < S(hi); };
  auto MATCH = [&](int c, const std::string &re){ return expr(op::match, {C(c), S(re)}); };
  auto SEARCH = [&](int c, const std::string &re){ return expr(op::search, {C(c), S(re)}); };
  store s; store::root.clear();
  double t0 = now();
  for( auto const &w : words ){
    if( !derived ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(w)}; continue; }
    std::string rev(w.rbegin(), w.rend()), sig = w; std::sort(sig.begin(), sig.end());
    int cnt[26] = {0}; for( char c : w ){ ++cnt[c - 'a']; }
    row r; r.push_back(lex::scalar(lex::number((double)w.size()))); r.push_back(lex::scalar(w)); r.push_back(lex::scalar(rev)); r.push_back(lex::scalar(sig));
    for( int i = 0; i < 26; ++i ){ r.push_back(lex::scalar(lex::number((double)cnt[i]))); }
    for( int i = 0; i < 12; ++i ){ r.push_back(lex::scalar(i < (int)w.size() ? std::string(1, w[i]) : std::string("-"))); }
    s[std::vector<lex::scalar>{}] = r;
  }
  std::printf("%s: %zu words loaded in %.2f s\n", derived ? "derived" : "base", words.size(), now() - t0);
  const int WORD = derived ? 1 : 0;
  struct Q { const char *id, *qat; std::function<expr()> d; std::function<expr()> b; };
  auto cnt = [&](char l){ return 4 + (l - 'a'); };
  std::vector<Q> qs = {
    {"Q1", "l.......v", [&]{ return C(0) == N(9) && prefix(1, "l") && prefix(2, "v"); }, [&]{ return MATCH(0, "l.......v"); }},
    {"Q2", "..i[sz]e",  [&]{ return C(0) == N(5) && C(32) == S("i") && (C(33) == S("s") || C(33) == S("z")) && C(34) == S("e"); }, [&]{ return MATCH(0, "..i[sz]e"); }},
    {"Q3", "x*a",       [&]{ return prefix(1, "x") && prefix(2, "a"); }, [&]{ return MATCH(0, "x.*a"); }},
    {"Q4", "*xj*",      [&]{ return C(cnt('x')) >= N(1) && C(cnt('j')) >= N(1) && SEARCH(1, "xj"); }, [&]{ return SEARCH(0, "xj"); }},
    {"Q5", ".j*k*",     [&]{ return C(31) == S("j") && C(cnt('k')) >= N(1) && MATCH(1, ".j.*k.*"); }, [&]{ return MATCH(0, ".j.*k.*"); }},
    {"Q6", "/triangle", [&]{ return C(3) == S("aegilnrt"); }, nullptr},
    {"Q7", "/triangle.", [&]{ expr e = C(0) == N(9); for( char l : std::string("triangle") ){ e = e && C(cnt(l)) >= N(1); } return e; }, nullptr},
    {"Q8", "7-:*/rpoyesdif", [&]{ expr e = C(0) >= N(7); for( char l = 'a'; l <= 'z'; ++l ){ e = e && (std::string("rpoyesdif").find(l) == std::string::npos ? C(cnt(l)) == N(0) : C(cnt(l)) <= N(1)); } return e; }, nullptr},
    {"Q9", "/qxz*",     [&]{ return C(cnt('q')) >= N(1) && C(cnt('x')) >= N(1) && C(cnt('z')) >= N(1); }, nullptr},
    {"Q10", "-8:/aeiou*", [&]{ expr e = C(0) <= N(8); for( char l : std::string("aeiou") ){ e = e && C(cnt(l)) >= N(1); } return e; }, nullptr},
  };
  (void)WORD;
  for( int round = 1; round <= rounds; ++round ){
    for( auto &q : qs ){
      if( !derived && !q.b ){ continue; }
      expr e = derived ? q.d() : q.b();
      traversal_stats::reset();
      const double a = now(); std::vector<std::string> got;
      for( auto r : s[e] ){ auto it = r.begin(); if( derived ){ ++it; } got.push_back((std::string)(lex::string)(*it)); }
      const double d = now() - a;
      std::sort(got.begin(), got.end());
      if( round == rounds ){ std::ofstream o(outdir + "/" + (derived ? "derived_" : "base_") + q.id + ".txt"); for( auto &g : got ){ o << g << "\n"; } }
      std::printf("round %d %-4s %-16s answers %6zu  rows evaluated %7lu  vertices visited %6lu  subtrees pruned %5lu  %8.1f ms\n", round, q.id, q.qat, got.size(), traversal_stats::leaf_rows_evaluated, traversal_stats::vertices_visited, traversal_stats::vertices_pruned, d * 1000);
    }
  }
  std::size_t leaves = 0; for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ ++leaves; } }
  std::printf("leaves at the end: %zu\n", leaves);
}
