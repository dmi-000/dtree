// Composite equality lookups (col0 = x AND col1 = y) on 100,000 rows, col0 with 100 values, col1 with 1,000 (DESIGN_NOTES 66d).
// Build: clang++ -std=c++20 -O2 -iquote . tools/bench/composite_lookup.cpp   Run: a.out rand|asc [LOOKUPS=600] [SEEK=1]; set MERGE=1 to merge the tail after the load.
#include "qtl/store.h"
#include <chrono>
#include <iostream>
#include <random>
#include <algorithm>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  const int N = 100000, A = 100, B = 1000, L = argc > 2 ? atoi(argv[2]) : 600; const std::string order = argv[1];   // order: rand | asc
  if( argc > 3 ){ qtl::use_leaf_seek = atoi(argv[3]) != 0; }
  auto col=[](int i){ return expr(op::column, std::to_string(i)); };
  auto lit=[](long v){ return expr(op::lit, interval(lex::scalar((int)v))); };
  store s; store::root.clear(); std::mt19937_64 g(3);
  std::vector<std::array<int,3>> rows;
  for( int i = 0; i < N; ++i ){ rows.push_back({(int)(g()%A), (int)(g()%B), i}); }
  for( auto &r : rows ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(r[0]), lex::scalar(r[1]), lex::scalar(r[2])}; }
  if( getenv("MERGE") ){ for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } } }
  { long sorted=0, tail=0; for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ sorted += kv.second->leaf().sorted_rows(); tail += kv.second->leaf().tail_rows(); } } std::printf("after load: sorted %ld tail %ld\n", sorted, tail); }
  std::vector<std::pair<int,int>> qs; for( int k = 0; k < L; ++k ){ auto &r = rows[g() % N]; qs.push_back({r[0], r[1]}); }
  if( order == "asc" ){ std::sort(qs.begin(), qs.end()); }
  unsigned long ev = 0, vis = 0; long found = 0; double t = 0, tfirst = 0, tlast = 0;
  for( int k = 0; k < L; ++k ){
    expr e = (col(0) == lit(qs[k].first)) && (col(1) == lit(qs[k].second));
    traversal_stats::reset(); const double a = now(); long n = 0; for( auto r : s[e] ){ (void)r; ++n; } const double d = now() - a;
    found += n; ev += traversal_stats::leaf_rows_evaluated; vis += traversal_stats::vertices_visited; t += d; if( k < L/10 ){ tfirst += d; } if( k >= L - L/10 ){ tlast += d; }
  }
  std::size_t leaves=0, verts=0; for( auto &kv : *store::root.m ){ if( kv.second ){ ++verts; if( kv.second->is_leaf() ){ ++leaves; } } }
  std::printf("%s seek=%d: %d lookups, found %ld rows; per lookup %.1f us (first tenth %.1f, last tenth %.1f); rows evaluated/lookup %.0f, vertices visited/lookup %.0f; lattice %zu leaves %zu vertices\n", order.c_str(), (int)qtl::use_leaf_seek, L, found, t/L*1e6, tfirst/(L/10)*1e6, tlast/(L/10)*1e6, (double)ev/L, (double)vis/L, leaves, verts);
}
