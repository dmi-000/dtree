// MEASUREMENT (2026-12-26): what does wrapping a pack as a string scalar cost in bytes, against the same components as separate columns
// and against the unwrapped vector framing?  separate = sum of each component's own column encoding; vector = lex::vector content
// (each component + its terminator; a separate column carries the same terminator, so vector framing = the columns' size); wrapped = the string scalar holding that content (escapes it a second time).
#include "qtl/store.h"
#include <iostream>
#include <random>
using namespace qtl;
static std::mt19937_64 rng(7);
static std::string enc(const lex::scalar &c){ return lex::string::_string(lex::string(c)); }
static std::string content_of(const std::vector<lex::scalar> &comps){ lex::vector<lex::scalar> v(comps); return std::string(v.view_()); }
struct kind { const char *name; std::vector<lex::scalar> (*make)(); };
static std::string word(int n){ std::string s; for( int i=0;i<n;++i ){ s+=(char)('a'+rng()%26); } return s; }
static std::string raw_bytes(int n){ std::string s; for( int i=0;i<n;++i ){ s+=(char)(rng()%256); } return s; }
int main(){
  const kind kinds[]={
    {"2 small ints",          []{ return std::vector<lex::scalar>{lex::scalar((int)(rng()%100)), lex::scalar((int)(rng()%100))}; }},
    {"3 numbers (eighths)",   []{ std::vector<lex::scalar> v; for( int i=0;i<3;++i ){ v.push_back(lex::scalar(lex::number((double)(int)(rng()%200000-100000)/8.0))); } return v; }},
    {"word, int",             []{ return std::vector<lex::scalar>{lex::scalar(word(3+rng()%8)), lex::scalar((int)(rng()%1000))}; }},
    {"2 words",               []{ return std::vector<lex::scalar>{lex::scalar(word(3+rng()%8)), lex::scalar(word(3+rng()%8))}; }},
    {"date, word, number",    []{ char d[16]; snprintf(d,sizeof d,"2026-%02d-%02d",(int)(1+rng()%12),(int)(1+rng()%28)); return std::vector<lex::scalar>{lex::scalar(std::string(d)), lex::scalar(word(5)), lex::scalar((int)(rng()%100000))}; }},
    {"2 random-byte strings", []{ return std::vector<lex::scalar>{lex::scalar(raw_bytes(8)), lex::scalar(raw_bytes(8))}; }},
  };
  for( auto &k : kinds ){
    double sep=0, vec=0, wr=0, nc=0, nuls=0, other=0; const int N=20000;
    for( int i=0;i<N;++i ){ auto c=k.make(); for( auto &x : c ){ sep+=enc(x).size(); ++nc; } { const std::string ct=content_of(c); vec+=ct.size(); for( char ch : ct ){ if( ch=='\0' ){ ++nuls; } else if( ch=='\x01' ){ ++other; } } } wr+=enc(lex::scalar(content_of(c))).size(); }
    printf("%-22s components %.0f   encodings alone %6.2f B   vector framing %6.2f B (= separate columns, each +%.2f B terminator)   wrapped scalar %6.2f B   wrapped - vector %+.2f B (%+.1f%%)   NUL bytes in vector framing %.2f, \\x01 bytes %.2f\n", k.name, nc/N, sep/N, vec/N, (vec-sep)/nc, wr/N, (wr-vec)/N, 100*(wr-vec)/vec, nuls/N, other/N);
  }
}
