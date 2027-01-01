// Where to cut a big leaf: the boundary of each split chosen three ways, then prefix searches over the result (2027-01-01; owner: a split between "apples" and "banana" is more natural than one between "apple" and "apples").
// The sorted keys of a word list (FILE, or `random`) go into one leaf; it is split again and again at the MEDIAN until leaves hold about LEAF rows, with the boundary
//   raw      the median key itself (what a split at a sampled row value gives),
//   gap      the shortest value in the exact gap at the median, (lex::shortest_bytes_between(u+"\0", v)),
//   window   the shortest value within +-WINDOW (a fraction, default 0.1) of the median rows, nearest the median key (lex::nearest_shortest_bytes_between with the median key preferred).
// then, with no further splitting on read, K prefix searches `col0 >= p and col0 < p+1` for random prefixes p of 1, 2 and 3 letters that occur. Reported per prefix length: rows returned, rows evaluated
// (a leaf the range covers whole is accepted without evaluating its rows, so rows evaluated counts only the rows read in leaves the range cuts: the smaller the better), vertices visited, and the mean boundary length over the lattice.
//   build/split_natural FILE|random [LEAF=2000] [K=200] [WINDOW=0.1]
#include "qtl/store.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <numeric>
#include <random>
using namespace qtl;
using policy_t = std::function<std::string(const std::vector<std::string>&, std::size_t, std::size_t, std::size_t)>;     // keys, begin, end, median index -> boundary bytes
int main(int argc, char **argv){
  if( argc < 2 ){ std::cerr << "usage: split_natural FILE|random [LEAF] [K] [WINDOW]\n"; return 2; }
  const std::string src = argv[1]; const std::size_t LEAF = argc > 2 ? std::atol(argv[2]) : 2000; const long K = argc > 3 ? std::atol(argv[3]) : 200; const double WIN = argc > 4 ? std::atof(argv[4]) : 0.1;
  std::vector<std::string> keys; std::mt19937_64 g(5);
  if( src == "random" ){ for( int i = 0; i < 400000; ++i ){ std::string w; int len = 5 + g() % 6; for( int c = 0; c < len; ++c ){ w += char('a' + g() % 26); } keys.push_back(w); } }
  else{ std::ifstream f(src); if( !f ){ std::cerr << "cannot read " << src << "\n"; return 2; } std::string w; while( std::getline(f, w) ){ if( !w.empty() ){ keys.push_back(w); } } }
  std::sort(keys.begin(), keys.end()); keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
  std::cout << src << ": " << keys.size() << " keys, leaves of about " << LEAF << " rows, window +-" << WIN * 100 << "%, " << K << " prefix searches per length\n";
  struct pol{ const char *name; policy_t f; };
  const pol pols[] = {
    {"raw median key", [](const std::vector<std::string>&k, std::size_t, std::size_t, std::size_t m){ return k[m]; }},
    {"shortest in the exact gap", [](const std::vector<std::string>&k, std::size_t, std::size_t, std::size_t m){ std::string lo = k[m-1]; lo.push_back('\0'); return *lex::shortest_bytes_between(lo, k[m]); }},
    {"shortest in the window, nearest the median", [&](const std::vector<std::string>&k, std::size_t b, std::size_t e, std::size_t m){
        const std::size_t w = (std::size_t)(WIN * (e - b)); const std::size_t a = std::max(b + 1, m - w), z = std::min(e - 1, m + w);
        std::string lo = k[a-1]; lo.push_back('\0'); const std::string pv = k[m];
        return *lex::nearest_shortest_bytes_between(lo, k[z], &pv, 0); }},
  };
  for( auto const &P : pols ){
    store s; store::root.clear(); store::split_on_read = false;
    for( auto const &w : keys ){ s[row()] = row{lex::scalar(w), lex::scalar(1)}; }
    for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } }
    // split recursively: the leaf at path p holds keys[b..e)
    double blen = 0; long nb = 0;
    std::function<void(const path&, std::size_t, std::size_t)> cut = [&](const path &p, std::size_t b, std::size_t e){
      if( e - b <= LEAF ){ return; }
      const std::size_t m = b + (e - b) / 2;
      const std::string sep = P.f(keys, b, e, m);
      const boundary_t bnd(lex::scalar(sep), infi);
      if( !store::split_at_path(store::root, p, 0, bnd) ){ return; }
      blen += sep.size(); ++nb;
      // the row at index m-1 (largest below sep) and m: the split puts keys < sep low; find the cut index
      const std::size_t c = (std::size_t)(std::lower_bound(keys.begin() + b, keys.begin() + e, sep) - keys.begin());
      cut(p + segment(0, interval({}, bnd)), b, c); cut(p + segment(0, interval(bnd, {})), c, e);
    };
    cut(path(), 0, keys.size());
    long leaves = 0; for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ ++leaves; } }
    std::printf("\n%s: %ld leaves, mean boundary %.2f bytes\n", P.name, leaves, nb ? blen / nb : 0.0);
    std::printf("  prefix length | rows returned | rows evaluated | leaves accepted whole | vertices visited\n");
    for( int L = 1; L <= 3; ++L ){
      std::mt19937_64 q(100 + L); double ret = 0, ev = 0, vis = 0, acc = 0; long n = 0;
      for( long t = 0; t < K; ++t ){
        const std::string &w = keys[q() % keys.size()]; if( (int)w.size() < L ){ continue; }
        std::string lo = w.substr(0, L), hi = lo; ++hi.back();
        traversal_stats::reset(); long rows = 0;
        expr e = expr(op::logical_and, { expr(op::column, std::string("0")) >= expr(operation(op::lit, interval(lex::scalar(lo)))), expr(op::column, std::string("0")) < expr(operation(op::lit, interval(lex::scalar(hi)))) });
        for( auto r : s[e] ){ (void)r; ++rows; }
        ret += rows; ev += traversal_stats::leaf_rows_evaluated; vis += traversal_stats::vertices_visited; acc += traversal_stats::leaves_accepted; ++n;
      }
      std::printf("  %13d | %13.1f | %14.1f | %21.1f | %16.1f\n", L, ret / n, ev / n, acc / n, vis / n);
    }
  }
}
