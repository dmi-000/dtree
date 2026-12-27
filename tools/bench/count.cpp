// COUNT(*) over a big table: counting a leaf without reading its rows (lval::count_rows, block::distinct_rows) against
// counting the rows a loop visits, for no predicate and three predicates. Each query runs a few times first, so the store has split on it.
// Prints CPU time per count, how many leaves were counted whole and how many rows were read one by one, and checks the two counts are equal.
#include "qtl/store.h"
#include <ctime>
#include <iostream>
#include <random>
using namespace qtl;
static double cpu(){ return (double)std::clock()/CLOCKS_PER_SEC; }
int main(int argc, char **argv){
  const int N = argc > 1 ? std::atoi(argv[1]) : 200000, R = argc > 2 ? std::atoi(argv[2]) : 5;
  store s; store::root.clear();
  std::mt19937_64 rng(5);
  for( int i=0;i<N;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar((int)(rng()%1000)), lex::scalar(i)}; }
  auto col = [](const char *i){ return expr(op::column, std::string(i)); };
  auto lit = [](int v){ return expr(operation(op::lit, interval(v))); };
  struct q { const char *name; std::optional<expr> e; };
  std::vector<q> qs;
  qs.push_back({"no predicate", std::nullopt});
  qs.push_back({"col0 >= 500", expr(op::greater_equal, {col("0"), lit(500)})});
  qs.push_back({"col0 >= 500 && col1 < N/2", expr(op::logical_and, {expr(op::greater_equal, {col("0"), lit(500)}), expr(op::less, {col("1"), lit(N/2)})})});
  qs.push_back({"col0 == 7", expr(op::equal_to, {col("0"), lit(7)})});
  int bad = 0;
  for( auto &x : qs ){
    auto h = [&]{ return x.e ? s[*x.e] : s[std::vector<lex::scalar>{}]; };
    for( int w=0; w<3; ++w ){ std::size_t n=0; for( auto r : h() ){ (void)r; ++n; } }   // warm: the store splits on the query
    double t_rows=0, t_cnt=0; std::size_t a=0, b=0;
    unsigned long leaves=0, counted=0, read=0;
    for( int k=0;k<R;++k ){
      store::count_shortcut = false; double t=cpu(); a=0; for( auto r : h() ){ (void)r; ++a; } t_rows += cpu()-t;
      store::count_shortcut = true; traversal_stats::reset(); t=cpu(); b = h().count_rows(); t_cnt += cpu()-t;
      leaves = traversal_stats::leaves_counted; counted = traversal_stats::rows_counted; read = traversal_stats::rows_yielded;
    }
    if( a != b ){ ++bad; std::cerr << "MISMATCH " << x.name << ": rows " << a << ", count_rows " << b << "\n"; }
    std::printf("%-28s count %7zu   loop %8.4f s   count_rows %8.4f s   (%5.1fx)   %lu leaves counted whole (%lu rows), %lu rows read\n",
                x.name, b, t_rows/R, t_cnt/R, t_cnt>0 ? t_rows/t_cnt : 0.0, leaves, counted, read);
  }
  return bad;
}
