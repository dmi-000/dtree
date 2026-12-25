// JOIN ... ON a.k == b.k: the probe on b's column against the plain scan of b for every row of a.
// Prints the CPU time of each and a checksum (rows, bytes) so the two can be compared.
#include "qtl/store.h"
#include "qtl/sql.h"
#include <ctime>
#include <iostream>
#include <random>
#include <sstream>
static double cpu(){ return (double)std::clock()/CLOCKS_PER_SEC; }
int main(int argc, char **argv){
  const int N1 = argc > 1 ? std::atoi(argv[1]) : 200, N2 = argc > 2 ? std::atoi(argv[2]) : 5000, K = argc > 3 ? std::atoi(argv[3]) : 2000;
  const bool scan = argc > 4 ? std::atoi(argv[4]) != 0 : true;
  const int kind = argc > 5 ? std::atoi(argv[5]) : 0;   // 0: j1.k == j2.k   1: a band, j2.k >= j1.k && j2.k < j1.k + 2   2: FLOOR(j2.k) == j1.k
  auto quiet = [&](const std::string &s){ std::ostringstream o; auto *old=std::cout.rdbuf(o.rdbuf()); { std::string t=s; auto b=t.begin(); boost::spirit::x3::phrase_parse(b,t.end(),qtl::sql_rule,boost::spirit::x3::space); } std::cout.rdbuf(old); return o.str(); };
  quiet("CREATE TABLE j1 ( k varchare, a varchare );"); quiet("CREATE TABLE j2 ( k varchare, b varchare );");
  std::mt19937_64 rng(7);
  auto num=[](int d){ return lex::string(qtl::interval((double)d).l().value().raw()); };
  for( int i=0;i<N1;++i ){ qtl::file[std::string("j1")] = std::vector<lex::string>{ num((int)(rng()%K)), lex::string("a"+std::to_string(i)) }; }
  for( int i=0;i<N2;++i ){ qtl::file[std::string("j2")] = std::vector<lex::string>{ num((int)(rng()%K)), lex::string("b"+std::to_string(i)) }; }
  const char *on[] = {"j1.k == j2.k","j2.k >= j1.k && j2.k < j1.k + 2","FLOOR(j2.k) == j1.k"};
  for( int mode=0; mode<3; ++mode ){            // 0: hash (bare equality only)  1: a's row substituted into the query on b  2: scan b
    if( mode==2 && !scan ){ continue; }
    if( mode==0 && kind!=0 ){ continue; }
    qtl::join_probe = (mode==0); qtl::join_substitute = (mode<2);
    qtl::traversal_stats::reset();
    double t = cpu();
    std::string out = quiet(std::string("SELECT j1.a, j2.b FROM j1 JOIN j2 ON ")+on[kind]+";");
    std::size_t lines = 0, h = 0; for( char c : out ){ if( c=='\n' ){ ++lines; } h = h*131 + (unsigned char)c; }
    qtl::traversal_stats::print(std::cerr);
    std::cout << (mode==0 ? "hash  " : mode==1 ? "subst " : "scan  ") << "cpu " << cpu()-t << " s, output lines " << lines << ", bytes " << out.size() << ", hash " << h << "\n";
  }
}
