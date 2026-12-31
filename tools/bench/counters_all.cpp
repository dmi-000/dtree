// Every traversal counter, per query, on a small seeded table: the workload of the counter gate that mixed.cpp cannot be (tools/bench/counters.py).
// mixed.cpp prints four counters per query kind and has no COUNT and no nested arithmetic; a change in the leaf seek, the tail prefilter, the count
// shortcut or the arithmetic range rules that leaves answers and those four counters alone went unseen (random mutants rand8_1, rand8_8 and rand8_9 of
// tools/coverage/random_mutants.py survived every test for that reason). Here each query prints all thirteen counters, summed over a few rounds of seeded
// values, and a checksum of the answers. Nothing here is timed.
//   build/counters_all [ROWS] [ROUNDS] [SEED]            one line per query:  C <k> <name> <counter>=<value> ... checksum=<hex>
#include "qtl/store.h"
#include <cstdio>
#include <functional>
#include <iostream>
#include <random>
using namespace qtl;
static void shuffle_portable(std::vector<int> &v, std::mt19937_64 &g){      // std::shuffle gives a different order with libc++ and libstdc++: the counter gate's baseline must not depend on the standard library
  for( std::size_t i = v.size(); i > 1; --i ){ std::swap(v[i - 1], v[(std::size_t)(g() % i)]); }
}
int main(int argc, char **argv){
  const int N = argc > 1 ? std::atoi(argv[1]) : 6000, R = argc > 2 ? std::atoi(argv[2]) : 4;
  const unsigned seed = argc > 3 ? std::atoi(argv[3]) : 1;
  std::mt19937_64 rng(seed);
  store s; store::root.clear();
  // c0 unique id, c1 id % 50, c2 (id * 7) % 13, c3 a permutation of the ids; inserted in shuffled order, so leaves have an unsorted tail
  std::vector<int> order(N), perm(N); for( int i = 0; i < N; ++i ){ order[i] = i; perm[i] = i; }
  shuffle_portable(order, rng); shuffle_portable(perm, rng);
  for( int k = 0; k < N; ++k ){ const int i = order[k]; s[std::vector<lex::scalar>{}] = row{lex::scalar(i), lex::scalar(i % 50), lex::scalar((i * 7) % 13), lex::scalar(perm[i])}; }
  auto col = [](int i){ return expr(op::column, std::to_string(i)); };
  auto lit = [](long v){ return expr(op::lit, interval(lex::scalar((int)v))); };
  auto plus = [](const expr &a, const expr &b){ return expr(op::plus, {a, b}); };
  auto times = [](const expr &a, const expr &b){ return expr(op::multiplies, {a, b}); };
  struct Q { const char *name; bool count; std::optional<std::function<expr(std::mt19937_64 &)>> make; std::size_t need = 0; };   // need: COUNT(x) counts rows with at least `need` columns
  auto v = [&](std::mt19937_64 &g, long n){ return (long)(g() % n); };
  std::vector<Q> qs{
    {"c0 == v (seek, one row)",           false, [&](auto &g){ return col(0) == lit(v(g, N)); }},
    {"c0 == v && c1 == w (composite)",    false, [&](auto &g){ long id = v(g, N); return col(0) == lit(id) && col(1) == lit(id % 50); }},
    {"c0 in [a, a+60)",                   false, [&](auto &g){ long a = v(g, N - 60); return col(0) >= lit(a) && col(0) < lit(a + 60); }},
    {"c3 == v (not the sorted column)",   false, [&](auto &g){ return col(3) == lit(v(g, N)); }},
    {"c0*2+1 > v (affine)",               false, [&](auto &g){ return plus(times(col(0), lit(2)), lit(1)) > lit(2L * N - 1 - v(g, 60)); }},
    {"(c0 + c3) * c2 > v (nested)",       false, [&](auto &g){ return times(plus(col(0), col(3)), col(2)) > lit(24L * N - 1 - v(g, 3000)); }},
    {"COUNT, no predicate",               true,  std::nullopt},
    {"COUNT, c1 >= 25",                   true,  [&](auto &g){ (void)g; return col(1) >= lit(25); }},
    {"COUNT(c3), no predicate (need = 4 = the leaf's columns)", true, std::nullopt, 4},
    {"COUNT(c3), c1 >= 25 (need = 4)",    true,  [&](auto &g){ (void)g; return col(1) >= lit(25); }, 4},
  };
  for( std::size_t k = 0; k < qs.size(); ++k ){
    unsigned long long a[13] = {0}, sum = 0;
    for( int r = 0; r < R; ++r ){
      std::mt19937_64 g(seed * 1000003ull + r * 101 + k);
      auto h = [&]{ return qs[k].make ? s[(*qs[k].make)(g)] : s[std::vector<lex::scalar>{}]; };
      traversal_stats::reset();
      if( qs[k].count ){ sum += h().count_rows(qs[k].need); }
      else{ for( auto r : h() ){ unsigned long long hh = 1469598103934665603ull; for( auto const &c : r ){ for( unsigned char b : std::string_view(c._this._this) ){ hh = (hh ^ b) * 1099511628211ull; } } sum += hh; } }   // order-free
      using T = traversal_stats;
      const unsigned long cs[13] = {T::vertices_visited, T::vertices_pruned, T::leaf_rows_evaluated, T::rows_yielded, T::leaves_accepted, T::leaves_skipped, T::rows_accepted,
                                    T::leaves_sought, T::tail_prefiltered, T::leaf_rows_skipped, T::leaf_tail_rows_read, T::leaves_counted, T::rows_counted};
      for( int i = 0; i < 13; ++i ){ a[i] += cs[i]; }
    }
    static const char *names[13] = {"visited","pruned","evaluated","yielded","accepted","skipped","rows_accepted","sought","prefiltered","rows_skipped","tail_read","counted","rows_counted"};
    std::printf("C %zu %s |", k + 1, qs[k].name);
    for( int i = 0; i < 13; ++i ){ std::printf(" %s=%llu", names[i], a[i]); }
    std::printf(" checksum=%llx\n", sum);
  }
  std::size_t leaves = 0, vertices = 0;
  for( auto &kv : *store::root.m ){ if( kv.second ){ ++vertices; if( kv.second->is_leaf() ){ ++leaves; } } }
  std::printf("lattice: leaves %zu, vertices %zu\n", leaves, vertices);
}
