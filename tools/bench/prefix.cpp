// Prefix handles: store[prefix] restricts to rows that begin with it. Times many prefix queries over a
// large table (one and two column prefixes) and prints a checksum of the answers, so two builds can be compared.
#include "qtl/store.h"
#include <chrono>
#include <iostream>
#include <random>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  const int N = argc > 1 ? std::atoi(argv[1]) : 200000, Q = argc > 2 ? std::atoi(argv[2]) : 500;
  std::mt19937_64 rng(5);
  std::vector<std::string> words; for( int i=0;i<1000;++i ){ words.push_back("w" + std::to_string(rng()%100000)); }
  store s; store::root.clear();
  double t = now();
  for( int i=0;i<N;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(words[rng()%words.size()]), lex::scalar((int)(rng()%50)), lex::scalar(i)}; }
  std::cout << "load " << now()-t << " s\n";
  for( int cols=1; cols<=2; ++cols ){
    t = now(); long long total = 0, sum = 0; unsigned long evaluated = 0;
    std::mt19937_64 q(9);
    for( int k=0;k<Q;++k ){
      std::vector<lex::scalar> prefix{ lex::scalar(words[q()%words.size()]) };
      if( cols==2 ){ prefix.push_back(lex::scalar((int)(q()%50))); }
      traversal_stats::reset();
      for( auto r : s[prefix] ){ ++total; sum += (long long)(double)r[2]; }
      evaluated += traversal_stats::leaf_rows_evaluated;
    }
    std::cout << cols << "-column prefix: " << Q << " queries " << now()-t << " s, " << total << " rows, checksum " << sum << ", rows evaluated " << evaluated << "\n";
  }
}
