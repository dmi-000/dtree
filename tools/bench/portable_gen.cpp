// Prints N random expressions in the portable syntax (stringify_portable), one per line, for tools/bench/portable_cpp_check.py, which pastes them into a C++ file as code, compiles it, and requires each
// compiled expression to print as the same text: so what the printer writes is valid C++ with the same meaning (DESIGN_NOTES 75).
//   build/portable_gen [N] [SEED]
// The generator leaves out (1) a comparison whose operand is itself a comparison: C++ reads a<b<c as a chained comparison (the operators build a && b<c), so that tree cannot be written with operators; and
// (2) a string literal anywhere but beside a column or a number in a comparison: "x"_s is a lex::string, not an expression, so C++ finds no operator for two of them or for one under a unary operator.
#include "qtl/store.h"
#include "qtl/expr.h"
#include <iostream>
#include <random>
int main(int argc, char **argv){
  const int N = argc > 1 ? std::atoi(argv[1]) : 300; std::mt19937_64 g(argc > 2 ? std::atoi(argv[2]) : 1);
  auto col = [&](){ return qtl::expr(qtl::op::column, std::to_string(g() % 4)); };
  const std::vector<std::string> numbers{"0","5","-4","9.8","0.1","1e3","123456789012345678","0.000001","3.25","-0.5","100"};
  const std::vector<std::string> strings{"apple","a\"b","back\\slash","","12","x y","\x01\xff","\x8a","tab\there","q'uote"};
  auto lit_num = [&](){ return qtl::expr(qtl::op::lit, qtl::interval(lex::scalar(lex::number(numbers[g() % numbers.size()])))); };
  auto lit_str = [&](){ return qtl::expr(qtl::op::lit, qtl::interval(lex::scalar(strings[g() % strings.size()]))); };
  std::function<qtl::expr(int, bool)> make = [&](int depth, bool no_cmp)->qtl::expr{
    const unsigned k = (unsigned)(g() % (depth <= 0 ? 3 : (no_cmp ? 8 : 9)));
    switch( k ){
    case 0: return col(); case 1: return lit_num(); case 2: return col();
    case 3: { static const qtl::op ar[] = {qtl::op::plus, qtl::op::minus, qtl::op::multiplies, qtl::op::divides, qtl::op::pow}; return qtl::expr(ar[g() % 5], {make(depth - 1, false), make(depth - 1, false)}); }
    case 4: return qtl::expr((g() % 2) ? qtl::op::logical_and : qtl::op::logical_or, {make(depth - 1, false), make(depth - 1, false)});
    case 5: return qtl::expr(qtl::op::logical_not, {make(depth - 1, false)});
    case 6: return qtl::expr(qtl::op::complement, {make(depth - 1, false)});
    case 7: return qtl::expr(qtl::op::negate, {make(depth - 1, false)});
    default: { static const qtl::op cmp[] = {qtl::op::less, qtl::op::greater, qtl::op::less_equal, qtl::op::greater_equal, qtl::op::equal_to, qtl::op::not_equal_to};
      if( g() % 3 == 0 ){ qtl::expr a = (g() % 2) ? col() : lit_num(), b = lit_str(); if( g() % 2 ){ std::swap(a, b); } return qtl::expr(cmp[g() % 6], {a, b}); }   // a string beside a column or a number
      return qtl::expr(cmp[g() % 6], {make(depth - 1, true), make(depth - 1, true)}); }
    } };
  for( int i = 0; i < N; ++i ){ std::cout << make(3, false).stringify_portable() << "\n"; }
}
