// Does returning a leaf whole (when the predicate is T over its range) save time? One process loads
// rows through the store API, then runs queries that match a large share of the table, several passes
// each (every pass refines the index), once with the shortcut on and once with it off, on separate
// copies of the data. Prints time per pass and the traversal counters; answers must be identical.
#include "qtl/store.h"
#include <chrono>
#include <iostream>
#include <random>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  const int N = argc > 1 ? std::atoi(argv[1]) : 200000;
  auto col = [](int i){ return expr(op::column, std::to_string(i)); };
  auto lit = [](int v){ return expr(op::lit, interval(lex::scalar(v))); };
  struct Q { const char *name; expr e; };
  std::vector<Q> qs{
    {"x < 900000   (90% of rows)", col(1) < lit(900000)},
    {"x < 500000   (50%)",         col(1) < lit(500000)},
    {"x < 100000   (10%)",         col(1) < lit(100000)},
    {"x >= 0       (all rows)",    col(1) >= lit(0)},
    {"100000 <= x < 900000 AND z < 90 (72%)", col(1) >= lit(100000) && col(1) < lit(900000) && col(2) < lit(90)},
  };
  for( int mode=1; mode>=0; --mode ){
    store::whole_leaf_shortcut = mode;
    store s; store::root.clear();
    std::mt19937_64 rng(11);
    for( int i=0;i<N;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(i), lex::scalar((int)(rng()%1000000)), lex::scalar((int)(rng()%100))}; }
    std::cout << "\n== shortcut " << (mode ? "ON" : "OFF") << ", " << N << " rows\n";
    for( auto &q : qs ){
      std::cout << q.name << "\n";
      long long first_count = -1;
      for( int pass=0; pass<6; ++pass ){
        traversal_stats::reset();
        double t = now(); long long n = 0; for( auto r : s[q.e] ){ (void)r; ++n; } t = now() - t;
        if( first_count < 0 ){ first_count = n; }
        std::cout << "  pass " << pass << ": " << t << " s, " << n << " rows" << (n==first_count ? "" : "  ANSWER CHANGED")
                  << ", evaluated " << traversal_stats::leaf_rows_evaluated << ", accepted " << traversal_stats::leaves_accepted << " leaves / " << traversal_stats::rows_accepted << " rows\n";
      }
    }
  }
}
