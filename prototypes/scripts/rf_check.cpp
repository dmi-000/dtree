#include "qtl/store.h"
#include <random>
#include <iostream>
using namespace qtl;
int main(){
  auto col=[](int i){ return expr(op::column, std::to_string(i)); };
  auto lit=[](int v){ return expr(op::lit, interval(lex::scalar(v))); };
  std::vector<expr> qs{ col(0) < lit(20), col(0) == lit(500), col(0) >= lit(100) && col(0) < lit(130), col(1) == lit(7) && col(0) < lit(300), (col(0) < lit(5)) || (col(0) > lit(990)), col(1) == lit(7) };
  store::whole_leaf_shortcut = false; store::use_leaf_ranges = false;       // so that only the row filter can save work
  for(auto &q : qs){
    std::set<std::vector<std::string>> a, b; unsigned long ea=0, eb=0;
    for(int mode=0; mode<2; ++mode){
      store s; store::root.clear(); std::mt19937_64 rng(3);
      for(int i=0;i<30000;++i){ s[std::vector<lex::scalar>{}] = row{lex::scalar((int)(rng()%1000)), lex::scalar((int)(rng()%50)), lex::scalar(i)}; }
      store::merge_leaves();
      store::use_row_filter = mode; traversal_stats::reset();
      auto &out = mode ? a : b;
      for(auto r : s[q]){ std::vector<std::string> v; for(auto &c : r){ v.push_back(lex::string::_string(lex::string(c))); } out.insert(v); }
      (mode ? ea : eb) = traversal_stats::leaf_rows_evaluated;
    }
    std::cout << q.stringify() << ":  rows " << a.size() << (a==b ? " same answer" : "  ANSWERS DIFFER") << ";  rows evaluated with the filter " << ea << ", without " << eb << "\n";
  }
}
