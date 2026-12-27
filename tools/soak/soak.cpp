// Randomized soak: a store against a plain model. Each round inserts, deletes, saves and reloads, and
// answers random range queries (AND/OR of comparisons of a column with a constant); every answer is
// compared with a direct evaluation over the model's rows, in Kleene logic (a row without the column
// is unknown). The whole-leaf shortcut is switched on and off at random, so both paths are checked.
//   soak [first_seed] [seeds] [rounds]          default 1 20 200
//   soak --mixed ...                            columns hold both numbers and strings
// A round that makes no progress for 30 s reports SOAK HANG and exits 2.
// A failure prints the seed and the last operations; the same seed replays it.
#include "qtl/store.h"
#include <cstdio>
#include <csignal>
#include <unistd.h>
#include <sys/time.h>
#include <iostream>
#include <random>
#include <set>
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

struct Atom { int c; int op; Bytes k; lex::scalar kv; };   // column c <op> constant
struct Node { int kind; Atom a; std::vector<Node> kids; };   // kind 0 atom, 1 AND, 2 OR
static const char *OPS[] = {"<","<=",">",">=","==","!="};

static int tri(const Atom &a, const Row &r){            // 0 F, 1 U, 2 T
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
static expr build(const Node &n){
  auto col = [](int i){ return expr(op::column, std::to_string(i)); };
  if( n.kind==0 ){
    auto k = expr(op::lit, interval(n.a.kv));
    auto c = col(n.a.c);
    switch( n.a.op ){ case 0: return c<k; case 1: return c<=k; case 2: return c>k; case 3: return c>=k; case 4: return c==k; default: return c!=k; }
  }
  expr e = build(n.kids[0]);
  for( size_t i=1;i<n.kids.size();++i ){ e = n.kind==1 ? (e && build(n.kids[i])) : (e || build(n.kids[i])); }
  return e;
}
static std::string show(const Node &n){
  if( n.kind==0 ){ std::ostringstream o; o << "col" << n.a.c << OPS[n.a.op] << qtl::visible(n.a.k); return o.str(); }
  std::string s = "("; for( size_t i=0;i<n.kids.size();++i ){ if( i ){ s += n.kind==1 ? " AND " : " OR "; } s += show(n.kids[i]); } return s+")";
}

int main(int argc, char **argv){
  bool mixed=false; std::vector<long> nums;
  for( int i=1;i<argc;++i ){ if( std::string(argv[i])=="--mixed" ){ mixed=true; } else { nums.push_back(std::atol(argv[i])); } }
  long first = nums.size()>0 ? nums[0] : 1, seeds = nums.size()>1 ? nums[1] : 20, rounds = nums.size()>2 ? nums[2] : 200;
  const double numv[] = {-5,-1,0,0.5,1,2,3,10,100,1e6};
  const char *strv[] = {"","a","ab","b","c","zz"};
  auto value = [&](std::mt19937_64 &g, int c)->lex::scalar{
    bool number = mixed ? (g()%2==0) : (c!=1);        // column 1 holds text unless mixed
    if( number ){ return lex::scalar(numv[g()%10]); }
    if( g()%9==0 ){ return lex::scalar(std::string("a\0b",3)); }
    return lex::scalar(std::string(strv[g()%6]));
  };
  long failures=0, queries=0, shortcut_leaves=0;
  std::signal(SIGALRM, on_stall);
  std::signal(SIGPROF, on_alarm);   // CPU time, not wall clock: a paused or starved process is not a hang
  for( long seed=first; seed<first+seeds; ++seed ){
    std::mt19937_64 g(seed);
    store s; store::root.clear();
    std::set<Row> model; std::vector<std::string> log;
    auto fail = [&](const std::string &why){
      ++failures; std::cerr << "SOAK FAIL seed " << seed << ": " << why << "\n";
      for( size_t i = log.size()>12 ? log.size()-12 : 0; i<log.size(); ++i ){ std::cerr << "    " << log[i] << "\n"; }
    };
    const std::string file = "build/soak_" + std::to_string(seed) + ".tmp";
    for( long round=0; round<rounds && failures==0; ++round ){
      g_seed = seed; g_round = round; arm(30);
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
      }
      int nq = 1 + g()%3;
      for( int qn=0; qn<nq; ++qn ){
        Node q; int nd = 1 + g()%3; q.kind = 2;
        for( int d=0; d<nd; ++d ){
          Node conj; conj.kind = 1; int na = 1 + g()%3;
          for( int a=0;a<na;++a ){
            Node at; at.kind=0; at.a.c = g()%3; at.a.op = g()%6; at.a.kv = value(g, at.a.c); at.a.k = enc(at.a.kv);
            conj.kids.push_back(at);
          }
          q.kids.push_back(conj);
        }
        store::whole_leaf_shortcut = g()%4 != 0;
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
        for( auto r : handle[build(q)] ){ Row k; for( auto &c : r ){ k.push_back(enc(c)); } got.insert(k); }
        for( auto &r : model ){ if( eval(q,r)==2 && has_prefix(r) ){ want.insert(r); } }
        ++queries; shortcut_leaves += traversal_stats::leaves_accepted;
        if( got != want ){ fail("got " + std::to_string(got.size()) + " rows, expected " + std::to_string(want.size())); break; }
      }
    }
    if( failures==0 && (seed-first)%10==9 ){ std::cerr << "seeds up to " << seed << " ok\n"; }
  }
  arm(0);
  std::cerr << "soak: " << seeds << " seeds, " << queries << " queries, " << shortcut_leaves << " leaves accepted whole, " << failures << " failures\n";
  return failures ? 1 : 0;
}
