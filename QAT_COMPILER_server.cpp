// Lookup server for the Qat compiler prototype: loads the index rows (families F, R, P, S, T) into a store and answers
//   E <key>   the words whose column 0 equals <key>          P <prefix>   the words whose column 0 starts with <prefix>
// each answer: "OK <count> <ms> <rows_evaluated> <vertices_visited>" then one word per line.
#include "qtl/store.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  std::vector<std::string> words;
  { std::ifstream in(argv[1]); std::string w; while( std::getline(in, w) ){ if( !w.empty() && w.size() <= 40 && std::all_of(w.begin(), w.end(), [](char c){ return c >= 'a' && c <= 'z'; }) ){ words.push_back(w); } } }
  auto C = [](int i){ return expr(op::column, std::to_string(i)); };
  auto S = [](const std::string &s){ return expr(op::lit, interval(lex::scalar(s))); };
  store s; store::root.clear();
  auto put = [&](const std::string &k, const std::string &w){ s[std::vector<lex::scalar>{}] = row{lex::scalar(k), lex::scalar(w)}; };
  for( auto const &w : words ){
    put(std::string("F") + w.front() + w.back(), w);                                            // first and last letter
    put("R" + std::string(w.rbegin(), w.rend()), w);                                            // the reversed word
    for( std::size_t i = 0; i < w.size() && i < 12; ++i ){ put(std::string("P") + (char)('a' + i) + w[i], w); }   // position (a = first) and letter
    std::string sig = w; std::sort(sig.begin(), sig.end()); put("S" + sig, w);                  // sorted letters
    std::set<char> seen(w.begin(), w.end()); for( char c : seen ){ put(std::string("T") + c, w); }   // each letter present
  }
  std::printf("READY %zu\n", words.size()); std::fflush(stdout);
  std::string line;
  while( std::getline(std::cin, line) ){
    if( line.size() < 3 ){ continue; }
    const char kind = line[0]; const std::string key = line.substr(2);
    expr e = kind == 'E' ? (C(0) == S(key)) : [&]{ std::string hi = key; ++hi.back(); return C(0) >= S(key) && C(0) < S(hi); }();
    traversal_stats::reset(); const double a = now(); std::vector<std::string> got;
    for( auto r : s[e] ){ auto it = r.begin(); ++it; got.push_back((std::string)(lex::string)(*it)); }
    const double d = now() - a;
    std::printf("OK %zu %.3f %lu %lu\n", got.size(), d * 1000, traversal_stats::leaf_rows_evaluated, traversal_stats::vertices_visited);
    for( auto &g : got ){ std::printf("%s\n", g.c_str()); }
    std::fflush(stdout);
  }
}
