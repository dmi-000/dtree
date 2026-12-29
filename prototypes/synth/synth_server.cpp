// Server for the synthetic-column advisor experiment (scratch engine = upstream blockport4 + the string functions of prototypes/trees/bp4_tree.patch).
//   synth_server table  CSV SCHEMA [X=EXPR ...]   the table's rows in a store, one row per record; X=EXPR appends a derived COLUMN (column 8, 9, ...) to every row
//   synth_server index  CSV SCHEMA TAG=EXPR ...   index rows (TAG, key, id), one family per TAG, key = the expression's value over the record (number or string)
// SCHEMA is a string of n/s per column.   Commands:  Q <expression>  (table)   R <tag> <op> <constant>  (index: rows of the family whose key satisfies `key op constant`)
// Reply: OK <rows> <ms> <leaf_rows_evaluated> <vertices_visited>, then one id per line. K <tag>: the number of rows of the family.
#include "qtl/expr.h"
#include "qtl/store.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
using namespace qtl;
static double now(){ return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static bool parse_expr(const std::string &text, qtl::expr &r){ std::string s(text); auto b = s.begin(); boost::spirit::x3::ascii::space_type sp; return phrase_parse(b, s.end(), qtl::start_rule, sp, r) && b == s.end(); }
int main(int argc, char **argv){
  if( argc < 4 ){ return 2; }
  const std::string mode = argv[1], schema = argv[3];
  std::vector<std::vector<std::string>> recs; { std::ifstream in(argv[2]); std::string line; while( std::getline(in, line) ){ std::vector<std::string> f; std::stringstream ss(line); std::string x; while( std::getline(ss, x, ',') ){ f.push_back(x); } recs.push_back(f); } }
  auto scalar_of = [&](std::size_t col, const std::string &x){ return schema[col] == 'n' ? lex::scalar(lex::number(std::stod(x))) : lex::scalar(x); };
  struct Def { std::string tag; qtl::expr e; }; std::vector<Def> defs;
  for( int a = 4; a < argc; ++a ){ std::string arg = argv[a]; const auto eq = arg.find('='); qtl::expr r; if( !parse_expr(arg.substr(eq + 1), r) ){ std::printf("BAD-DEFINITION %s\n", arg.c_str()); return 1; } defs.push_back({arg.substr(0, eq), r}); }
  store s; store::root.clear(); const double t0 = now();
  // DESIGN_NOTES section 64: no split below this many rows (a run of row fetches by id may otherwise fragment the lattice)
  if( const char *m = getenv("SPLIT_MIN_ROWS") ){ store::split_min_rows = std::strtoul(m, nullptr, 10); }
  std::size_t nrows = 0, ndropped = 0;
  for( auto const &rec : recs ){
    std::vector<qtl::interval> cols; std::vector<lex::scalar> base;
    for( std::size_t c = 0; c < rec.size(); ++c ){ base.push_back(scalar_of(c, rec[c])); cols.push_back(qtl::interval(base.back())); }
    if( mode == "table" ){
      std::vector<lex::scalar> row_v = base;
      for( auto &d : defs ){ qtl::interval r = d.e.eval({}, qtl::intvec<lex::scalar>(cols)); if( r.is_null() || !r.is_point() ){ row_v.push_back(lex::scalar(std::string())); ++ndropped; } else{ row_v.push_back(r.l().value()); } }
      s[std::vector<lex::scalar>{}] = row(row_v); ++nrows;
    }else{
      for( auto &d : defs ){ qtl::interval r = d.e.eval({}, qtl::intvec<lex::scalar>(cols)); if( r.is_null() || !r.is_point() ){ ++ndropped; continue; }
        s[std::vector<lex::scalar>{}] = row(std::vector<lex::scalar>{lex::scalar(d.tag), r.l().value(), base[0]}); ++nrows; }
    }
  }
  std::printf("READY %zu %zu %.2f %zu\n", recs.size(), nrows, now() - t0, ndropped); std::fflush(stdout);
  std::string line;
  while( std::getline(std::cin, line) ){
    if( line.size() < 3 ){ continue; }
    const char kind = line[0]; qtl::expr e; std::size_t idcol = 0;
    if( kind == 'Q' ){ if( !parse_expr(line.substr(2), e) ){ std::printf("BAD-EXPRESSION\n"); std::fflush(stdout); continue; } }
    else if( kind == 'R' || kind == 'K' ){
      std::stringstream ss(line.substr(2)); std::string tag, op, rest; ss >> tag >> op; std::getline(ss, rest); idcol = 2;
      qtl::expr tagq; parse_expr("column(0) = '" + tag + "'", tagq);
      if( kind == 'K' ){ e = tagq; }
      else{ qtl::expr keyq; if( !parse_expr("column(1) " + op + " " + rest, keyq) ){ std::printf("BAD-EXPRESSION\n"); std::fflush(stdout); continue; } e = tagq && keyq; }
    }else{ continue; }
    traversal_stats::reset(); const double a = now(); std::vector<long long> got;
    for( auto r : s[e] ){ auto it = r.begin(); for( std::size_t i = 0; i < idcol; ++i ){ ++it; } got.push_back((long long)(double)(lex::number)(*it)); }
    const double d = now() - a;
    std::printf("OK %zu %.3f %lu %lu\n", got.size(), d * 1000, traversal_stats::leaf_rows_evaluated, traversal_stats::vertices_visited);
    if( kind != 'K' ){ for( auto g : got ){ std::printf("%lld\n", g); } }
    std::fflush(stdout);
  }
}
