// Load load.sql, run queries.sql, then measure what prefixes taken from the leaf ranges and from the
// rows themselves would save. Run through tools/bench/bench.py audit N (it prepares the two files).
#include "qtl/sql.h"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
static void run(const std::string &line){
  std::string s=line+"\n"; auto b=s.begin(); auto e=s.end(); boost::spirit::x3::ascii::space_type sp;
  try{ phrase_parse(b,e,qtl::sql_rule,sp); }catch(...){}
}
static size_t lcp(const std::string&a,const std::string&b){ size_t i=0; while(i<a.size()&&i<b.size()&&a[i]==b[i]) ++i; return i; }
static std::string enc(const lex::scalar &s){ return lex::string::_string(s._this); }
int main(int argc,char**argv){
  std::ostringstream sink; auto *old=std::cout.rdbuf(sink.rdbuf());
  { std::ifstream in("load.sql"); std::string l; while(std::getline(in,l)) run(l); }
  size_t rows=0; for(auto&x:*qtl::store::root.m) if(x.second&&x.second->is_leaf()) rows+=x.second->log().size();
  std::cerr<<"loaded rows in leaves: "<<rows<<"\n";
  for(int phase=0; phase<2; ++phase){
    if(phase==1){ std::ifstream in("queries.sql"); std::string l; while(std::getline(in,l)) run(l); }
    std::cout.rdbuf(old);
    struct Col{ size_t bytes=0, range_saved=0, data_saved=0, best_saved=0; };
    std::map<int,Col> col; size_t leaves=0, interior=0; std::vector<size_t> sizes;
    for(auto&x:*qtl::store::root.m){
      if(!x.second) continue; if(!x.second->is_leaf()){ ++interior; continue; }
      auto rs=x.second->log(); if(rs.empty()) continue; ++leaves; sizes.push_back(rs.size());
      const qtl::path &p=x.first;
      size_t maxc=0; for(auto&r:rs) maxc=std::max(maxc,r.size());
      for(size_t c=0;c<maxc;++c){
        std::vector<std::string> vals; for(auto&r:rs) if(c<r.size()) vals.push_back(enc(r[c]));
        if(vals.empty()) continue; auto mm=std::minmax_element(vals.begin(),vals.end());
        size_t range=0; if(c<p.size() && !p[c].l().is_pole() && !p[c].u().is_pole()) range=lcp(enc(p[c].l().value()),enc(p[c].u().value()));
        size_t data=lcp(*mm.first,*mm.second);
        size_t tot=0; for(auto&v:vals) tot+=v.size();
        auto&C=col[c]; C.bytes+=tot; 
        // a prefix cannot be longer than a value; the lemma guarantees it for the range-derived one
        size_t cut=0; for(auto&v:vals) cut+=std::min(range,v.size()); C.range_saved+=cut;
        cut=0; for(auto&v:vals) cut+=std::min(data,v.size()); C.data_saved+=cut;
        size_t b=std::max(range,data); cut=0; for(auto&v:vals) cut+=std::min(b,v.size()); C.best_saved+=cut;
      }
    }
    std::sort(sizes.rbegin(),sizes.rend()); size_t top=0,all=0; for(auto s:sizes) all+=s; for(size_t i=0;i<std::min<size_t>(sizes.size(),3);++i) top+=sizes[i];
    std::cout<<(phase?"\n== AFTER the 12 queries, run twice":"\n== AFTER LOADING (no queries yet)")<<": "<<leaves<<" leaves, "<<interior<<" interior vertices; largest leaves hold "<<(sizes.empty()?0:sizes[0])<<", "<<(sizes.size()>1?sizes[1]:0)<<", "<<(sizes.size()>2?sizes[2]:0)<<" rows ("<<100*top/std::max<size_t>(all,1)<<"% of rows in the 3 largest)\n";
    std::cout<<std::left<<std::setw(8)<<"column"<<std::setw(14)<<"value bytes"<<std::setw(26)<<"saved by path-derived"<<std::setw(26)<<"saved by data-derived"<<"saved by the larger of the two\n";
    size_t tb=0,tr=0,td=0,tx=0;
    for(auto&[c,C]:col){ auto pc=[&](size_t v){ std::ostringstream o; o<<v<<" ("<<std::fixed<<std::setprecision(1)<<100.0*v/std::max<size_t>(C.bytes,1)<<"%)"; return o.str(); };
      std::cout<<std::setw(8)<<("col"+std::to_string(c))<<std::setw(14)<<C.bytes<<std::setw(26)<<pc(C.range_saved)<<std::setw(26)<<pc(C.data_saved)<<pc(C.best_saved)<<"\n"; tb+=C.bytes;tr+=C.range_saved;td+=C.data_saved;tx+=C.best_saved; }
    std::cout<<std::setw(8)<<"all"<<std::setw(14)<<tb<<std::setw(26)<<(std::to_string(tr)+" ("+std::to_string(100*tr/std::max<size_t>(tb,1))+"%)")<<std::setw(26)<<(std::to_string(td)+" ("+std::to_string(100*td/std::max<size_t>(tb,1))+"%)")<<tx<<" ("<<100*tx/std::max<size_t>(tb,1)<<"%)\n";
    if(phase==0) std::cout.rdbuf(sink.rdbuf());
  }
}
