// Queries that hint at SEVERAL columns at once, for the experiments on how a split is chosen (DESIGN_NOTES 73b): a table of 8 columns of different shapes and 14 kinds of query that bound two or three of
// them, ROUNDS times each with new constants, one lattice per process (split on read). Prints, per kind, the deterministic counters (vertices visited, rows evaluated, rows yielded, an order-free checksum of the
// rows returned) and for the whole run the leaves and vertices. Answers must be identical between settings; what changes is the counters.
//   build/multicol ROWS ROUNDS SEED          environment: RANKED=mode (use_ranked_hinted_splits), WASTE_FACTOR=f (store::split_waste_factor: split a leaf only once the rows read from it in vain reach f times the cost of the split),
//                                            REPEAT=k (the constants of a kind repeat every k rounds: k=1 asks the same query every round; default: new constants every round),
//                                            MIN_ROWS=n (store::split_min_rows), VERTEX_ROWS=r (store::split_vertex_rows); prints the query time too (single timings: advisory)
//   columns: c0 unique (in order), c1 permutation, c2 uniform 0..999, c3 skewed (squares: many small values), c4 = c2/10 + noise (correlated with c2), c5 ten values, c6 a string of 3 letters, c7 0..99 in runs (sorted blocks)
#include "qtl/store.h"
#include <chrono>
#include <cstdio>
#include <functional>
#include <iostream>
#include <random>
using namespace qtl;
static void shuffle_portable(std::vector<int> &v, std::mt19937_64 &g){ for( std::size_t i = v.size(); i > 1; --i ){ std::swap(v[i - 1], v[(std::size_t)(g() % i)]); } }
int main(int argc, char **argv){
  const int N = argc > 1 ? std::atoi(argv[1]) : 10000, R = argc > 2 ? std::atoi(argv[2]) : 20; const unsigned seed = argc > 3 ? std::atoi(argv[3]) : 1;
  if( auto e = std::getenv("MIN_ROWS") ){ store::split_min_rows = std::atoi(e); }
  if( auto e = std::getenv("WASTE_FACTOR") ){ store::split_waste_factor = std::atof(e); }
  if( auto e = std::getenv("VERTEX_ROWS") ){ store::split_vertex_rows = std::atof(e); }
  if( auto e = std::getenv("RANKED") ){ qtl::use_ranked_hinted_splits = std::atoi(e); }
  const int repeat = std::getenv("REPEAT") ? std::atoi(std::getenv("REPEAT")) : 0;
  std::mt19937_64 rng(seed);
  auto col = [](int i){ return expr(op::column, std::to_string(i)); };
  auto lit = [](long v){ return expr(op::lit, interval(lex::scalar((int)v))); };
  auto slit = [](const std::string &v){ return expr(op::lit, interval(lex::scalar(v))); };
  std::vector<int> perm(N); for( int i = 0; i < N; ++i ){ perm[i] = i; } shuffle_portable(perm, rng);
  store s; store::root.clear();
  for( int i = 0; i < N; ++i ){
    const int c2 = (int)(rng() % 1000), c3 = (int)((rng() % 100) * (rng() % 100) / 10), c4 = c2 / 10 + (int)(rng() % 5);
    std::string c6; for( int k = 0; k < 3; ++k ){ c6 += char('a' + rng() % 26); }
    s[std::vector<lex::scalar>{}] = row{lex::scalar(i), lex::scalar(perm[i]), lex::scalar(c2), lex::scalar(c3), lex::scalar(c4), lex::scalar((int)(rng() % 10)), lex::scalar(c6), lex::scalar((i / 100) % 100)};
  }
  struct Kind { const char *name; std::function<expr(std::mt19937_64 &)> make; };
  auto v = [&](std::mt19937_64 &g, long n){ return (long)(g() % n); };
  auto between = [&](int c, long a, long b){ return col(c) >= lit(a) && col(c) < lit(b); };
  std::vector<Kind> kinds{
    {"c2 in 5% && c1 in 10%",              [&](auto &g){ long a = v(g, 950), b = v(g, N - N / 10); return between(2, a, a + 50) && between(1, b, b + N / 10); }},
    {"c2 == v && c5 == w",                 [&](auto &g){ return col(2) == lit(v(g, 1000)) && col(5) == lit(v(g, 10)); }},
    {"c3 < v && c2 > w",                   [&](auto &g){ return col(3) < lit(v(g, 40)) && col(2) > lit(900 + v(g, 90)); }},
    {"c4 in 2% && c2 in 2% (correlated)",  [&](auto &g){ long a = v(g, 95); return between(4, a, a + 2) && between(2, a * 10, a * 10 + 20); }},
    {"c0 in 1% && c1 in 50%",              [&](auto &g){ long a = v(g, N - N / 100), b = v(g, N / 2); return between(0, a, a + N / 100) && between(1, b, b + N / 2); }},
    {"c6 prefix && c5 == v",               [&](auto &g){ std::string p(1, char('a' + g() % 26)), q = p; ++q.back(); return col(6) >= slit(p) && col(6) < slit(q) && col(5) == lit(v(g, 10)); }},
    {"c7 == v && c2 < w",                  [&](auto &g){ return col(7) == lit(v(g, 100)) && col(2) < lit(10 + v(g, 100)); }},
    {"c1 in 3% && c3 == v",                [&](auto &g){ long a = v(g, N - N / 30); return between(1, a, a + N / 30) && col(3) == lit(v(g, 40)); }},
    {"(c2 == v || c2 == w) && c5 == x",    [&](auto &g){ return (col(2) == lit(v(g, 1000)) || col(2) == lit(v(g, 1000))) && col(5) == lit(v(g, 10)); }},
    {"c0 in 2% || c1 in 2%",               [&](auto &g){ long a = v(g, N - N / 50), b = v(g, N - N / 50); return between(0, a, a + N / 50) || between(1, b, b + N / 50); }},
    {"c4 == v && c2 in 1% && c5 == w",     [&](auto &g){ long a = v(g, 990); return col(4) == lit(v(g, 100)) && between(2, a, a + 10) && col(5) == lit(v(g, 10)); }},
    {"c3 in 5% && c7 in 5% && c2 in 20%",  [&](auto &g){ long a = v(g, 35), b = v(g, 95), c = v(g, 800); return between(3, a, a + 5) && between(7, b, b + 5) && between(2, c, c + 200); }},
    {"c1 == v",                            [&](auto &g){ return col(1) == lit(v(g, N)); }},
    {"c2 in 10%",                          [&](auto &g){ long a = v(g, 900); return between(2, a, a + 100); }},
  };
  struct Stat { unsigned long long visited = 0, evaluated = 0, yielded = 0, sum = 0; };
  std::vector<Stat> st(kinds.size());
  double qtime = 0;
  for( int round = 0; round < R; ++round ){
    for( std::size_t k = 0; k < kinds.size(); ++k ){
      std::mt19937_64 g(seed * 1000003ull + (repeat ? round % repeat : round) * 101 + k);
      expr e = kinds[k].make(g);
      traversal_stats::reset(); unsigned long long sum = 0; const auto t0 = std::chrono::steady_clock::now();
      for( auto r : s[e] ){ unsigned long long h = 1469598103934665603ull; for( auto const &c : r ){ for( unsigned char b : std::string_view(c._this._this) ){ h = (h ^ b) * 1099511628211ull; } } sum += h; }
      qtime += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      st[k].visited += traversal_stats::vertices_visited; st[k].evaluated += traversal_stats::leaf_rows_evaluated; st[k].yielded += traversal_stats::rows_yielded; st[k].sum += sum;
    }
  }
  std::size_t leaves = 0, vertices = 0;
  for( auto &kv : *store::root.m ){ if( kv.second ){ ++vertices; if( kv.second->is_leaf() ){ ++leaves; } } }
  unsigned long long tv = 0, te = 0;
  for( std::size_t k = 0; k < kinds.size(); ++k ){ std::printf("K%02zu %-36s visited %10llu evaluated %10llu yielded %9llu checksum %016llx\n", k + 1, kinds[k].name, st[k].visited, st[k].evaluated, st[k].yielded, st[k].sum); tv += st[k].visited; te += st[k].evaluated; }
  std::printf("TOTAL visited %llu evaluated %llu leaves %zu vertices %zu time %.3f\n", tv, te, leaves, vertices, qtime);
}
