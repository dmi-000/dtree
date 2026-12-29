// Range-exact EXP, LN, SQRT in a store: the same queries with splitting on (leaves pruned through ranges) and off (one leaf, every row evaluated as a point) must return the same rows.
#include "qtl/store.h"
#include <iostream>
#include <random>
using namespace qtl;
int main(int argc, char **argv){
  const bool split = argc > 1 ? std::atoi(argv[1]) != 0 : true;
  const int N = argc > 2 ? std::atoi(argv[2]) : 20000;
  const bool selective = argc > 3 ? std::atoi(argv[3]) != 0 : false;
  const bool nostr = argc > 4 ? std::atoi(argv[4]) != 0 : false;
  store::split_on_read = split;
  if( std::getenv("NOFR") ){ qtl::use_function_ranges = false; }
  std::mt19937_64 rng(42);
  auto col = []{ return expr(op::column, std::string("0")); };
  auto lit = [](double v){ return expr(op::lit, interval(lex::scalar(lex::number(v)))); };
  auto num = [](const std::string &t){ return lex::scalar(lex::number(lex::number::sem(t))); };
  store s; store::root.clear();
  auto decimal = [&](double lo, double hi){ double u = std::uniform_real_distribution<double>(std::log10(lo), std::log10(hi))(rng); char b[64]; std::snprintf(b, sizeof b, "%.6g", std::pow(10.0, u)); return std::string(b); };
  const char *words[] = {"abc", "zzz", "m", "hello", "0x"};
  for( int i = 0; i < N; ++i ){
    const int k = rng() % 100; lex::scalar v;
    if( k < 45 ){ v = num(decimal(1e-3, 1e6)); }
    else if( k < 60 ){ v = num("-" + decimal(1e-3, 1e5)); }
    else if( k < 65 ){ v = num("0"); }
    else if( k < 75 && !nostr ){ v = lex::scalar(std::string(words[rng() % 5])); }
    else{ v = num(std::to_string((int)(rng() % 2000) - 500)); }
    s[std::vector<lex::scalar>{}] = row{v};
  }
  // fragment the store with plain comparisons (these are what splits on read)
  for( int i = 0; i < 400; ++i ){ double t = std::uniform_real_distribution<double>(-1000, 1e6)(rng); long long n = 0; for( auto r : s[col() > lit(t)] ){ (void)r; ++n; } }
  std::size_t leaves = 0; for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ ++leaves; } }
  using namespace std::string_literals;
  auto call = [&](const char *f){ return expr(operation(op::function, std::string(f)), {col(), lit(20)}); };
  unsigned long long all = 0; unsigned long skipped = 0, evaluated = 0, rows = 0, pruned = 0, accepted_leaves = 0, accepted_rows = 0, visited = 0; int queries = 0;
  for( int i = 0; i < 700; ++i ){
    const int kind = i % 6; double t = std::uniform_real_distribution<double>(std::log10(1e-3), std::log10(1e6))(rng); t = std::pow(10.0, t); if( rng() % 3 == 0 ){ t = -t; } if( rng() % 7 == 0 ){ t = (double)(int)t; }
    expr e;
    if( selective ){                                                // predicates that most rows fail: the tails of the distribution
      const double L = std::uniform_real_distribution<double>(5, 13)(rng), S = std::pow(10.0, std::uniform_real_distribution<double>(1, 3)(rng)), E = std::uniform_real_distribution<double>(7, 300)(rng);
      e = kind == 0 ? call("LN") > lit(L) : kind == 1 ? call("LN") < lit(-L / 2) : kind == 2 ? call("EXP") > lit(std::pow(10.0, E / 2.3026)) : kind == 3 ? call("EXP") < lit(std::exp(-L))
        : kind == 4 ? call("SQRT") > lit(S) : call("SQRT") < lit(1.0 / S);
    }else
    e = kind == 0 ? call("LN") > lit(std::fabs(t) / 1e5) : kind == 1 ? call("LN") < lit(std::log(std::fabs(t)+1)) : kind == 2 ? call("EXP") >= lit(std::fabs(t)) : kind == 3 ? call("EXP") < lit(std::fabs(t) / 1e3)
         : kind == 4 ? call("SQRT") < lit(std::fabs(t) / 100) : call("SQRT") >= lit(std::fabs(t) / 100);
    traversal_stats::reset();
    unsigned long long sum = 0; unsigned long n = 0;
    for( auto r : s[e] ){ ++n; for( auto const &c : r ){ unsigned long long h = 1469598103934665603ull; for( unsigned char b : std::string_view(c._this._this) ){ h = (h ^ b) * 1099511628211ull; } sum += h; } }
    all = all * 1000003ull + sum + n; rows += n; skipped += traversal_stats::leaves_skipped; evaluated += traversal_stats::leaf_rows_evaluated; pruned += traversal_stats::vertices_pruned; accepted_leaves += traversal_stats::leaves_accepted; accepted_rows += traversal_stats::rows_accepted; visited += traversal_stats::vertices_visited; ++queries;
  }
  std::printf("split %d: %d rows stored, %zu leaves, %d queries, %lu rows returned, checksum %016llx, leaves skipped %lu, subtrees pruned %lu, vertices visited %lu, leaves accepted whole %lu (%lu rows), rows evaluated %lu\n", (int)split, N, leaves, queries, rows, all, skipped, pruned, visited, accepted_leaves, accepted_rows, evaluated);
}
