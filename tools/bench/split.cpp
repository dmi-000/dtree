// What does splitting one big merged (sorted) leaf cost? Builds a leaf of n rows, merges it, then splits it on column 0
// at the median through the store's split_at() and times it; repeats on a few boundaries.
#include "qtl/store.h"
#include <chrono>
#include <iostream>
#include <random>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  const int N = argc > 1 ? std::atoi(argv[1]) : 200000;
  for( int trial=0; trial<3; ++trial ){
    store s; store::root.clear();
    std::mt19937_64 rng(4);
    for( int i=0;i<N;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar((int)(rng()%1000000)), lex::scalar((int)(rng()%100)), lex::scalar(i), lex::scalar(std::string("w") + std::to_string(rng()%5000))}; }
    for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } }   // as merge_leaves() does
    const row any = row{lex::scalar(5), lex::scalar(5), lex::scalar(5), lex::scalar(std::string("w"))};
    const boundary_t b(lex::scalar(500000), infi);
    const double t = now();
    const bool did = store::split_at(store::root, any, 0, b);
    const double dt = now() - t;
    std::size_t lo = 0, hi = 0;
    for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ (lo ? hi : lo) = kv.second->leaf().size(); } }
    std::cout << "split " << N << " rows at the median: " << (did ? "done" : "no-op") << " in " << dt*1000 << " ms (" << dt/N*1e9 << " ns a row), halves " << lo << " and " << hi << "\n";
  }
}
