// Old-file compatibility check: `compat write FILE` builds a deterministic database,
// refines it with queries and saves it; `compat read FILE` loads FILE and prints every
// row plus the answers to a few filters. Build it against two commits and compare.
#include "qtl/store.h"
#include <cstdio>
#include <set>
#include <iostream>
int main(int argc, char **argv){
  if( argc < 3 ){ return 2; }
  using qtl::store; using std::string;
  store s; store::root.clear();
  const std::vector<lex::scalar> all;
  auto dump = [&](const char *tag, store::lval h){
    std::set<std::vector<string>> got;
    for( auto r : h ){ std::vector<string> v; for( auto const &c : r ){ v.push_back(lex::string::_string(lex::string(c))); } got.insert(v); }
    std::cout << tag << " " << got.size() << "\n";
    for( auto &v : got ){ for( auto &x : v ){ for( unsigned char ch : x ){ std::printf("%02x", ch); } std::printf("/"); } std::printf("\n"); }
  };
  auto q = [&](int k, const char *c){ return qtl::expr(qtl::op::less, {qtl::expr(qtl::op::column, string(std::to_string(k))), qtl::expr(qtl::op::lit, string(c))}); };
  if( string(argv[1]) == "write" ){
    unsigned x = 12345;
    auto nx = [&]{ x = x*1103515245u + 12345u; return (x>>8) & 0xffff; };
    for( int i=0; i<3000; ++i ){
      string a = "k" + std::to_string(nx()%97), b = std::to_string(nx()%1000), c = string(1, (char)(nx()%256)) + std::to_string(nx());
      s[all] = qtl::row{lex::scalar(a), lex::scalar(b), lex::scalar(c)};
    }
    for( auto c : {"k5","k50","k9"} ){ for( int rep=0; rep<3; ++rep ){ for( auto r : s[q(0,c)] ){ (void)r; } } }
    s.save(argv[2]);
  }else{
    s.get(argv[2]);
    dump("all", s[all]);
    dump("k5", s[q(0,"k5")]);
    dump("k50", s[q(0,"k50")]);
  }
}
