// Deleting many rows: store[row] = nullptr removes one row at a time, and a block rewrites its bytes for each.
// Times deleting k rows (chosen at random) from a table of n rows, in one leaf and after the index is refined.
#include "qtl/store.h"
#include <chrono>
#include <iostream>
#include <random>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  const int N = argc > 1 ? std::atoi(argv[1]) : 50000, K = argc > 2 ? std::atoi(argv[2]) : 2000;
  for( int refine=0; refine<2; ++refine ){
    store s; store::root.clear();
    for( int i=0;i<N;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(i), lex::scalar(i%100)}; }
    if( refine ){ auto col = [](int c){ return expr(op::column, std::to_string(c)); };
      for( int pass=0; pass<6; ++pass ) for( int v : {N/8, N/4, N/2, 3*N/4} ){ for( auto r : s[col(0) < expr(op::lit, interval(lex::scalar(v)))] ){ (void)r; } } }
    std::mt19937_64 g(3); std::vector<int> ids(N); for( int i=0;i<N;++i ){ ids[i]=i; }
    std::shuffle(ids.begin(), ids.end(), g); ids.resize(K);
    double t = now();
    for( int id : ids ){ s[row{lex::scalar(id), lex::scalar(id%100)}] = nullptr; }
    t = now() - t;
    long left = 0; for( auto r : s[std::vector<lex::scalar>{}] ){ (void)r; ++left; }
    std::cout << (refine ? "refined index" : "one big leaf ") << ": deleted " << K << " of " << N << " rows one at a time in " << t << " s (" << t/K*1e6 << " us each), " << left << " left\n";
    // the same rows in one call (a second table of the same shape)
    store b; store::root.clear();
    for( int i=0;i<N;++i ){ b[std::vector<lex::scalar>{}] = row{lex::scalar(i), lex::scalar(i%100)}; }
    if( refine ){ auto col = [](int c){ return expr(op::column, std::to_string(c)); };
      for( int pass=0; pass<6; ++pass ) for( int v : {N/8, N/4, N/2, 3*N/4} ){ for( auto r : b[col(0) < expr(op::lit, interval(lex::scalar(v)))] ){ (void)r; } } }
    std::vector<row> victims; for( int id : ids ){ victims.push_back(row{lex::scalar(id), lex::scalar(id%100)}); }
    t = now(); auto gone = store::erase_rows(victims); t = now() - t;
    long left2 = 0; for( auto r : b[std::vector<lex::scalar>{}] ){ (void)r; ++left2; }
    std::cout << "                : erase_rows removed " << gone << " in " << t << " s, " << left2 << " left" << (left2==left ? "" : "   MISMATCH") << "\n";
  }
}
