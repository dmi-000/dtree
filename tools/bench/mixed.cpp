// What does splitting cost under MIXED queries? A Wisconsin-style table (11 integer columns) and 16 kinds of query on different columns, each asked ROUNDS
// times with new values every time, once with store::split_on_read on and once off (separate processes: the lattice is process-wide). Prints, per kind, the
// time per query and the rows returned (answers must be identical in the two modes), and what splitting did: leaves at the end, splits made, rows in the leaves
// that were split, time inside split_at_path against all query time.
//   build/mixed ROWS ROUNDS SPLIT(0|1) [SEED] [KIND] [FIT]       KIND: run only the query kind with that number (1-16), for a clean per-kind figure
#include "qtl/store.h"
#include <chrono>
#include <cstdio>
#include <functional>
#include <iostream>
#include <random>
using namespace qtl;
static void shuffle_portable(std::vector<int> &v, std::mt19937_64 &g){      // std::shuffle gives a different order with libc++ and libstdc++: the counter gate's baseline must not depend on the standard library
  for( std::size_t i = v.size(); i > 1; --i ){ std::swap(v[i - 1], v[(std::size_t)(g() % i)]); }
}
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  const int N = argc > 1 ? std::atoi(argv[1]) : 10000, R = argc > 2 ? std::atoi(argv[2]) : 20;
  store::split_on_read = argc > 3 ? std::atoi(argv[3]) != 0 : true;
  const unsigned seed = argc > 4 ? std::atoi(argv[4]) : 1;
  const int only = argc > 5 ? std::atoi(argv[5]) : 0;
  const int fit = argc > 6 ? std::atoi(argv[6]) : 0;
#ifdef HAVE_SPLIT_POLICY
  if( std::getenv("RANKED") ){ qtl::use_ranked_hinted_splits = std::atoi(std::getenv("RANKED")) != 0; }
  if( auto e = std::getenv("MIN_ROWS") ){ store::split_min_rows = std::atoi(e); }              // the split policy settings, from the environment (see store.h)
  if( auto e = std::getenv("WASTE_FACTOR") ){ store::split_waste_factor = std::atof(e); }
  if( auto e = std::getenv("VERTEX_ROWS") ){ store::split_vertex_rows = std::atof(e); }
#endif
  if( auto e = std::getenv("SAMPLED_SPLIT") ){ qtl::use_sampled_split_candidates = std::atoi(e) != 0; }   // DESIGN_NOTES 65b (default on)
  if( auto e = std::getenv("LEAF_SEEK") ){ qtl::use_leaf_seek = std::atoi(e) != 0; }                       // DESIGN_NOTES 66 (default on)
  std::mt19937_64 rng(seed);
  auto col = [](int i){ return expr(op::column, std::to_string(i)); };
  auto lit = [](long v){ return expr(op::lit, interval(lex::scalar((int)v))); };
  // the table: c0 unique2 (0..N-1 in order), c1 unique1 (a permutation), c2 two, c3 four, c4 ten, c5 twenty, c6 onePercent, c7 tenPercent,
  // c8 twentyPercent, c9 fiftyPercent, c10 oddOnePercent (as in the Wisconsin benchmark, from unique1)
  std::vector<int> perm(N); for( int i = 0; i < N; ++i ){ perm[i] = i; }
  shuffle_portable(perm, rng);
  store s; store::root.clear();
  double t_load = now();
  for( int i = 0; i < N; ++i ){
    const int u1 = perm[i];
    s[std::vector<lex::scalar>{}] = row{lex::scalar(i), lex::scalar(u1), lex::scalar(u1 % 2), lex::scalar(u1 % 4), lex::scalar(u1 % 10), lex::scalar(u1 % 20),
                                        lex::scalar(u1 % 100), lex::scalar(u1 % 10), lex::scalar(u1 % 5), lex::scalar(u1 % 2), lex::scalar((u1 % 100) * 2 + 1)};
  }
  t_load = now() - t_load;
  struct Kind { const char *name; std::function<expr(std::mt19937_64 &)> make; };
  auto v = [&](std::mt19937_64 &g, long n){ return (long)(g() % n); };
  std::vector<Kind> kinds{
    {"c0 == v            (1 row, unique2)",      [&](auto &g){ return col(0) == lit(v(g, N)); }},
    {"c1 == v            (1 row, unique1)",      [&](auto &g){ return col(1) == lit(v(g, N)); }},
    {"c0 in a 1% range",                         [&](auto &g){ long a = v(g, N - N / 100); return col(0) >= lit(a) && col(0) < lit(a + N / 100); }},
    {"c1 in a 1% range",                         [&](auto &g){ long a = v(g, N - N / 100); return col(1) >= lit(a) && col(1) < lit(a + N / 100); }},
    {"c0 in a 10% range",                        [&](auto &g){ long a = v(g, N - N / 10); return col(0) >= lit(a) && col(0) < lit(a + N / 10); }},
    {"c1 in a 10% range",                        [&](auto &g){ long a = v(g, N - N / 10); return col(1) >= lit(a) && col(1) < lit(a + N / 10); }},
    {"c6 == v            (onePercent)",          [&](auto &g){ return col(6) == lit(v(g, 100)); }},
    {"c7 == v            (tenPercent)",          [&](auto &g){ return col(7) == lit(v(g, 10)); }},
    {"c4 == v            (ten)",                 [&](auto &g){ return col(4) == lit(v(g, 10)); }},
    {"c5 == v            (twenty)",              [&](auto &g){ return col(5) == lit(v(g, 20)); }},
    {"c3 == v            (four)",                [&](auto &g){ return col(3) == lit(v(g, 4)); }},
    {"c2 == v            (two)",                 [&](auto &g){ return col(2) == lit(v(g, 2)); }},
    {"c6 == v && c7 == w",                       [&](auto &g){ return col(6) == lit(v(g, 100)) && col(7) == lit(v(g, 10)); }},
    {"c0 < v && c1 > w",                         [&](auto &g){ return col(0) < lit(v(g, N)) && col(1) > lit(N - 1 - v(g, N / 10)); }},
    {"c8 == v            (twentyPercent)",       [&](auto &g){ return col(8) == lit(v(g, 5)); }},
    {"c10 == v           (oddOnePercent)",       [&](auto &g){ return col(10) == lit(v(g, 100) * 2 + 1); }},
  };
  // ARITH=1 appends kinds that compare arithmetic over TWO columns with a constant: hints() gives these no split, so only the sampled fallback (DESIGN_NOTES 65b) can cut for them.
  if( std::getenv("ARITH") && std::atoi(std::getenv("ARITH")) ){
    auto plus = [](const expr &a, const expr &b){ return expr(op::plus, {a, b}); };
    auto times = [](const expr &a, const expr &b){ return expr(op::multiplies, {a, b}); };
    kinds.push_back({"c1 + c6 > v        (two columns)", [&, plus](auto &g){ return plus(col(1), col(6)) > lit(N + 99 - 1 - v(g, N / 20)); }});
    kinds.push_back({"c0 * c6 > v        (two columns)", [&, times](auto &g){ return times(col(0), col(6)) > lit((long)(N - 1) * 99 - v(g, (long)N * 5)); }});
    kinds.push_back({"c0 + c1 < v        (two columns)", [&, plus](auto &g){ return plus(col(0), col(1)) < lit(v(g, N / 10) + 1); }});
  }
#ifdef HAVE_SPLIT_COUNTERS
  store::split_attempts = store::splits_made = store::split_rows = 0; store::split_seconds = 0;
  store::split_leaf_calls = 0; store::split_leaf_seconds = 0;
#endif
  std::vector<double> t(kinds.size(), 0); std::vector<long long> rows(kinds.size(), 0), asked(kinds.size(), 0);
  struct Stat { unsigned long long visited = 0, pruned = 0, evaluated = 0, yielded = 0, sum = 0; };
  std::vector<Stat> st(kinds.size());
  double total = 0;
  for( int round = 0; round < R; ++round ){
    for( std::size_t k = 0; k < kinds.size(); ++k ){
      if( only && (int)k + 1 != only ){ continue; }
      std::mt19937_64 g(seed * 1000003ull + round * 101 + k);           // the same queries in both modes
      expr e = kinds[k].make(g);
      traversal_stats::reset();
      const double a = now(); long long n = 0; unsigned long long sum = 0;
      for( auto r : s[e] ){ ++n; unsigned long long h = 1469598103934665603ull; for( auto const &c : r ){ for( unsigned char b : std::string_view(c._this._this) ){ h = (h ^ b) * 1099511628211ull; } } sum += h; }   // order-free: a sum of row hashes
      const double d = now() - a;
      t[k] += d; rows[k] += n; ++asked[k]; total += d;
      st[k].visited += traversal_stats::vertices_visited; st[k].pruned += traversal_stats::vertices_pruned; st[k].evaluated += traversal_stats::leaf_rows_evaluated;
      st[k].yielded += traversal_stats::rows_yielded; st[k].sum += sum;
    }
  }
  std::size_t leaves = 0, vertices = 0;
  for( auto &kv : *store::root.m ){ if( kv.second ){ ++vertices; if( kv.second->is_leaf() ){ ++leaves; } } }
  std::printf("rows %d, rounds %d, split_on_read %d, load %.3f s\n", N, R, (int)store::split_on_read, t_load);
  for( std::size_t k = 0; k < kinds.size(); ++k ){
    if( !asked[k] ){ continue; }
    std::printf("%2zu %-38s %9.3f ms/query  %10lld rows  visited %llu pruned %llu evaluated %llu yielded %llu  checksum %016llx\n", k + 1, kinds[k].name, t[k] / asked[k] * 1000, rows[k],
                st[k].visited, st[k].pruned, st[k].evaluated, st[k].yielded, st[k].sum);
  }
  std::printf("queries %.3f s in all; leaves %zu, vertices %zu\n", total, leaves, vertices);
#ifdef HAVE_SPLIT_COUNTERS
  std::printf("splitting: %lu split_leaf calls, %lu attempts, %lu splits made, %lu rows in the leaves split; time in split_at_path %.3f s, in the whole step (choosing included) %.3f s = %.1f%% of query time\n",
              store::split_leaf_calls, store::split_attempts, store::splits_made, store::split_rows, store::split_seconds, store::split_leaf_seconds, total > 0 ? 100.0 * store::split_leaf_seconds / total : 0.0);
#endif
  if( fit ){
    store::split_on_read = false;                                        // the lattice stays as the rounds left it
    for( int round = 0; round < 6; ++round ){
      for( std::size_t k = 0; k < kinds.size(); ++k ){
        std::mt19937_64 g(seed * 7777ull + round * 131 + k);
        expr e = kinds[k].make(g);
        traversal_stats::reset();
        const double a = now(); long long n = 0; for( auto r : s[e] ){ (void)r; ++n; } const double d = now() - a;
        std::printf("Q %zu %.9f %lu %lu %lu\n", k + 1, d, traversal_stats::vertices_visited, traversal_stats::leaf_rows_evaluated, traversal_stats::rows_yielded);
      }
    }
  }
}
