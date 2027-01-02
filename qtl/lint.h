#pragma once
// A lint for statements: advisory warnings about expressions that are probably mistakes, found WITHOUT evaluating anything.
// DESIGN_NOTES section 63 is the design; this is stage 1 of it (checks L1, L2, L5, L7), and nothing else in the library depends on it.
//
// It reads a parsed expression and never changes it; evaluation never asks it; a result a query gives is the same with it on or off.
// A finding goes into `report` (tests read that) and, when `enabled` (SQL: SET LINT = 1), onto std::cerr as a "warning:" line.
// What it could not check (an operand of unknown kind) is counted, not passed: "unchecked" is not "fine".
//
// Kinds are what an expression is, by what it was declared or written as:
//   number, string, truth, pack, unknown. A column has the kind of the type CREATE TABLE gave it (double: number, varchare: string);
//   a literal has the kind it was WRITTEN as (operation::written_form: the value alone cannot say, a number and the text with the
//   same bytes are one literal once parsed); a function has the kind its signature gives; anything else is unknown, and every check
//   is silent about unknown.
// Joins: the columns of the tables side by side (table k's column c is column offset(k)+c, as the join binds them): `join_decl`.
// Checks:
//   L1 arithmetic with a literal written in quotes ('12'+1: the bytes are read as a number, which is rarely what was meant)
//   L2 arithmetic on a column declared as a string (or on a function that returns one)
//   L5 an unknown type name in CREATE TABLE (it is treated as text; a misspelt `double` would silently be a string column)
//   L7 an unknown word in a column's declaration (the words after the type; `text` and `raw` are enforced)
// A column is a string only when its declaration says `text`; `varchare` alone is storage and printing and says nothing about the values (DESIGN_NOTES section 63).
// needs qtl::expr (expr.h, which has no include guard: the includer has already included it, as sql.h does)
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace qtl::lint {

using node = qtl::tree<qtl::operation<>>;

enum class kind : std::uint8_t { unknown, number, string, truth, pack };
inline const char *name(kind k){
  switch( k ){ case kind::number: return "number"; case kind::string: return "string"; case kind::truth: return "truth";
              case kind::pack: return "pack"; default: return "unknown"; }
}

struct column_decl {
  std::string name, type;                  // as written
  kind k = kind::unknown;
  std::vector<std::string> words;          // what followed the type, one word per expression (NOT, nominal, quantity, ...)
};
using table_decl = std::map<int, column_decl>;                 // by column number, 1-based, as `column(N)`

struct diagnostic { std::string code, message, text; };        // text: the statement's expression, as written

inline bool enabled = std::getenv("QTL_LINT") != nullptr;   // SQL: SET LINT = 1; the environment variable runs a whole program (the test corpus) with it on
inline std::map<std::string, table_decl> tables;               // by table name
inline std::vector<diagnostic> report;                         // every finding since the last clear_report()
inline std::size_t checked = 0, unchecked = 0;                 // operand checks made / skipped because the operand's kind is unknown
inline std::size_t totals_checked = 0, totals_unchecked = 0, totals_findings = 0;          // over the whole run, for the summary at exit
inline void clear_report(){ report.clear(); checked = unchecked = 0; }

inline void note(const std::string &code, const std::string &message, const std::string &text){
  report.push_back({code, message, text}); ++totals_findings;
  std::cerr << "warning: " << code << " " << message << (text.empty() ? "" : "  in: " + text) << '\n';
}

// the types CREATE TABLE knows (sql.h's is_numeric holds the same two names)
// A type says how a column is stored and printed, not what its values mean: `double` is a number, `varchare` is unknown until the declaration says
// `text` (characters: L1/L2 apply) or `raw` (any bytes, numbers included: no check applies). An unknown type name is nullopt (L5).
inline std::optional<kind> type_kind(const std::string &t){
  if( t == "double" ){ return kind::number; }
  if( t == "varchare" ){ return kind::unknown; }
  return std::nullopt;
}
// the words a declaration may use after the type; `text` and `raw` are enforced (the others are recorded only)
inline const std::set<std::string> &known_words(){
  static const std::set<std::string> w{"NOT", "arithmetic", "nominal", "quantity", "point", "text", "raw"};
  return w;
}

// The one place a column's declaration is read (section 63: the convention may change; only this function should then).
// `words` are the heads of the expressions after the type. Records the column; reports L5 and L7 when the lint is on.
inline void declare_column(const std::string &table, int number, const std::string &name, const std::string &type, const std::vector<std::string> &words){
  column_decl d; d.name = name; d.type = type; d.words = words;
  if( auto k = type_kind(type) ){ d.k = *k; }
  else if( enabled ){ note("L5", "unknown type '" + type + "' for " + table + "." + name + " (known: double, varchare)", ""); }
  { for( auto const &w : words ){
    if( w == "text" ){ d.k = kind::string; }        // characters: arithmetic on it is a mistake
    if( w == "raw" ){ d.k = kind::unknown; }        // any bytes, a number may live here: no check applies
  } }
  if( enabled ){ for( auto const &w : words ){ if( !known_words().count(w) ){ note("L7", "unknown word '" + w + "' in the declaration of " + table + "." + name, ""); } } }
  tables[table][number] = d;
}
// the words of one declaration expression: a bare name `nominal`, the name of a call `quantity(m*s^-1)`, or `NOT x`, which the
// expression grammar reads as the prefix operator ~ applied to x (words NOT, x)
inline std::vector<std::string> head_words(const node &e){
  if( e.o == qtl::op::complement && e.branches.size() == 1 ){
    std::vector<std::string> w{"NOT"}; for( auto const &x : head_words(e.branches[0]) ){ w.push_back(x); } return w;
  }
  return {e.identifier ? *e.identifier : std::string("?")};
}

// what a function returns; unlisted functions answer unknown
inline kind function_kind(const std::string &f, kind first_arg){
  static const std::set<std::string> numbers{"ABS", "FLOOR", "CEIL", "ROUND", "POWER", "SUM", "AVG", "COUNT", "STRING_TO_NUMBER", "SQRT", "CBRT", "EXP", "EXPM1", "LN", "LOG10", "LOG2", "LOG", "SIN", "COS", "TAN", "ASIN", "ACOS", "ATAN", "ATAN2", "SINH", "COSH", "TANH", "HYPOT", "PI"};
  if( numbers.count(f) ){ return kind::number; }
  if( f == "NUMERIC_TO_STRING" ){ return kind::string; }
  if( f == "PACK" ){ return kind::pack; }
  if( f == "MIN" || f == "MAX" ){ return first_arg; }
  return kind::unknown;
}

// What `e` is, reporting what looks wrong inside it. `e` is bound (names replaced by column(N)), `cols` is the declared columns of the
// table it reads (or null), `text` is the statement's expression as written, for the message. With report false it only answers
// (no finding, no count).
// (the children of a node are `node`s, not `expr`s: passing one as an expr would copy the node without its branches)
inline kind kind_of(const node &e, const table_decl *cols, const std::string &text, bool report=true){
  using qtl::op;
  switch( e.o ){
    case op::lit:    return e.written_form == 1 ? kind::number : e.written_form == 2 ? kind::string : kind::unknown;
    case op::column: {
      if( !cols || !e.identifier ){ return kind::unknown; }
      int n = 0; try{ n = std::stoi(*e.identifier); }catch( ... ){ return kind::unknown; }
      auto c = cols->find(n); return c == cols->end() ? kind::unknown : c->second.k;
    }
    case op::function: {
      kind first = kind::unknown; bool have = false;
      for( auto const &b : e.branches ){ const kind k = kind_of(b, cols, text, report); if( !have ){ first = k; have = true; } }
      return e.identifier ? function_kind(*e.identifier, first) : kind::unknown;
    }
    case op::negate: case op::pow: case op::multiplies: case op::divides: case op::plus: case op::minus: {
      for( auto const &b : e.branches ){
        const kind k = kind_of(b, cols, text, report);
        if( !report ){ continue; }
        if( k == kind::unknown ){ ++unchecked; ++totals_unchecked; continue; }
        ++checked; ++totals_checked;
        if( k != kind::string ){ continue; }
        if( b.o == op::lit ){ note("L1", "arithmetic on a string literal: its bytes are read as a number (for text, NUMERIC_TO_STRING(STRING_TO_NUMBER('..') + ..))", text); }
        else{ note("L2", "arithmetic on " + std::string(b.o == op::column ? "a column declared as a string" : "a string value"), text); }
      }
      return kind::number;
    }
    case op::equal_to: case op::not_equal_to: case op::less: case op::greater: case op::greater_equal: case op::less_equal:
    case op::logical_not: case op::logical_and: case op::logical_or: case op::match: case op::search:
      for( auto const &b : e.branches ){ (void)kind_of(b, cols, text, report); }
      return kind::truth;
    default:
      for( auto const &b : e.branches ){ (void)kind_of(b, cols, text, report); }
      return kind::unknown;
  }
}

// ---- printing a statement the way it was written (the stringify hint, section 63) ----
// Sets print_form on the literals the program built (written_form 0, e.g. a value taken from SET) from where they sit: under arithmetic or
// a function that takes numbers a literal is a number; the other side of a comparison takes the kind of the side that is known. A literal the
// parser read already says how it was written. Printing only: evaluation never reads print_form.
inline void annotate(node &e, kind expected, const table_decl *cols){
  using qtl::op;
  if( e.o == op::lit ){ if( e.written_form == 0 ){ e.print_form = expected == kind::number ? 1 : expected == kind::string ? 2 : 0; } return; }
  static const std::set<std::string> number_args{"ABS", "FLOOR", "CEIL", "ROUND", "POWER", "NUMERIC_TO_STRING", "SUM", "AVG", "SQRT", "CBRT", "EXP", "EXPM1", "LN", "LOG10", "LOG2", "LOG", "SIN", "COS", "TAN", "ASIN", "ACOS", "ATAN", "ATAN2", "SINH", "COSH", "TANH", "HYPOT", "PI"};
  for( std::size_t i = 0; i < e.branches.size(); ++i ){
    kind want = kind::unknown;
    switch( e.o ){
      case op::negate: case op::pow: case op::multiplies: case op::divides: case op::plus: case op::minus: want = kind::number; break;
      case op::equal_to: case op::not_equal_to: case op::less: case op::greater: case op::greater_equal: case op::less_equal:
        if( e.branches.size() == 2 ){ want = kind_of(e.branches[1 - i], cols, "", false); }
        break;
      case op::function:
        if( e.identifier && number_args.count(*e.identifier) ){ want = kind::number; }
        else if( e.identifier && *e.identifier == "STRING_TO_NUMBER" ){ want = kind::string; }
        break;
      default: break;
    }
    annotate(e.branches[i], want, cols);
  }
}
// the statement text with literals as written: numbers as decimal text, strings in quotes (else as stringify() prints them)
inline std::string natural_text(const qtl::expr &e, const table_decl *cols){
  qtl::expr copy = e;
  annotate(copy, kind::unknown, cols);
  return copy.stringify_natural();
}
inline std::string natural_text(const qtl::expr &e, const std::string &table){
  const table_decl *cols = nullptr;
  if( auto t = tables.find(table); t != tables.end() ){ cols = &t->second; }
  return natural_text(e, cols);
}

// the declarations of a join's tables laid side by side: table k's column c is wide column offset[k]+c (the join's own numbering)
inline table_decl join_decl(const std::vector<std::string> &names, const std::vector<std::size_t> &offset){
  table_decl wide;
  for( std::size_t k = 0; k < names.size(); ++k ){
    if( auto t = tables.find(names[k]); t != tables.end() ){ for( auto const &c : t->second ){ wide[int(offset[k]) + c.first] = c.second; } }
  }
  return wide;
}
inline void check(const node &bound, const table_decl *cols, const std::string &text){ (void)kind_of(bound, cols, text); }
inline void check(const node &bound, const std::string &table, const std::string &text){
  const table_decl *cols = nullptr;
  if( auto t = tables.find(table); t != tables.end() ){ cols = &t->second; }
  check(bound, cols, text);
}

// with the environment variable set, a program that ends says how much the lint could and could not check (a corpus run needs the coverage, not only the findings)
inline struct summary_at_exit {
  ~summary_at_exit(){ if( std::getenv("QTL_LINT") ){ std::cerr << "lint totals: " << totals_checked << " operands checked, " << totals_unchecked << " not checkable (kind unknown), " << totals_findings << " findings\n"; } }
} summary_at_exit_instance;

} // namespace qtl::lint
