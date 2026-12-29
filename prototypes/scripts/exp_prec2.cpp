#include "qtl/expr.h"
#include <iostream>
int main(){
  std::string line;
  while( std::getline(std::cin,line) ){
    std::string s(line); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r;
    bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( ... ){}
    if( !ok ){ std::cout << line << "  =>  PARSE-ERROR\n"; continue; }
    std::ostringstream o; try{ o << r.eval(); }catch( ... ){ o << "EVAL-ERROR"; }
    std::cout << line << "  =>  " << o.str() << "\n";
  }
}
