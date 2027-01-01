// Randomized soak: a store against a plain model. Each round inserts, deletes, saves and reloads, and
// answers random range queries (AND/OR of comparisons of a column with a constant); every answer is
// compared with a direct evaluation over the model's rows, in Kleene logic (a row without the column
// is unknown). The whole-leaf shortcut is switched on and off at random, so both paths are checked.
//   soak [first_seed] [seeds] [rounds]          default 1 20 200
//   soak --mixed ...                            columns hold both numbers and strings
//   soak --no-arith ...                         only `column <op> constant` atoms (the original query mix)
//   SOAK_NO_GUARD=1 soak --mixed ...            a control: switches the guard of range arithmetic off, which must make the mixed soak fail
// About a quarter of the atoms are ARITHMETIC (DESIGN_NOTES section 65): col*a + b <op> k, or col1*col2, col1+col2, col1-col2 <op> k. The model computes them itself, in doubles, from the
// numbers the generator drew (not through the engine's number code). Arithmetic is defined on plain numbers only, so a query with an arithmetic atom is compared on the rows whose operand
// columns all hold numbers of the pool (a string or junk operand is unspecified: such a row may or may not match); queries without one are compared on every row, as before.
// A round that makes no progress for 30 s reports SOAK HANG and exits 2.
// A failure prints the seed and the last operations; the same seed replays it.
#include "qtl/store.h"
#include <cstdio>
#include <csignal>
#include <unistd.h>
#include <sys/time.h>
#include <iostream>
#include <random>
#include <map>
#include <set>
#include <unordered_map>
#include <sstream>
using namespace qtl;
using Bytes = std::string;
using Row = std::vector<Bytes>;                       // the encoded bytes of each column
static volatile long g_seed = 0, g_round = 0;
static void on_alarm(int){ char b[96]; int n = snprintf(b, sizeof b, "SOAK HANG seed %ld round %ld (no progress for 30 s of CPU time)\n", g_seed, g_round); (void)!write(2, b, n); _exit(2); }
static void on_stall(int){ char b[96]; int n = snprintf(b, sizeof b, "SOAK STALL seed %ld round %ld (no progress for 10 min of wall time)\n", g_seed, g_round); (void)!write(2, b, n); _exit(2); }
// Two detectors: CPU time (30 s) catches a loop; wall time (10 min) catches blocking, which uses no CPU.
static void arm(int seconds){ itimerval t{}; t.it_value.tv_sec = seconds; setitimer(ITIMER_PROF, &t, nullptr); alarm(seconds ? 600 : 0); }
static Bytes enc(const lex::scalar &s){ return lex::string::_string(lex::string(s)); }

struct Atom { int c; int op; Bytes k; lex::scalar kv; int type = 0; int c2 = -1; double a = 1, b = 0, kd = 0; int form = 0; };   // type 0: column c <op> constant; 1: c*a + b <op> kd; 2: (c form c2) <op> kd, form 0 *, 1 +, 2 -
static std::map<Bytes,double> POOL;                  // the encodings of the numbers the generator draws, and their values
struct Node { int kind; Atom a; std::vector<Node> kids; };   // kind 0 atom, 1 AND, 2 OR
static const char *OPS[] = {"<","<=",">",">=","==","!="};

static bool pool_value(const Row &r, int c, double &x){ if( (int)r.size() <= c ){ return false; } auto it = POOL.find(r[c]); if( it == POOL.end() ){ return false; } x = it->second; return true; }
static bool numeric_atom(const Atom &a){ return a.type != 0; }
static int tri(const Atom &a, const Row &r){            // 0 F, 1 U, 2 T
  if( a.type != 0 ){                                     // arithmetic, in doubles; a row without the column, or with a non-number in it, is unknown here
    double x = 0, y = 0;
    if( !pool_value(r, a.c, x) || (a.type==2 && !pool_value(r, a.c2, y)) ){ return 1; }
    const double v = a.type==1 ? x*a.a + a.b : a.form==0 ? x*y : a.form==1 ? x+y : x-y;
    const bool t = a.op==0 ? v<a.kd : a.op==1 ? v<=a.kd : a.op==2 ? v>a.kd : a.op==3 ? v>=a.kd : a.op==4 ? v==a.kd : v!=a.kd;
    return t ? 2 : 0;
  }
  if( (int)r.size() <= a.c ){ return 1; }
  int cmp = r[a.c].compare(a.k);                      // byte order of the encodings
  bool v = a.op==0 ? cmp<0 : a.op==1 ? cmp<=0 : a.op==2 ? cmp>0 : a.op==3 ? cmp>=0 : a.op==4 ? cmp==0 : cmp!=0;
  return v ? 2 : 0;
}
static int eval(const Node &n, const Row &r){
  if( n.kind==0 ){ return tri(n.a,r); }
  int v = n.kind==1 ? 2 : 0;
  for( auto &k : n.kids ){ int x = eval(k,r); v = n.kind==1 ? std::min(v,x) : std::max(v,x); }
  return v;
}
// whether every arithmetic atom of the query has plain-number operands in this row (a row that lacks a column is plain: unknown in the model and in the engine)
static bool plain_for(const Node &n, const Row &r){
  if( n.kind==0 ){
    if( !numeric_atom(n.a) ){ return true; }
    auto ok = [&](int c){ return (int)r.size() <= c || POOL.count(r[c]); };
    return ok(n.a.c) && (n.a.type!=2 || ok(n.a.c2));
  }
  for( auto &k : n.kids ){ if( !plain_for(k, r) ){ return false; } }
  return true;
}
static bool has_arith(const Node &n){ if( n.kind==0 ){ return numeric_atom(n.a); } for( auto &k : n.kids ){ if( has_arith(k) ){ return true; } } return false; }
static expr build(const Node &n){
  auto col = [](int i){ return expr(op::column, std::to_string(i)); };
  if( n.kind==0 ){
    auto lit = [](double d){ return expr(op::lit, interval(lex::scalar(d))); };
    if( n.a.type != 0 ){
      expr lhs = n.a.type==1 ? expr(op::plus, {expr(op::multiplies, {col(n.a.c), lit(n.a.a)}), lit(n.a.b)})
               : expr(n.a.form==0 ? op::multiplies : n.a.form==1 ? op::plus : op::minus, {col(n.a.c), col(n.a.c2)});
      auto k = lit(n.a.kd);
      switch( n.a.op ){ case 0: return lhs<k; case 1: return lhs<=k; case 2: return lhs>k; case 3: return lhs>=k; case 4: return lhs==k; default: return lhs!=k; }
    }
    auto k = expr(op::lit, interval(n.a.kv));
    auto c = col(n.a.c);
    switch( n.a.op ){ case 0: return c<k; case 1: return c<=k; case 2: return c>k; case 3: return c>=k; case 4: return c==k; default: return c!=k; }
  }
  expr e = build(n.kids[0]);
  for( size_t i=1;i<n.kids.size();++i ){ e = n.kind==1 ? (e && build(n.kids[i])) : (e || build(n.kids[i])); }
  return e;
}
static std::string show(const Node &n){
  if( n.kind==0 && n.a.type==1 ){ std::ostringstream o; o << "(col" << n.a.c << "*" << n.a.a << "+" << n.a.b << ")" << OPS[n.a.op] << n.a.kd; return o.str(); }
  if( n.kind==0 && n.a.type==2 ){ std::ostringstream o; o << "(col" << n.a.c << (n.a.form==0 ? "*" : n.a.form==1 ? "+" : "-") << "col" << n.a.c2 << ")" << OPS[n.a.op] << n.a.kd; return o.str(); }
  if( n.kind==0 ){ std::ostringstream o; o << "col" << n.a.c << OPS[n.a.op] << qtl::visible(n.a.k); return o.str(); }
  std::string s = "("; for( size_t i=0;i<n.kids.size();++i ){ if( i ){ s += n.kind==1 ? " AND " : " OR "; } s += show(n.kids[i]); } return s+")";
}

int main(int argc, char **argv){
  bool mixed=false, arith=true, explore=false; std::vector<long> nums;
  for( int i=1;i<argc;++i ){ if( std::string(argv[i])=="--mixed" ){ mixed=true; } else if( std::string(argv[i])=="--no-arith" ){ arith=false; } else if( std::string(argv[i])=="--explore" ){ explore=true; } else { nums.push_back(std::atol(argv[i])); } }
  long first = nums.size()>0 ? nums[0] : 1, seeds = nums.size()>1 ? nums[1] : 20, rounds = nums.size()>2 ? nums[2] : 200;
  const double numv[] = {-5,-1,0,0.5,1,2,3,10,100,1e6};
  const char *strv[] = {"","a","ab","b","c","zz"};
  // The number pool. The pinned profile draws from the first ten values only (its inputs, and so its digest, must not change). The explore profile also draws
  // values at the exponents where the number encoder was wrong until 2026-12-30 (DESIGN_NOTES 71: -6176 -2501 -1925 -937 -827 -62 -9 10 27 43 134 777 1333,
  // every digit string but "1") and at their neighbours, so that a fault in the encoder's choice of exponent group, or in order across groups, fails here.
  std::vector<double> pool(numv, numv+10);
  if( explore ){
    // Values the MODEL can judge: it does arithmetic in doubles, the engine exactly, so a value that `+ 1` absorbs (|x| < 1.1e-16: 1 - 2e-62 is 1.0 in a double,
    // not below 1) would make the model, not the engine, wrong (seed 10 of --explore --mixed did exactly that with 2e-62). Exponents beyond a double (777, 1333,
    // -937, -1925, -2501) cannot be drawn; the encoder's own test (number.h exponent_group_tests) covers every exponent.
    for( double d : {2e10, 4294967296e1, 6.5e-9, 85321966571.0, 8.8e11, 5e9, 1e10, 9.9e9, 3e27, 1e27, 2.9e27, 5e43, 7e134, 9e-9, 2e-9} ){ pool.push_back(d); }
  }
  for( double d : pool ){ POOL[enc(lex::scalar(d))] = d; }
  const double AA[] = {-2,-1,0.5,1,2,3}, BB[] = {-5,0,1,10}, KK[] = {-100,-6,-1,0,0.5,1,5,10,30,100,1000,1e6,1e7,1e12,-1e6};
  long arith_queries = 0;
  if( std::getenv("SOAK_NO_GUARD") ){ qtl::use_canonical_range_guard = false; std::cerr << "soak: CONTROL: the non-plain-end guard of range arithmetic is OFF (interval.h); --mixed is expected to fail\n"; }
  auto value = [&](std::mt19937_64 &g, int c)->lex::scalar{
    bool number = mixed ? (g()%2==0) : (c!=1);        // column 1 holds text unless mixed
    if( number ){ return lex::scalar(pool[g()%pool.size()]); }          // pinned: pool.size()==10, the same draw as before
    if( g()%9==0 ){ return lex::scalar(std::string("a\0b",3)); }
    return lex::scalar(std::string(strv[g()%6]));
  };
  long failures=0, queries=0, shortcut_leaves=0, inv_checks=0;
  unsigned long lookup_queries=0, seeks=0, prefiltered=0;
  unsigned long long digest = 1469598103934665603ull;      // of the inputs of every seed (the log lines): equal digests mean the same inputs were generated (tools/soak/digests.txt)
  std::set<unsigned> combos;                      // which of the 64 combinations of the switches in draw_switches the queries ran with
  std::signal(SIGALRM, on_stall);
  std::signal(SIGPROF, on_alarm);   // CPU time, not wall clock: a paused or starved process is not a hang
  for( long seed=first; seed<first+seeds; ++seed ){
    std::mt19937_64 g(seed);
    std::mt19937_64 gl(seed * 104729 + 7);              // merges of the leaves and point/range lookups (DESIGN_NOTES 66d) come from their own stream too
    // The optimization switches, drawn per query from the second stream (DESIGN_NOTES 70, stream B4): the answers must equal the model's whatever combination is on, so every combination the soak visits is a
    // differential test of the engine against its own slower paths. Each switch is on three times in four; a third of the queries run with all of them on (the default). `use_canonical_range_guard` is NOT here:
    // switched off it is a deliberately unsound control (SOAK_NO_GUARD).
    auto draw_switches = [&](){
      const bool dflt = gl()%3==0; auto on = [&](){ return dflt || gl()%4!=0; };
      qtl::use_leaf_seek = on(); qtl::use_tail_prefilter = on(); qtl::use_sampled_split_candidates = on(); qtl::use_arithmetic_ranges = on(); store::use_leaf_ranges = on(); store::split_on_read = dflt || gl()%8!=0;
      const unsigned mask = (qtl::use_leaf_seek?1u:0) | (qtl::use_tail_prefilter?2u:0) | (qtl::use_sampled_split_candidates?4u:0) | (qtl::use_arithmetic_ranges?8u:0) | (store::use_leaf_ranges?16u:0) | (store::split_on_read?32u:0);
      combos.insert(mask);
    };
    qtl::leaf_seek_range_fraction = (seed % 2) ? 1 : 16;    // odd seeds: a range on column 0 is sought whenever it narrows the run at all (the soak's leaves are small, so at 16 it is rarely sought); no draw, so nothing else moves (DESIGN_NOTES 74)
    std::mt19937_64 ga(seed * 7919 + 13);              // arithmetic choices come from their own stream, so the original query mix is unchanged for a given seed
    store s; store::root.clear();
    std::set<Row> model; std::vector<std::string> log;
    auto fail = [&](const std::string &why){
      ++failures; std::cerr << "SOAK FAIL seed " << seed << ": " << why << "\n";
      if( why.rfind("INVARIANT", 0) != 0 ){                              // a wrong answer: is the lattice itself broken? (the whole check is too dear to run every operation, free now)
        const std::string c = store::check();
        std::cerr << "    the lattice at the failure: " << (c.empty() ? "every invariant holds (block and routing)" : "INVARIANT BROKEN: " + c) << "\n";
      }
      for( size_t i = log.size()>12 ? log.size()-12 : 0; i<log.size(); ++i ){ std::cerr << "    " << log[i] << "\n"; }
    };
    // The invariants of the block and of the lattice (block::check, store::check), after every operation: a break names the invariant (and the operation that broke it) and not a wrong
    // answer some steps later. Reads only and draws no random number, so the inputs of a seed, and the digest of them, are what they were.
    // Two checks. inv_fast, after EVERY operation: block::check of the leaves that changed since the last look (a leaf's generation() changes with every modification), which names the operation
    // that broke a block. inv, the whole lattice with the routing of every row (it expands and routes every row: after every operation it made the explore profile 8 times slower, 120 s
    // against 15 s), every fifth round after the reads have split the lattice (and after the last round), and after the bulk load and the merges.
    std::unordered_map<const void*, std::uint64_t> looked;
    auto inv_fast = [&](const std::string &after){
      ++inv_checks;
      for( auto &kv : *store::root.m ){
        if( !kv.second ){ fail("INVARIANT after " + after + ": store 1: a null vertex"); return false; }
        if( !kv.second->is_leaf() ){ continue; }
        const block &b = kv.second->leaf(); auto &seen = looked[&b];
        if( seen == b.generation() + 1 ){ continue; }
        seen = b.generation() + 1;
        if( const std::string c = b.check(); !c.empty() ){ fail("INVARIANT after " + after + ": a leaf: " + c); return false; }
      }
      return true;
    };
    auto inv = [&](const std::string &after){ ++inv_checks; const std::string c = store::check(); if( c.empty() ){ return true; } fail("INVARIANT after " + after + ": " + c); return false; };
    const std::string file = "build/soak_" + std::to_string(seed) + ".tmp";
    if( explore && gl()%3==0 ){       // (--explore only) a bulk load with few distinct leading values (from the second stream): leaves with runs of tens to hundreds of rows beside a sorted part, and later a tail (DESIGN_NOTES 66g)
      const int nb = 300 + (int)(gl()%1200), lead = 2 + (int)(gl()%30);
      std::vector<lex::scalar> heads; for( int h=0; h<lead; ++h ){ heads.push_back(value(gl, 0)); }
      for( int i=0;i<nb;++i ){
        std::vector<lex::scalar> v; v.push_back(heads[gl()%heads.size()]); const int w = 1 + (int)(gl()%3); for( int c=1;c<w;++c ){ v.push_back(value(gl,c)); }
        row r; for( auto &x : v ){ r.push_back(x); }
        Row key; for( auto &x : v ){ key.push_back(enc(x)); }
        s[std::vector<lex::scalar>{}] = r; model.insert(key);
      }
      log.push_back("bulk load " + std::to_string(nb) + " rows, " + std::to_string(lead) + " leading values");
      if( gl()%2 ){ for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } } log.push_back("merge leaves after the bulk load"); }
      inv("the bulk load");
    }
    for( long round=0; round<rounds && failures==0; ++round ){
      g_seed = seed; g_round = round; arm(30);
      if( gl()%3==0 ){                                                  // merge every leaf's tail into its sorted part (the `what == 11` step further down is never reached: what is below 10)
        for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } }
        log.push_back("merge leaves (second stream)");
      }
      if( !inv_fast("merge leaves (second stream)") ){ break; }
      int ops = 1 + g()%12;
      for( int o=0;o<ops;++o ){
        int what = g()%10;
        if( what < 6 || model.empty() ){                                  // insert
          std::vector<lex::scalar> v; int w = 1 + g()%3; for( int c=0;c<w;++c ){ v.push_back(value(g,c)); }
          row r; for( auto &x : v ){ r.push_back(x); }
          Row key; for( auto &x : v ){ key.push_back(enc(x)); }
          s[std::vector<lex::scalar>{}] = r; model.insert(key);
          log.push_back("insert w=" + std::to_string(w));
        }else if( what == 7 && model.size() > 4 ){                      // delete several rows in one call
          std::vector<row> victims; int k = 2 + g()%4;
          for( int j=0;j<k && !model.empty();++j ){
            auto it = model.begin(); std::advance(it, g()%model.size());
            row r; for( auto &b : *it ){ r.push_back(lex::scalar(lex::raw(b))); }
            victims.push_back(r); model.erase(it);
          }
          store::erase_rows(victims);
          log.push_back("erase_rows " + std::to_string(victims.size()));
        }else if( what < 8 ){                                            // delete one existing row
          auto it = model.begin(); std::advance(it, g()%model.size());
          Row key = *it; row r; for( auto &b : key ){ r.push_back(lex::scalar(lex::raw(b))); }
          s[r] = nullptr; model.erase(it);
          log.push_back("delete w=" + std::to_string(key.size()));
        }else if( what == 11 ){                                          // merge every leaf's tail into its sorted part
          for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } }
          log.push_back("merge leaves");
        }else{                                                           // save and reload
          s.save(file); store::root.clear(); s.get(file); std::remove(file.c_str());
          log.push_back("save+reload");
        }
        if( !inv_fast(log.back()) ){ break; }                                     // after every operation: the leaves that changed
      }
      if( failures ){ break; }
      int nq = 1 + g()%3;
      for( int qn=0; qn<nq; ++qn ){
        Node q; int nd = 1 + g()%3; q.kind = 2;
        for( int d=0; d<nd; ++d ){
          Node conj; conj.kind = 1; int na = 1 + g()%3;
          for( int a=0;a<na;++a ){
            Node at; at.kind=0; at.a.c = g()%3; at.a.op = g()%6; at.a.kv = value(g, at.a.c); at.a.k = enc(at.a.kv);
            if( arith && ga()%4==0 ){                  // replace it with an arithmetic atom (over the numeric columns unless the columns are mixed)
              const int cols[] = {0, 2, 1}; const int ncol = mixed ? 3 : 2;
              at.a.type = 1 + (int)(ga()%2); at.a.c = cols[ga()%ncol]; at.a.op = (int)(ga()%6); at.a.kd = KK[ga()%15];
              if( at.a.type==1 ){ at.a.a = AA[ga()%6]; at.a.b = BB[ga()%4]; }
              else{ do{ at.a.c2 = cols[ga()%ncol]; }while( at.a.c2==at.a.c ); at.a.form = (int)(ga()%3); }
            }
            conj.kids.push_back(at);
          }
          q.kids.push_back(conj);
        }
        store::whole_leaf_shortcut = g()%4 != 0;
        if( explore ){ draw_switches(); }
        log.push_back("query " + show(q) + (store::whole_leaf_shortcut ? "" : "  [shortcut off]"));
        traversal_stats::reset();
        std::set<Row> got, want;
        // one query in three is restricted to a prefix: the first one or two columns of a stored row
        std::vector<lex::scalar> prefix;
        if( g()%3==0 && !model.empty() ){
          auto it = model.begin(); std::advance(it, g()%model.size());
          size_t k = 1 + g()%2; for( size_t i=0;i<k && i<it->size();++i ){ prefix.push_back(lex::scalar(lex::raw((*it)[i]))); }
        }
        auto has_prefix = [&](const Row &r){ if( r.size()<prefix.size() ){ return false; }
          for( size_t i=0;i<prefix.size();++i ){ if( r[i]!=enc(prefix[i]) ){ return false; } } return true; };
        if( !prefix.empty() ){ log.push_back("  restricted to a prefix of " + std::to_string(prefix.size()) + " column(s)"); }
        auto handle = prefix.empty() ? s[std::vector<lex::scalar>{}] : s[prefix];
        const bool arith_q = has_arith(q); if( arith_q ){ ++arith_queries; }
        for( auto r : handle[build(q)] ){ Row k; for( auto &c : r ){ k.push_back(enc(c)); } if( !arith_q || plain_for(q,k) ){ got.insert(k); } }
        for( auto &r : model ){ if( eval(q,r)==2 && has_prefix(r) && (!arith_q || plain_for(q,r)) ){ want.insert(r); } }
        ++queries; shortcut_leaves += traversal_stats::leaves_accepted;
        if( got != want ){ fail("got " + std::to_string(got.size()) + " rows, expected " + std::to_string(want.size())); break; }
      }
      // Lookups on the leading columns of stored rows: `col0 == v`, `col0 == v AND col1 == w` (and with a third column), the last column sometimes a range (< <= > >=), sometimes two such
      // conjunctions joined by OR. These are what the leaf seek answers (store.h search_leaf, DESIGN_NOTES 66, 66d); the random atoms above hardly ever form one, and leaves had no sorted part.
      for( int lk=0; lk<(explore ? 4 : 2) && failures==0 && !model.empty(); ++lk ){
        if( gl()%2 ){ continue; }
        auto mk = [&](){
          auto it = model.begin(); std::advance(it, gl()%model.size());
          Node conj; conj.kind = 1; size_t k = 1 + gl()%3; if( k > it->size() ){ k = it->size(); }
          for( size_t i=0;i<k;++i ){
            Node at; at.kind = 0; at.a.c = (int)i; at.a.op = 4; at.a.kv = lex::scalar(lex::raw((*it)[i])); at.a.k = (*it)[i];
            if( i+1==k && gl()%3==0 ){ at.a.op = (int)(gl()%4); }
            conj.kids.push_back(at);
          }
          return conj;
        };
        Node q; q.kind = 2; q.kids.push_back(mk()); if( gl()%4==0 ){ q.kids.push_back(mk()); }
        store::whole_leaf_shortcut = gl()%4 != 0;
        if( explore ){ draw_switches(); }
        log.push_back("lookup " + show(q) + (store::whole_leaf_shortcut ? "" : "  [shortcut off]"));
        traversal_stats::reset();
        std::set<Row> got, want;
        for( auto r : s[std::vector<lex::scalar>{}][build(q)] ){ Row k; for( auto &c : r ){ k.push_back(enc(c)); } got.insert(k); }
        for( auto &r : model ){ if( eval(q,r)==2 ){ want.insert(r); } }
        ++lookup_queries; seeks += traversal_stats::leaves_sought; prefiltered += traversal_stats::tail_prefiltered;
        if( got != want ){ fail("lookup: got " + std::to_string(got.size()) + " rows, expected " + std::to_string(want.size())); break; }
      }
      if( failures==0 && (round % 5 == 4 || round == rounds - 1) ){ inv("the queries of the round (reads split the lattice)"); }          // the whole lattice with routing: every fifth round and the last (every round cost 40 s of 80)
    }
    for( auto const &l : log ){ for( unsigned char ch : l ){ digest = (digest ^ ch) * 1099511628211ull; } digest = (digest ^ 0xff) * 1099511628211ull; }   // every query, insert, delete and merge of the seed, in order
    if( failures==0 && (seed-first)%10==9 ){ std::cerr << "seeds up to " << seed << " ok\n"; }
  }
  arm(0);
  std::cerr << "soak: " << seeds << " seeds, " << queries << " queries (" << arith_queries << " with arithmetic), " << shortcut_leaves << " leaves accepted whole, " << lookup_queries << " lookups (" << seeks << " leaves sought, " << prefiltered << " tail rows rejected by their bytes), " << combos.size() << " of 64 switch combinations, " << failures << " failures, inputs digest " << std::hex << digest << std::dec << "\n";
  std::cerr << "soak: " << inv_checks << " invariant checks (block::check and store::check), " << (failures ? "see the failures above" : "no violation") << "\n";
  return failures ? 1 : 0;
}
