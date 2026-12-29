// scratch: a skipper that skips whitespace, /* ... */ comments, and captures /*+ ... */ hints with their offsets
#include "qtl/expr.h"
#include <iostream>
namespace x3=boost::spirit::x3;
static std::vector<std::pair<std::size_t,std::string>> hints_seen;       // (offset in the text, hint text)
static std::string::const_iterator text_begin;
int main(){
  using x3::lit; using x3::char_;
  auto note=[](auto &ctx){ hints_seen.emplace_back(std::size_t(_where(ctx).begin()-text_begin), std::string(_attr(ctx).begin(),_attr(ctx).end())); };
  auto hint = (lit("/*+") >> x3::raw[*(char_ - "*/")][note] >> lit("*/"));
  auto plain= (lit("/*") >> *(char_ - "*/") >> lit("*/"));
  auto skipper = x3::ascii::space | hint | plain;
  std::string line;
  while( std::getline(std::cin,line) ){
    std::string s(line); hints_seen.clear(); text_begin=s.begin();
    auto b=s.cbegin(); qtl::expr r;
    bool ok=false; try{ ok=phrase_parse(b,s.cend(),qtl::start_rule,skipper,r) && b==s.cend(); }catch( std::exception &e ){ std::cout << line << "  =>  PARSE ERROR (expectation failure)\n"; continue; }
    if( !ok ){ std::cout << line << "  =>  DOES NOT PARSE\n"; continue; }
    std::cout << line << "  =>  " << r.stringify_natural();
    for( auto &h : hints_seen ){ std::cout << "   hint@" << h.first << "[" << h.second << "]"; }
    std::cout << "\n";
  }
}
