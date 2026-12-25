// FLOOR(col0) == k over a big table: with function ranges off (every call opaque, no split hints) and on.
// Prints CPU time, rows evaluated and a checksum of the answers so the two can be compared.
#include "qtl/store.h"
#include <ctime>
#include <iostream>
#include <random>
using namespace qtl;
static double cpu(){ return (double)std::clock()/CLOCKS_PER_SEC; }
int main(int argc, char **argv){
  const int N = argc > 1 ? std::atoi(argv[1]) : 200000, Q = argc > 2 ? std::atoi(argv[2]) : 300, K = argc > 3 ? std::atoi(argv[3]) : 1000;
  for( bool on : {false,true} ){
    qtl::use_function_ranges = on;
    store s; store::root.clear();
    std::mt19937_64 rng(5);
    for( int i=0;i<N;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(lex::number((double)(rng()%(K*1000))/1000.0)), lex::scalar(i)}; }
    auto c0 = expr(op::column, std::string("0"));
    std::mt19937_64 q(9);
    unsigned long evaluated=0, pruned=0, total=0, sum=0; double t=cpu();
    for( int k=0;k<Q;++k ){
      auto e = expr(op::equal_to, {expr(operation(op::function, std::string("FLOOR")), {c0}), expr(operation(op::lit, interval((double)(q()%K))))});
      traversal_stats::reset();
      for( auto r : s[e] ){ ++total; sum += (unsigned long)(double)r[1]; }
      evaluated += traversal_stats::leaf_rows_evaluated; pruned += traversal_stats::vertices_pruned;
    }
    std::cout << (on ? "function ranges ON : " : "function ranges OFF: ") << "cpu " << cpu()-t << " s, rows evaluated " << evaluated << ", vertices pruned " << pruned << ", answers " << total << ", checksum " << sum << "\n";
  }
}
