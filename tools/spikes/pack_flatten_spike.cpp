// SPIKE (2026-12-26): flattening and non-flattening packs. Questions:
//   F. Stored as adjacent columns (flat) versus as one wrapped scalar, do rows sort the same when a column follows the pack?
//      Expected: yes when every pack has the same number of components, no when the number varies.  (Both stored in real blocks.)
//   H. The range enclosure [pack(lows), pack(highs)] over wrapped scalars: sound (every pack of values inside the component ranges
//      lies inside it)?  Exact only when all components but the last are points: count the packs inside the hull but outside the box.
//   S. Where does the evaluator's value type stop a row-valued pack?  (not run here: read from the sources, see DESIGN_NOTES §51.)
#include "qtl/store.h"
#include <iostream>
#include <random>
using namespace qtl;
static std::mt19937_64 rng(2468);
static std::string enc(const lex::scalar &c){ return lex::string::_string(lex::string(c)); }
static lex::scalar make_component(){
  switch( rng()%5 ){
  case 0: return lex::scalar((int)(rng()%7) - 3);
  case 1: return lex::scalar(lex::number((double)(int)(rng()%2000-1000)/8.0));
  case 2: { static const char *special[]={"","a","ab","abc","b","\x01","\x7e","\x7d","\xff"}; return lex::scalar(std::string(special[rng()%9])); }
  case 3: { std::string t(rng()%5,'\0'); for( char &c : t ){ const int m=rng()%6; c = m==0?'\0':m==1?'\x01':m==2?'\x7e':m==3?'\x7d':(char)(rng()%256); } return lex::scalar(t); }
  default:{ std::string t="\x00\x7e"; t.resize(2); return lex::scalar(t); }
  }
}
using comps_t=std::vector<lex::scalar>;
static std::string content_of(const comps_t &comps){ lex::vector<lex::scalar> v(comps); return std::string(v.view_()); }
static lex::scalar wrap(const comps_t &comps){ return lex::scalar(content_of(comps)); }
static int compare_columns(const comps_t &a, const comps_t &b){
  for( std::size_t i=0; i<a.size() && i<b.size(); ++i ){ const int c=enc(a[i]).compare(enc(b[i])); if( c ){ return c<0?-1:1; } }
  return a.size()==b.size() ? 0 : a.size()<b.size() ? -1 : 1;
}
// store each tuple as a row (flat: components then the id; wrapped: one scalar then the id), return the ids in the block's order
static std::vector<int> stored_order(const std::vector<comps_t> &tuples, bool flat){
  block b; block::auto_merge=false;
  for( std::size_t i=0;i<tuples.size();++i ){ row r; if( flat ){ for( auto &c : tuples[i] ){ r.push_back(c); } }else{ r.push_back(wrap(tuples[i])); } r.push_back(lex::scalar((int)i)); b.insert(r); }
  b.merge();
  std::vector<int> ids;
  for( std::size_t i=0;i<b.size();++i ){
    const std::size_t last = flat ? tuples[0].size() : 1;   // only used when arity is fixed; variable arity looks the id up below
    (void)last;
    auto rw=b.row_at(i); std::size_t n=0; while( rw.column_view(n) ){ ++n; }
    auto c=rw.column_view(n-1); const std::string e(*c);
    for( std::size_t k=0;k<tuples.size();++k ){ if( enc(lex::scalar((int)k))==e ){ ids.push_back((int)k); break; } }
  }
  return ids;
}
int main(){
  int bad=0;
  // F: fixed arity 1,2,3 and variable arity 0..3
  for( int mode=0; mode<4; ++mode ){
    long disagree_runs=0, runs=20;
    for( int run=0; run<runs; ++run ){
      std::vector<comps_t> tuples;
      for( int i=0;i<600;++i ){ const int n = mode<3 ? mode+1 : (int)(rng()%4); comps_t a; for( int j=0;j<n;++j ){ a.push_back(make_component()); } if( rng()%4==0 && !tuples.empty() ){ a=tuples[rng()%tuples.size()]; } tuples.push_back(a); }
      const auto flat=stored_order(tuples,true), wrapped=stored_order(tuples,false);
      // each form must sort by its own columns: check against a model
      for( int form=0; form<2; ++form ){
        std::vector<int> model(tuples.size()); for( std::size_t i=0;i<model.size();++i ){ model[i]=(int)i; }
        std::stable_sort(model.begin(),model.end(),[&](int x,int y){ comps_t a= form==0 ? tuples[x] : comps_t{wrap(tuples[x])}, b= form==0 ? tuples[y] : comps_t{wrap(tuples[y])};
                                                                      a.push_back(lex::scalar(x)); b.push_back(lex::scalar(y)); return compare_columns(a,b)<0; });
        if( model != (form==0?flat:wrapped) ){ ++bad; std::cerr << "F FAIL: " << (form==0?"flat":"wrapped") << " block order differs from its model\n"; }
      }
      if( flat!=wrapped ){ ++disagree_runs; }
    }
    const bool fixed = mode<3;
    std::cout << "F " << (fixed ? "fixed arity " + std::to_string(mode+1) : std::string("variable arity 0..3")) << ": flat and wrapped rows sort alike in " << runs-disagree_runs << " of " << runs << " runs of 600 rows\n";
    if( fixed && disagree_runs ){ ++bad; }
  }
  // H: hull
  { long boxes=0, outside=0, exact_boxes=0, exact_bad=0, inhull_notbox=0, inhull_notbox_when_prefix_points=0;
    for( int t=0; t<2000; ++t ){
      std::vector<lex::scalar> pool; for( int i=0;i<30;++i ){ pool.push_back(make_component()); }
      std::sort(pool.begin(),pool.end(),[](const lex::scalar&a,const lex::scalar&b){ return enc(a)<enc(b); });
      const int k=1+rng()%3; std::vector<std::pair<int,int>> r(k);   // component ranges as index pairs into the sorted pool
      for( auto &x : r ){ int a=rng()%30, b=rng()%30; if( rng()%3==0 ){ b=a; } x={std::min(a,b),std::max(a,b)}; }
      comps_t lows, highs; for( auto &x : r ){ lows.push_back(pool[x.first]); highs.push_back(pool[x.second]); }
      const std::string lo=enc(wrap(lows)), hi=enc(wrap(highs));
      bool prefix_points=true; for( int i=0;i+1<k;++i ){ if( enc(lows[i])!=enc(highs[i]) ){ prefix_points=false; } }
      ++boxes; if( prefix_points ){ ++exact_boxes; }
      for( int s=0; s<60; ++s ){
        comps_t p; bool in_box=true;
        for( int i=0;i<k;++i ){ const bool inside=rng()%4; int idx; if( inside ){ idx=r[i].first+rng()%(r[i].second-r[i].first+1); }else{ idx=rng()%30; } p.push_back(pool[idx]); const std::string pe=enc(pool[idx]); if( pe<enc(lows[i]) || pe>enc(highs[i]) ){ in_box=false; } }   // by value: the pool has duplicates
        const std::string e=enc(wrap(p)); const bool in_hull = lo<=e && e<=hi;
        if( in_box && !in_hull ){ ++outside; }                      // unsound: a pack inside the box but outside the hull
        if( in_hull && !in_box ){ ++inhull_notbox; if( prefix_points ){ ++inhull_notbox_when_prefix_points; } }
      }
    }
    std::cout << "H hull: " << boxes << " boxes (" << exact_boxes << " with all but the last component a point), 120000 packs tried\n"
              << "  packs inside the box but outside the hull (unsound if > 0): " << outside << "\n"
              << "  packs inside the hull but outside the box (the hull is wider): " << inhull_notbox << ", of which in boxes whose prefix components are points: " << inhull_notbox_when_prefix_points << "\n";
    if( outside || inhull_notbox_when_prefix_points ){ ++bad; } }
  std::cout << (bad ? "SPIKE: FAILURES\n" : "SPIKE: F fixed-arity equal, H sound; exact when prefix components are points\n");
  return bad?1:0;
}
