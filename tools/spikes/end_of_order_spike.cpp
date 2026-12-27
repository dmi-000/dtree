// SPIKE (2026-12-26): how can MIN of nothing, `(inf,-)`, the end of the order above every value, and MAX of nothing, `(inf,+)`, the end below
// every value, be carried as a value? Candidates, each asked: what does it print; is it null, a point, universal; how does it compare with a
// number, a string, the empty value and the other end (so that MIN(empty) > 5 is true, MIN(empty) < 5 false, MAX(empty) < 5 true).
#include "qtl/store.h"
#include <iostream>
using namespace qtl;
static std::string show(const interval &i){ std::ostringstream o; o << i; return o.str(); }
static char k(kleen x){ return x==kleen::T ? 'T' : x==kleen::F ? 'F' : 'U'; }
int main(){
  const lex::scalar none;                                   // the empty value, the pole
  struct cand { const char *name; interval v; };
  std::vector<cand> cs;
  cs.push_back({"both ends (inf,-)",           interval(boundary_t(none,infi),  boundary_t(none,infi))});
  cs.push_back({"both ends (inf,+)",           interval(boundary_t(none,supre), boundary_t(none,supre))});
  cs.push_back({"[(inf,-) , (inf,+)] a point", interval(boundary_t(none,infi),  boundary_t(none,supre))});
  cs.push_back({"interval::infinity()",        interval::infinity()});
  cs.push_back({"universal interval()",        interval()});
  cs.push_back({"number overflow +inf code",   interval(lex::scalar(lex::number("inf")))});
  cs.push_back({"number overflow -inf code",   interval(lex::scalar(lex::number("-inf")))});
  cs.push_back({"ray [5,(inf,-))",             interval(boundary_t(lex::scalar(5),infi), boundary_t(none,infi))});
  cs.push_back({"ray ((inf,+),5]",             interval(boundary_t(none,supre), boundary_t(lex::scalar(5),supre))});
  const interval five(5), word(lex::scalar(std::string("zzz"))), empty_value{lex::scalar(std::string(""))};
  std::printf("%-30s %-34s null pt univ  <5 >5 ==5  <'zzz' >'zzz'  <'' >''\n","candidate","prints");
  for( auto &c : cs ){
    std::printf("%-30s %-34s %d    %d  %d     %c  %c  %c    %c  %c      %c  %c\n", c.name, show(c.v).c_str(), (int)c.v.is_null(), (int)c.v.is_point(), (int)c.v.is_universal(),
      k((kleen)(c.v<five)), k((kleen)(c.v>five)), k((kleen)(c.v==five)), k((kleen)(c.v<word)), k((kleen)(c.v>word)), k((kleen)(c.v<empty_value)), k((kleen)(c.v>empty_value)));
  }
}
