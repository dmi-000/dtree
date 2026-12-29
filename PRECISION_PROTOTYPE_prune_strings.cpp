// LEFT and SUBSTR range-exact in a store of words: prefix-style predicates, splitting on (pruned through ranges) and off (one leaf, every row evaluated) must return the same rows.
#include "qtl/store.h"
#include <iostream>
#include <random>
using namespace qtl;
int main(int argc, char **argv){
  const bool split = argc > 1 ? std::atoi(argv[1]) != 0 : true;
  const int N = argc > 2 ? std::atoi(argv[2]) : 20000;
  store::split_on_read = split;
  if( std::getenv("NOFR") ){ qtl::use_function_ranges = false; }
  std::mt19937_64 rng(5);
  auto col = []{ return expr(op::column, std::string("0")); };
  auto num = [](double v){ return expr(op::lit, interval(lex::scalar(lex::number(v)))); };
  auto str = [](const std::string &s){ return expr(op::lit, interval(lex::scalar(s))); };
  auto word = [&](){ std::string w; int len = 3 + rng() % 8; for( int i = 0; i < len; ++i ){ w += (char)('a' + (rng() % 100 < 60 ? rng() % 6 : rng() % 26)); } return w; };   // skewed towards a-f: prefixes recur
  store s; store::root.clear();
  for( int i = 0; i < N; ++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(word())}; }
  for( int i = 0; i < 400; ++i ){ for( auto r : s[col() > str(word())] ){ (void)r; } }                    // fragment with plain comparisons
  std::size_t leaves = 0; for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ ++leaves; } }
  auto call = [&](const char *f, std::vector<expr> args){ args.insert(args.begin(), col()); return expr(operation(op::function, std::string(f)), args); };
  unsigned long long all = 0; unsigned long evaluated = 0, rows = 0, pruned = 0, visited = 0, skipped = 0; int queries = 0;
  for( int i = 0; i < 600; ++i ){
    const std::string w = word(); const int n = 1 + rng() % 4;
    expr e;
    switch( i % 5 ){
      case 0: e = call("LEFT", {num(n)}) == str(w.substr(0, n)); break;                              // starts with
      case 1: e = call("LEFT", {num(2)}) > str(w.substr(0, 2)); break;
      case 2: e = call("LEFT", {num(3)}) <= str(w.substr(0, 3)); break;
      case 3: e = call("SUBSTR", {num(1), num(n)}) == str(w.substr(0, n)); break;
      default: e = call("SUBSTR", {num(2), num(2)}) == str(w.substr(1, 2)); break;                    // not at the start of the string: prunable only inside a common prefix
    }
    traversal_stats::reset();
    unsigned long long sum = 0; unsigned long cnt = 0;
    for( auto r : s[e] ){ ++cnt; for( auto const &c : r ){ unsigned long long h = 1469598103934665603ull; for( unsigned char b : std::string_view(c._this._this) ){ h = (h ^ b) * 1099511628211ull; } sum += h; } }
    all = all * 1000003ull + sum + cnt; rows += cnt; evaluated += traversal_stats::leaf_rows_evaluated; pruned += traversal_stats::vertices_pruned; visited += traversal_stats::vertices_visited; skipped += traversal_stats::leaves_skipped; ++queries;
  }
  std::printf("split %d%s: %d words, %zu leaves, %d queries, %lu rows returned, checksum %016llx, subtrees pruned %lu, leaves skipped %lu, vertices visited %lu, rows evaluated %lu\n", (int)split, std::getenv("NOFR") ? " (function ranges OFF)" : "", N, leaves, queries, rows, all, pruned, skipped, visited, evaluated);
}
