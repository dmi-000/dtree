#include "qtl/expr.h"
#include <iostream>
int main(){
  std::string s="\xe2\x88\x9e"; auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r;
  bool ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r);
  std::cout << "ok=" << ok << " o=" << (int)r.o << " form=" << (int)r.written_form << " has_cache=" << (bool)r.cachevalue;
  if( r.cachevalue ){ std::cout << " is_point=" << r.cachevalue->is_point() << " l.is_inf=" << r.cachevalue->l().is_inf() << " u.is_inf=" << r.cachevalue->u().is_inf() << " empty=" << r.cachevalue->l().value().empty(); }
  std::cout << "\n";
}
