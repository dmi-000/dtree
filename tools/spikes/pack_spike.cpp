// SPIKE (2026-12-26): can a pack of scalars be one scalar whose byte order is the lexicographic order of its components?
// Idea: the pack's content is lex::vector<lex::scalar>'s own framing (each component's encoding + its terminator); that content is
// stored as the CONTENT of a string scalar, so the library's string escaping makes it safe in a column. Questions:
//   A. does the wrapped value's byte order equal the lexicographic order of the components (prefixes, NULs, terminator bytes, mixed
//      numbers and strings)?   B. does the engine's own comparison of two such scalars agree?   C. does it unpack to the same components?
//   D. does the library's reader accept ANY bytes (totality)?   E. do packs sort correctly inside a leaf (block) as one column?
#include "qtl/store.h"
#include <iostream>
#include <random>
using namespace qtl;
static std::mt19937_64 rng(12345);
static std::string enc(const lex::scalar &c){ return lex::string::_string(lex::string(c)); }
static lex::scalar make_component(){
  switch( rng()%5 ){
  case 0: return lex::scalar((int)(rng()%7) - 3);
  case 1: return lex::scalar(lex::number((double)(int)(rng()%2000-1000)/8.0));
  case 2: { static const char *special[]={"","a","ab","abc","b","\x01","\x7e","\x7d","\xff"}; return lex::scalar(std::string(special[rng()%9])); }
  case 3: { std::string t(rng()%5,'\0'); for( char &c : t ){ const int m=rng()%6; c = m==0?'\0':m==1?'\x01':m==2?'\x7e':m==3?'\x7d':(char)(rng()%256); } return lex::scalar(t); }
  default:{ std::string t="\x00\x7e"; t.resize(2); return lex::scalar(t); }       // the column terminator itself, as content
  }
}
static std::string content_of(const std::vector<lex::scalar> &comps){ lex::vector<lex::scalar> v(comps); return std::string(v.view_()); }
static lex::scalar wrap(const std::vector<lex::scalar> &comps){ return lex::scalar(content_of(comps)); }
static int compare_components(const std::vector<lex::scalar> &a, const std::vector<lex::scalar> &b){   // lexicographic by encoded bytes, a prefix first
  for( std::size_t i=0; i<a.size() && i<b.size(); ++i ){ const int c=enc(a[i]).compare(enc(b[i])); if( c ){ return c<0?-1:1; } }
  return a.size()==b.size() ? 0 : a.size()<b.size() ? -1 : 1;
}
int main(){
  int bad=0; long pairs=0, equal_pairs=0, prefix_pairs=0;
  auto random_tuple=[&](){ std::vector<lex::scalar> v; const int n=rng()%4; for( int i=0;i<n;++i ){ v.push_back(make_component()); } return v; };
  // A + B: order
  for( int t=0; t<300000; ++t ){
    auto a=random_tuple(), b=a;
    switch( rng()%4 ){ case 0: b=random_tuple(); break; case 1: if( !b.empty() ){ b[rng()%b.size()]=make_component(); } break; case 2: b.push_back(make_component()); break; default: if( !b.empty() ){ b.pop_back(); } }
    const lex::scalar wa=wrap(a), wb=wrap(b);
    const int want=compare_components(a,b), got=[&]{ const int c=enc(wa).compare(enc(wb)); return c<0?-1:c>0?1:0; }();
    ++pairs; if( want==0 ){ ++equal_pairs; } else if( a.size()!=b.size() && compare_components(std::vector<lex::scalar>(a.begin(),a.begin()+std::min(a.size(),b.size())),std::vector<lex::scalar>(b.begin(),b.begin()+std::min(a.size(),b.size())))==0 ){ ++prefix_pairs; }
    if( want!=got ){ if( ++bad<6 ){ std::cerr << "A FAIL order: want " << want << " got " << got << "\n"; } }
    // B: the engine's comparison of the two scalars (as an expression would make it)
    const kleen lt=(kleen)(interval(wa)<interval(wb)), gt=(kleen)(interval(wa)>interval(wb)), eq=(kleen)(interval(wa)==interval(wb));
    const bool ok = (want<0 ? lt==kleen::T && gt==kleen::F && eq==kleen::F : want>0 ? gt==kleen::T && lt==kleen::F && eq==kleen::F : eq==kleen::T && lt==kleen::F && gt==kleen::F);
    if( !ok ){ if( ++bad<6 ){ std::cerr << "B FAIL engine comparison, want " << want << "\n"; } }
  }
  std::cout << "A,B order: " << pairs << " pairs (" << equal_pairs << " equal, " << prefix_pairs << " where one is a prefix of the other), failures so far " << bad << "\n";
  // C: round trip
  long rt=0;
  for( int t=0; t<100000; ++t ){
    auto a=random_tuple(); const lex::scalar w=wrap(a);
    const std::string content=(std::string)(lex::string)w;              // the string's content, decoded
    if( content!=content_of(a) ){ if( ++bad<6 ){ std::cerr << "C FAIL: content differs\n"; } continue; }
    auto v = lex::vector<lex::scalar>(lex::raw(content));   // not braces (initializer_list: one element) and not T v(U(x)) (most vexing parse)
    std::vector<std::string> got; for( auto it=v.begin(); it!=v.end(); ++it ){ got.push_back(enc(*it)); }
    std::vector<std::string> want; for( auto &c : a ){ want.push_back(enc(c)); }
    if( got!=want ){ if( ++bad<6 ){ std::cerr << "C FAIL: components differ, " << want.size() << " vs " << got.size() << "\n"; } } else { ++rt; }
  }
  std::cout << "C round trip: " << rt << " of 100000 unpacked to the same components\n";
  // E: packs as one column of rows in a leaf: sorted by the lexicographic order of the components
  { block b; block::auto_merge=false; std::vector<std::vector<lex::scalar>> tuples; std::vector<std::string> wrapped_enc;
    for( int i=0;i<3000;++i ){ auto a=random_tuple(); tuples.push_back(a); row r; r.push_back(wrap(a)); b.insert(r); }
    b.merge();
    std::vector<std::vector<lex::scalar>> order=tuples; std::stable_sort(order.begin(),order.end(),[](const std::vector<lex::scalar>&x,const std::vector<lex::scalar>&y){ return compare_components(x,y)<0; });
    bool ok=true; for( std::size_t i=0;i<b.size() && ok;++i ){ auto c=b.row_at(i).column_view(0); if( !c || std::string(*c)!=enc(wrap(order[i])) ){ ok=false; } }
    if( !ok ){ ++bad; std::cerr << "E FAIL: leaf order differs\n"; }
    std::cout << "E leaf: " << b.size() << " packed rows sorted in a block: " << (ok?"in component order":"WRONG") << "\n"; }
  std::cout << (bad ? "SPIKE: FAILURES\n" : "SPIKE: A, B, C, E hold\n");
  // D: the library's reader on arbitrary bytes (run last: it may abort)
  { long n=0; std::mt19937_64 g(99);
    for( int t=0; t<300000; ++t ){
      std::string bytes(g()%13,'\0'); for( char &c : bytes ){ const int m=g()%6; c = m==0?'\0':m==1?'\x01':m==2?'\x7e':m==3?'\x7d':(char)(g()%256); }
      try{ auto v = lex::vector<lex::scalar>(lex::raw(bytes)); for( auto it=v.begin(); it!=v.end(); ++it ){ (void)enc(*it); ++n; if( n>100000000 ){ break; } } }catch( ... ){ std::cout << "D: an exception on " << t << "\n"; return 2; }
    }
    std::cout << "D totality: 300000 arbitrary byte strings read without a throw or abort (" << n << " components)\n"; }
  return bad?1:0;
}
