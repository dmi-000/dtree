// One big leaf and many exact lookups (Chris's word-list workload, 2026-12-31): does a lookup get faster with use, and what does the leaf's unsorted tail cost?
// A table of N rows (a unique word, an id), inserted in random order into the root leaf, then K lookups `col0 == word` of words that exist. Reports the leaf after the load
// (rows, sorted, tail, vertices), then per window of lookups: time per lookup, rows evaluated and tail rows prefiltered per lookup, leaves sought, vertices at the end.
//   build/big_leaf [N] [K] [WINDOW]        environment: MERGE=1 merge every leaf after the load; NOSEEK=1 leaf seek off; MERGE_FRACTION is fixed at 16 (block.h)
//   PREFIX=L  instead of exact lookups, K searches `col0 >= p and col0 < p+1` for a random prefix p of L letters (Chris's prefix searches, 2027-01-01: 100 of them returned 2.4M rows and took 78 s, tail merged or not);
//             prints per window the time, rows returned, microseconds per returned row, rows evaluated, and the vertices at the end. SPLIT=0 switches splitting on read off (store::split_on_read).
#include "qtl/store.h"
#include <chrono>
#include <cstdio>
#include <iostream>
#include <random>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char **argv){
  const long N = argc > 1 ? std::atol(argv[1]) : 1000000, K = argc > 2 ? std::atol(argv[2]) : 2000, W = argc > 3 ? std::atol(argv[3]) : 250;
  if( std::getenv("NOSEEK") ){ qtl::use_leaf_seek = false; }
  if( const char *rf = std::getenv("RANGE_FRACTION") ){ qtl::leaf_seek_range_fraction = std::atol(rf); }    // 0: a range on column 0 is read whole (the behaviour before 2027-01-01)
  if( const char *mr = std::getenv("MAXRUN") ){ qtl::leaf_seek_max_run = std::atol(mr); }
  std::mt19937_64 rng(1);
  std::vector<std::string> words; words.reserve(N);
  for( long i = 0; i < N; ++i ){ std::string w; int len = 5 + rng() % 6; for( int c = 0; c < len; ++c ){ w += char('a' + rng() % 26); } words.push_back(w + std::to_string(i)); }    // unique by construction
  store s; store::root.clear();
  double t0 = now();
  for( long i = 0; i < N; ++i ){ s[row()] = row{lex::scalar(words[i]), lex::scalar((int)i)}; }
  const double tload = now() - t0;
  if( std::getenv("MERGE") ){ const double m0 = now(); for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } } std::printf("merge of the tail: %.1f ms\n", (now() - m0) * 1e3); }
  auto describe = [&](const char *when){
    long leaves = 0, vertices = 0, sorted = 0, tail = 0, rows = 0;
    for( auto &kv : *store::root.m ){ if( kv.second ){ ++vertices; if( kv.second->is_leaf() ){ ++leaves; rows += kv.second->leaf().size(); sorted += kv.second->leaf().sorted_rows(); tail += kv.second->leaf().tail_rows(); } } }
    std::printf("%-22s vertices %ld, leaves %ld, rows %ld (sorted %ld, tail %ld)\n", when, vertices, leaves, rows, sorted, tail);
  };
  std::printf("rows %ld, load %.2f s, leaf seek %s%s\n", N, tload, std::getenv("NOSEEK") ? "OFF" : "on", std::getenv("MERGE") ? ", merged after the load" : "");
  describe("after the load:");
  std::mt19937_64 g(7);
  if( std::getenv("SPLIT") && std::string(std::getenv("SPLIT")) == "0" ){ store::split_on_read = false; }
  if( const char *pl = std::getenv("PREFIX") ){
    const int L = std::atoi(pl);
    for( long done = 0; done < K; done += W ){
      traversal_stats::reset(); const double a = now(); long rows = 0;
      for( long i = 0; i < W; ++i ){
        std::string lo, hi; for( int c = 0; c < L; ++c ){ lo += char('a' + g() % 26); } hi = lo; ++hi.back();
        expr e = expr(op::logical_and, { expr(op::column, std::string("0")) >= expr(operation(op::lit, interval(lex::scalar(lo)))), expr(op::column, std::string("0")) < expr(operation(op::lit, interval(lex::scalar(hi)))) });
        for( auto r : s[e] ){ (void)r; ++rows; }
      }
      const double d = now() - a;
      std::printf("prefix searches %4ld..%4ld: %9.1f ms each, %10.1f rows each, %7.2f us per row, rows evaluated %10.1f each, vertices %zu\n", done + 1, done + W, d / W * 1e3, (double)rows / W, rows ? d / rows * 1e6 : 0.0,
                  (double)traversal_stats::leaf_rows_evaluated / W, store::root.m->size());
    }
    describe("after the prefix searches:"); return 0;
  }
  for( long done = 0; done < K; done += W ){
    traversal_stats::reset(); const double a = now(); long found = 0;
    for( long i = 0; i < W; ++i ){
      const std::string &w = words[g() % N];
      expr e = expr(op::column, std::string("0")) == expr(operation(op::lit, interval(lex::scalar(w))));
      for( auto r : s[e] ){ (void)r; ++found; }
    }
    const double d = now() - a;
    std::printf("lookups %5ld..%5ld: %9.1f us each, rows evaluated %8.1f, tail prefiltered %8.1f, sought %ld, found %ld of %ld\n", done + 1, done + W, d / W * 1e6,
                (double)traversal_stats::leaf_rows_evaluated / W, (double)traversal_stats::tail_prefiltered / W, (long)traversal_stats::leaves_sought, found, W);
  }
  describe("after the lookups:");
}
