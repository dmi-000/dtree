#include "qtl/expr.h"
#include <iostream>
// raw lines; prints point HEX | pack HEX HEX ... (the components, hex) | range | unknown
static std::string hex(const std::string &s){ static const char *d="0123456789abcdef"; std::string o; for( unsigned char c : s ){ o+=d[c>>4]; o+=d[c&15]; } return o.empty() ? "." : o; }
int main(){
  std::string line;
  while( std::getline(std::cin,line) ){
    std::string s(line); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r;
    bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( ... ){}
    if( !ok ){ std::cout << "PARSE-ERROR\n"; continue; }
    qtl::interval v; try{ v=r.eval(); }catch( ... ){ std::cout << "EVAL-ERROR\n"; continue; }
    if( v.is_null() ){ std::cout << "unknown\n"; continue; }
    if( !v.is_point() ){ std::cout << "range\n"; continue; }
    std::vector<std::string> items;
    if( qtl::operation<>::pack_items(v, items) ){ std::cout << "pack"; for( auto &i : items ){ std::cout << " " << hex(i); } std::cout << "\n"; continue; }
    std::cout << "point " << hex((std::string)(lex::string)v.l().value()) << "\n";
  }
}
