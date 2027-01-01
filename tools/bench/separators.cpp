// Separator length at the exact median of a leaf against the best within a window, by leaf size (DESIGN_NOTES 73b; the question: could a split take the shortest value in a window around the median?).
// Values are the sorted distinct keys of a table; a leaf is a contiguous chunk of n of them; 300 random leaves per size; a separator is the shortest byte string above the low key and not above the high key
// (lex::shortest_bytes_between), so the numbers are BYTES of the boundary, at the exact median and at the best within +-1%, 5%, 10%, 25% of the leaf's rows (mean / max).
//   build: clang++ -std=c++20 -O2 -w -isystem /opt/homebrew/include -iquote . tools/bench/separators.cpp -o build/separators
//   run:   build/separators FILE      one key per line (a word list), or   build/separators random | ids | prices   (synthetic)
//   build/separators FILE point        instead: the boundary of a POINT predicate col0 = key (the boundary must put the key on the high side): the shortest separator above the key before it and not above the
//                                      key, at the exact gap and within +-w keys (w = 0,1,2,4,8,16,64,256), which is also how many keys beyond the predicate's constant may share a leaf with it
#include "qtl/number.h"
#include "qtl/string.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <random>
#include <numeric>
#include <cstdio>
static double mean(const std::vector<size_t>&v){ return v.empty()?0:std::accumulate(v.begin(),v.end(),0.0)/v.size(); }
int main(int argc,char**argv){
  if( argc<2 ){ std::cerr << "usage: separators FILE | random | ids | prices\n"; return 2; }
  std::string kind=argv[1];
  std::vector<std::string> keys;
  std::mt19937_64 g(3);
  if(kind!="random" && kind!="ids" && kind!="prices"){ std::ifstream f(kind); if(!f){ std::cerr << "cannot read " << kind << "\n"; return 2; } std::string w; while(std::getline(f,w)) if(!w.empty()) keys.push_back(w); }
  else if(kind=="random"){ for(int i=0;i<400000;++i){ std::string w; int len=5+g()%6; for(int c=0;c<len;++c) w+=char('a'+g()%26); keys.push_back(w+std::to_string(i)); } }
  else if(kind=="ids"){ for(int i=0;i<400000;++i) keys.push_back(std::string(std::string_view(lex::number(lex::number::sem(1,(int)std::to_string(i+1).size()-1,std::to_string(i+1))).raw()._this))); }
  else if(kind=="prices"){ for(int i=0;i<400000;++i){ int c=100+g()%2000000; std::string m=std::to_string(c); keys.push_back(std::string(std::string_view(lex::number(lex::number::sem(1,(int)m.size()-1-2,m)).raw()._this))); } }
  std::sort(keys.begin(),keys.end()); keys.erase(std::unique(keys.begin(),keys.end()),keys.end());
  double avglen=0; for(auto&k:keys) avglen+=k.size(); avglen/=keys.size();
  if( argc>2 && std::string(argv[2])=="point" ){
    std::cout<<kind<<": "<<keys.size()<<" distinct keys; boundary bytes for a point predicate at a stored key, by window of +-w keys (mean / max over 2000 keys)\n";
    for( size_t w : {0,1,2,4,8,16,64,256} ){
      std::vector<size_t> v;
      for( int t=0;t<2000;++t ){ size_t r=256+g()%(keys.size()-512); std::string lo=keys[r-w-1]; lo.push_back('\x00'); auto x=lex::shortest_bytes_between(lo,keys[r+w<keys.size()?r+w:r]); v.push_back(x?x->size():0); }
      std::printf("  w = %3zu: %.2f / %zu\n",w,mean(v),*std::max_element(v.begin(),v.end()));
    }
    return 0;
  }
  std::cout<<kind<<": "<<keys.size()<<" distinct keys, mean encoded length "<<avglen<<" bytes\n";
  std::cout<<"leaf rows | exact median: mean / max | window 1%: mean / max | 5% | 10% | 25%\n";
  for(size_t n : {200,1000,10000,100000}){
    if(n*2>keys.size()) continue;
    std::vector<std::vector<size_t>> res(5);
    const double wins[5]={0,0.01,0.05,0.10,0.25};
    for(int t=0;t<300;++t){
      size_t s=g()%(keys.size()-n); size_t m=s+n/2;
      for(int wi=0;wi<5;++wi){
        size_t w=(size_t)(wins[wi]*n); size_t a=(m-w>s+0?m-w:s), b=std::min(m+w,s+n-1);
        std::string lo=keys[a-(a>s&&wi==0?1:0)]; std::string hi=keys[b];
        if(wi==0) lo=keys[m-1];
        lo.push_back('\x00');                      // the smallest string above the low key
        auto r=lex::shortest_bytes_between(lo,hi);
        res[wi].push_back(r?r->size():0);
      }
    }
    std::cout<<n<<"     ";
    for(int wi=0;wi<5;++wi){ size_t mx=*std::max_element(res[wi].begin(),res[wi].end()); std::printf(" | %.2f / %zu",mean(res[wi]),mx); }
    std::cout<<"\n";
  }
}
