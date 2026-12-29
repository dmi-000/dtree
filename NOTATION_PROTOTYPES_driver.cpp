#include "qtl/expr.h"
#include <iostream>
int main(){
  std::string line;
  while( std::getline(std::cin,line) ){
    std::string s(line); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r;
    bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( std::exception &e ){ std::cout << line << "  =>  PARSE ERROR\n"; continue; }
    if( !ok ){ std::cout << line << "  =>  DOES NOT PARSE\n"; continue; }
    const std::string p=r.stringify(), n=r.stringify_natural();
    std::string t(n); auto b2=t.begin(); qtl::expr r2; bool ok2=false; try{ ok2=phrase_parse(b2,t.end(),qtl::start_rule,sp,r2) && b2==t.end(); }catch( std::exception & ){}
    std::cout << line << "  =>  " << n << "   [" << (ok2 && r2.stringify()==p ? "round trip ok" : "ROUND TRIP FAILS") << "]";
    try{ auto v=r.eval(); std::cout << "   = " << v; }catch( ... ){}
    std::cout << "\n";
  }
}
