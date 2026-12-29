#include "qtl/expr.h"
#include <iostream>
// reads lines "EXPR"; prints "lo hi" (decimal text of the ends) or "point v" or "unknown" or "inf"
int main(){
  std::string line;
  while( std::getline(std::cin,line) ){
    std::string s(line); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r;
    bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( ... ){}
    if( !ok ){ std::cout << "PARSE-ERROR\n"; continue; }
    qtl::interval v; try{ v=r.eval(); }catch( ... ){ std::cout << "EVAL-ERROR\n"; continue; }
    if( v.is_null() ){ std::cout << "unknown\n"; continue; }
    if( v.is_point() ){
      auto n=(lex::number)v.l().value();
      std::cout << (n.is_inf() ? "inf" : "point ") << (n.is_inf() ? "" : qtl::operation<>::decimal_text(n)) << "\n";
    }else if( v.is_universal() ){ std::cout << "universal\n";
    }else{
      const bool lo_open = v.l().value().empty(), hi_open = v.u().value().empty();
      std::cout << "range " << (lo_open ? std::string("-inf") : qtl::operation<>::decimal_text((lex::number)v.l().value())) << " "
                << (hi_open ? std::string("inf") : qtl::operation<>::decimal_text((lex::number)v.u().value())) << "\n";
    }
  }
}
