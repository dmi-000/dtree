#include "qtl/expr.h"
#include <iostream>
// reads raw lines (bytes allowed except newline); prints: hex of the point | range HEXLO HEXHI (hex of decoded ends; "-" for an unbounded end) | universal | unknown
static std::string hex(const std::string &s){ static const char *d="0123456789abcdef"; std::string o; for( unsigned char c : s ){ o+=d[c>>4]; o+=d[c&15]; } return o.empty() ? "." : o; }
int main(){
  std::string line;
  while( std::getline(std::cin,line) ){
    std::string s(line); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r;
    bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( ... ){}
    if( !ok ){ std::cout << "PARSE-ERROR\n"; continue; }
    qtl::interval v; try{ v=r.eval(); }catch( ... ){ std::cout << "EVAL-ERROR\n"; continue; }
    if( v.is_null() ){ std::cout << "unknown\n"; continue; }
    if( v.is_universal() ){ std::cout << "universal\n"; continue; }
    auto dec=[](const lex::scalar &x){ return (std::string)(lex::string)x; };
    if( v.is_point() ){ std::cout << "point " << hex(dec(v.l().value())) << "\n"; continue; }
    const bool lo_open = v.l().value().empty(), hi_open = v.u().value().empty();
    std::cout << "range " << (lo_open ? "-" : hex(dec(v.l().value()))) << " " << (hi_open ? "-" : hex(dec(v.u().value()))) << "\n";
  }
}
