// `col0 = x` lookups matching about N/V rows each (V distinct values), on a merged leaf: how the seek cutoff (leaf_seek_max_run) trades against learning (DESIGN_NOTES 66e).
// Build: clang++ -std=c++20 -O2 -iquote . tools/bench/seek_cutoff.cpp   Run: a.out V [LOOKUPS=1000] [rand|asc]; set the cutoff with qtl::leaf_seek_max_run (edit the source or tree.h).
#include "qtl/store.h"
#include <chrono>
#include <iostream>
#include <random>
#include <algorithm>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  const int N = 100000, V = atoi(argv[1]), L = argc > 2 ? atoi(argv[2]) : 1000; const std::string order = argc > 3 ? argv[3] : "rand";
  auto col=[](int i){ return expr(op::column, std::to_string(i)); };
  auto lit=[](long v){ return expr(op::lit, interval(lex::scalar((int)v))); };
  store s; store::root.clear(); std::mt19937_64 g(3);
  for( int i = 0; i < N; ++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar((int)(g()%V)), lex::scalar(i)}; }
  for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } }
  std::vector<int> xs; for( int k = 0; k < L; ++k ){ xs.push_back((int)(g()%V)); } if( order == "asc" ){ std::sort(xs.begin(), xs.end()); }
  unsigned long ev = 0, vis = 0; long found = 0; double t = 0, tf = 0, tl = 0;
  for( int k = 0; k < L; ++k ){
    expr e = col(0) == lit(xs[k]);
    traversal_stats::reset(); const double a = now(); long n = 0; for( auto r : s[e] ){ (void)r; ++n; } const double d = now() - a;
    found += n; ev += traversal_stats::leaf_rows_evaluated; vis += traversal_stats::vertices_visited; t += d; if( k < L/10 ){ tf += d; } if( k >= L - L/10 ){ tl += d; }
  }
  std::size_t leaves=0, verts=0; for( auto &kv : *store::root.m ){ if( kv.second ){ ++verts; if( kv.second->is_leaf() ){ ++leaves; } } }
  std::printf("V=%d (~%d rows/value) %s: %.1f us/lookup (first tenth %.1f, last %.1f); rows evaluated/lookup %.0f, vertices/lookup %.1f; lattice %zu leaves; found %ld\n", V, N/V, order.c_str(), t/L*1e6, tf/(L/10)*1e6, tl/(L/10)*1e6, (double)ev/L, (double)vis/L, leaves, found);
}
