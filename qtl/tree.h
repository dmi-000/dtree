#pragma once
#include <cstring>
#include <cfenv>
#include <cstdlib>
//#define _LIBCPP_BEGIN_NAMESPACE_STD namespace std{
//#define _LIBCPP_END_NAMESPACE_STD }
#include "out.h"
#include "interval.h"
//#include <strstream>
#include <cmath>
#include <functional>
#include <type_traits>
#include <typeinfo>
#include <optional>
#include "operators.h"
#include "date.h"
#include "../re_and/re_interval.h"
namespace qtl{
  // PHASE2 B1 §43 test hook: counts invocations of the "COUNT_CALLS" functab
  // entry (registered below, alongside ABS/NUMERIC_TO_STRING/PRINT). Lives
  // at namespace scope, not as a template-class static, so store.h's test
  // section can read/reset it without naming operation<V,V1>'s template
  // arguments. functab is `static const` (a compile-time table), so a
  // test-only entry has to be baked into the header rather than registered
  // at runtime from the test block -- harmless in production, it is just
  // one more unused function name unless a test calls it by name.
  inline unsigned long count_calls_counter = 0;
  enum class op{
#define X(n,a,o,f,p,c) n,
    OP_TABLE
#undef X
}; // end class op
  // the last column of OP_TABLE, see operators.h
  // switch for measuring: false makes every function call opaque to ranges and to split hints, as before store 45b
  inline bool use_function_ranges=true;
  // Arithmetic (+ - *) over columns and constants may be answered over a leaf's range, by interval arithmetic; false keeps such a comparison unknown over a range (the behaviour
  // before 2026-12-29). Arithmetic is defined on canonical numbers: on other bytes the result is unspecified, and a row holding them may or may not match (store.h section 45f);
  // the answer for every canonical row is exact, because range arithmetic gives "universal" when an end of the range is not canonical (interval.h use_canonical_range_guard).
  inline bool use_arithmetic_ranges=true;
  // A search that found no split from the expression's hints (no `column <op> constant`: price*qty > 49000) may split on a column the predicate reads, at the nearest value the SAMPLED rows that
  // passed reach (store.h for_each_split_candidate), when the range form of the predicate can prune at all. A split anywhere is correct; false keeps only the hinted splits.
  inline bool use_sampled_split_candidates=true;
  // A search of a leaf whose rows are sorted on column 0 (block.h) reads only the run of them that a bound on column 0 in the predicate can match, found by binary search, plus the unsorted tail
  // (store.h search_leaf). false reads every row, as before.
  inline bool use_leaf_seek=true;
  inline std::size_t leaf_seek_range_fraction=16;   // a RANGE on column 0 is sought too when its run is at most 1/this of the leaf's sorted part (0: a range is read whole, as before 2027-01-01; DESIGN_NOTES 74)
  inline bool use_tail_prefilter=true;  // a sought leaf's unsorted tail: reject a row by the byte bounds of the columns the predicate bounds, before expanding it (store.h search_leaf; DESIGN_NOTES 66f)
  inline int leaf_seek_max_columns=8;  // columns tried when narrowing a run (store.h search_leaf)
  inline std::size_t leaf_seek_max_run=256;  // a lookup that matches more rows than this in a leaf is read whole (store.h search_leaf); 16 until 2026-12-30: DESIGN_NOTES 66e
  enum class range_capability{ prunes, transparent, opaque };
  constexpr range_capability capability(op o){
    switch( o ){
#define X(n,a,o_,f,p,c) case op::n: return range_capability::c;
    OP_TABLE
#undef X
    }
    return range_capability::opaque;
  }
  //  template< class C>
  //class tree;

// lazyvec: lazy transform over a container. Predates std::ranges/views::transform.
// Has two function slots:
//   p — per-element transform (analogous to views::transform)
//   f — whole-vector reduce (no direct std::ranges equivalent; preserve if modernising)
// The const_iterator applies p on dereference, deferring the transform until needed.
template<class A,template<typename...> typename V=std::vector,class P=A>
class lazyvec{
   const V<P>& v;
   public:
   std::function<A(const lazyvec&)>f=[this](const lazyvec<A,V,P>&v){ TRACE( std::cerr << "uninitialized " << __PRETTY_FUNCTION__ << '\n'; ) return A(); };
   std::function<A(const P&)>p=[this](const P&p){
     if constexpr ( std::is_convertible_v<P,A> ){
	 return p;
       }else{
        NOTRACE( std::cerr << "uninitialized " << __PRETTY_FUNCTION__ << '\n'; ) 
        return P();
      }
   };
   class const_iterator{
     const lazyvec& _;
     public:
     typename V<P>::const_iterator p;
     const_iterator(const lazyvec &v,typename V<P>::const_iterator p):_(v),p(p){}; 
     A operator *()const{ return _.p(*p); }
     operator A()const{ return _.p(*p); }
     bool operator !=(const const_iterator &r)const{ return p!=r.p; }
     const_iterator operator ++(){ ++p; return *this; }
     const_iterator operator ++(int){ auto t=*this; ++p; return t; }
   };
   lazyvec(const V<P>&v):v(v){}
   lazyvec(const V<P>&v,std::function<A(const P&)>f):v(v),f(f){}
   //it operator[](int i)const{ return it(*this,&v[i]); }
   A operator[](int i)const{ return p(v[i]); }
   const_iterator begin()const{ return const_iterator(*this,v.begin()); }
   const_iterator end()const{ return const_iterator(*this,v.end()); }
   size_t size()const{ return v.size(); }
   bool empty()const{ return v.empty(); }
   void push_back(const P&p){ v.push_back(p); }
   operator V<A>()const{
     V<A> ret;
     for( auto x:v ){
       ret.push_back(x);
     }
     return ret;
   }
}; // end class lazyvec

template<class A,template<typename...> typename V=std::vector,class P=A>
class vec{
    public:
    vec(){ }
    const V<P> &p;
    std::function<A(const P &)>a=[this](const P&p){ NOTRACE(std::cout << "uninitialized f " << "(" << v << ")" << std::endl; ) return A(); };
    class it{
      const vec& v;
    public:
      const P *i;
      it(const vec &v,const P *i):v(v),i(i){ NOTRACE( std::cout << __PRETTY_FUNCTION__ << std::endl; ) }
      A operator *(){ return v.a(*i); }
      operator A(){ return v.a(*i); }
    }; // end class it
    const it begin(){ return it(this,p.begin()); }
    const it end(){ return it(this,p.end()); }

    std::function<it(int)>at=[this](int i){ return a(p[i]); };

    A operator[](int i)const{ return *at(i); }

    vec(const V<P>&p,std::function<A(const P&)>a):p(p),a(a){}

    operator std::vector<A>(){
      std::vector<A> ret;
      for( auto x:p ){
	ret.push_back(f(x));
      }
      return ret;
    }
  }; // end class vec<A,V,P>;

#if 0
#ifdef __clang__
 template<class A,class C,class... Args>
 vec<A,C> _vec( A(C::*f)( const vec<A,C>&,Args...) ){ vec<A,C> v; return v; }
#else
 template<class A,class C,class... Args>
 vec( A(C::*f)( const vec<A,C>&,Args...) ) ->  vec<A,C> ;
#endif
#endif

  template<class C>
  class tree:public C{
  public:
   using base_t=C;
   using base_t::base_t;
   //    template<class A,class... Args>
   //    vec<A,C> vector( A(C::*f)( const vec<A,C>&,Args...) ){ vec<A,C> v; return v; }

    std::vector<tree>branches;
    template<class A, class... Args>
      A recurse( A(C::*f)(const std::vector<A>&,/*const*/ Args...)const ,/*const*/ Args... args)const{
            NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
	    std::vector<A> r;
	    for( auto b:branches ){ 
#if 1
	      /*NO*/TRACE( std::cerr << ""; )
#else
	      NOTRACE( std::cerr << __LINE__ << '\n'; )
#endif
	      r.push_back( (b).template recurse<A,Args...>(f,args...) );  
            }
#if 1
            /*NO*/TRACE( std::cerr << ""; )
#else
            NOTRACE( std::cerr << __LINE__ << '\n'; )
#endif
	      NOTRACE( std::cerr << *this << "->*f" << r << ",args...)" << '\n'; )
	    return (this->*f)(r,args...);
    }
    template<class A,class... Args>
      A recurse( A(C::*f)(const lazyvec<A>&,Args...) , Args... args )const{
      lazyvec<A,std::vector,tree> r(
          this->branches,
          [f,args...](const tree &e){
	    NOTRACE( std::cerr << __LINE__ << '\n'; )
	    return e.template recurse<A,Args...>(f,args...);
          }
       );
       NOTRACE( std::cerr << __LINE__ << '\n'; )
       return (this->*f)(r,args...);
     }

#if 0
     template<class A,class... Args>
      A recurse( A(C::*f)(Args...), Args... args )const{
       NOTRACE( std::cerr << __LINE__ << '\n'; )
	std::vector<A> b;
       for( auto x:ret.branches ){
	 b.push_back(x.template recurse<A,Args...>(f,args...);
       }
       return {(this->*f)(b,args...),b}
     }
#endif

    // PHASE2 B1 (ARCH §7 / DESIGN_NOTES §35): the "static analysis pass"
    // that decides which nodes are safe to memoize via C::memo. A node is
    // constant iff it and every descendant contain no op::column, no
    // unresolved op::name, and no op::function call to an impure (or
    // unknown) function -- see operation::eval()'s use of C::constant_subtree
    // and the Xfunc/functab `pure` flag above.
    //
    // Written here (generic tree<C>, not optree) because it needs direct
    // access to `branches`, which only tree<C> has -- but the switch below
    // is unavoidably domain-specific (op::column/op::name/op::function,
    // C::functab); tree<C> is, in practice, only ever instantiated with
    // C=operation<V,V1> (see CODEBASE_GUIDE.md's "awkward partition" note),
    // so this mirrors the existing precedent (optree::bind/hints are
    // equally domain-specific) rather than introducing a new one.
    //
    // Called lazily from optree::eval() (once per top-level eval() entry
    // point) rather than plumbed through bind()/every ctor: not every tree
    // reaches eval() via bind() first (e.g. store.h's §38b constructs and
    // evaluates a bare qtl::expr directly), and computing it here needs no
    // new call sites elsewhere. Idempotent per node (guarded by
    // constant_subtree already having a value) and safe against
    // tree<C>::recurse()'s copy-by-value branch iteration (see `recurse`
    // above: since this runs *before* recurse() copies `branches` out, it
    // mutates the flag on the real, persisted branch objects, and later
    // copies simply carry the already-computed bool along like any other
    // field). One accepted conservative case: an unresolved op::name is
    // judged non-constant "at the moment this runs" and that judgment is
    // then permanent for this node object -- it only forgoes memoizing
    // op::name nodes, never a correctness risk (see operation::eval()'s
    // `memoizable` check, which requires both constant_subtree and memo).
    bool compute_constant_subtree()const{
      if( this->constant_subtree.has_value() ){ return *this->constant_subtree; }
      bool c=true;
      for( auto const &b:this->branches ){
        c = b.compute_constant_subtree() && c;
      }
      switch( this->o ){
      case qtl::op::column:{ c=false; };break;
      case qtl::op::name:{ c = c && this->cachevalue.has_value(); };break;
      case qtl::op::function:{
        bool pure=false;
        if( this->identifier ){
          if( auto p=C::functab.find(*this->identifier); p!=C::functab.end() ){ pure=p->second.pure; }
        }
        c = c && pure;
      };break;
      default:{ };break;
      }
      this->constant_subtree=c;
      return c;
    }

#if 1
 tree(const tree&t):branches(t.branches),C((C)t){
      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << t << ")" << '\n'; )
    }
#endif
    //using C::C;
    tree(){};
    tree(const C &c,const std::vector<tree> &b={}):C(c),branches(b){
	NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << c << ", ";
	       std::cerr << "{" ;
    	      for( auto b:branches ){
		std::cerr << b << "\n";
              }
	       std::cerr << "}" ;
	       std::cerr << ")" << '\n'; )
      }

friend std::ostream& operator<<(std::ostream& os, const tree &o){
   qtl::ios_base::fmtflags f;
   os >> f;  
   std::string t=qtl::type_name<decltype(o)>(f.verbosity);
   os << (C)o;
   if( o.branches.size() ){
     os << "branches{\n";
     for( auto b:o.branches ){
       os << "  " << b << "\n";
    }
    os << "}\n";
   }
   return os;
 }

 }; // end class tree


// stringify() prints a literal as its encoded bytes (`"\x82"_s`). While this is set (stringify_natural(), below, sets it for the length of one call)
// a literal prints as it would be WRITTEN: a number as decimal text, a string in quotes. Default off: nothing that prints today changes.
inline thread_local bool print_natural=false;
// While this is set (stringify_portable(), below) an expression prints in a syntax that the C++ compiler (with the literals of qtl::literals and lex::literals) AND the parser both read: a number literal as decimal text
// with the suffix _d (`9.8_d`), any other literal as a double-quoted C++ string of its encoded bytes with the suffix _s (`"\141pple"_s`, every byte that is not a printable character as a three-digit octal escape),
// a column as N_column. Default off (DESIGN_NOTES 77).
inline thread_local bool print_portable=false;
inline std::string cpp_escape(std::string_view bytes){
  std::string q="\"";
  for( unsigned char c : bytes ){
    if( c=='"' || c=='\\' ){ q+='\\'; q+=(char)c; }
    else if( c>=0x20 && c<0x7f ){ q+=(char)c; }
    else{ char b[8]; std::snprintf(b,sizeof b,"\\%03o",(unsigned)c); q+=b; }
  }
  return q+"\"";
}
     template<class V=qtl::interval, class V1=/*std::vector<V>*/intvec<lex::scalar>>
class operation{
  public:
  using operand_t=V;
  enum op o=(enum op)-1;
    // ARCH §7 / PHASE2 B1: `cachevalue` keeps its historical name and role --
    // it is the *binding* slot (op::lit ctor value, identifier/symbol
    // resolution written by the Xname/Xlit dispatch macros, hints()'s read
    // of a literal operand). Renaming it was considered (per the plan) but
    // it is read/written at 50+ sites across tree.h/expr.h/store.h/path.h;
    // over the >25-site threshold the plan sets for a mechanical rename, so
    // per the plan's fallback rule the name stays and only new slots are
    // added below: `memo` is the *evaluation-result* cache (distinct role),
    // gated by `constant_subtree` instead of the old ad hoc
    // `!cachevalue || !v.empty()` guard -- see operation::eval() and
    // optree::compute_constant_subtree().
    std::optional<operand_t> mutable cachevalue;
    std::optional<operand_t> mutable memo;
    // Tri-state: nullopt = not yet analyzed. Computed once per node by
    // optree::compute_constant_subtree() (walked from optree::eval()) and
    // then stable for the lifetime of this node object -- see that method
    // for why "unresolved op::name -> not constant, permanently" is a safe
    // (merely conservative) approximation given the tree's copy-on-recurse
    // semantics.
    std::optional<bool> mutable constant_subtree;
    std::optional<std::string> identifier;
    // How a literal was WRITTEN, set by the parser and read only by the lint (qtl/lint.h): the value alone cannot say, because a
    // number and the text with the same bytes are the same literal once parsed. 0 unknown (built by the program, folded, or substituted
    // from SET), 1 written as a number, 2 written in quotes. Evaluation never reads it; copies keep it.
    std::uint8_t written_form=0;
    // For a literal the program built (written_form 0): how to print it when print_natural is set, 0 as bytes, 1 as a number, 2 as a string. Set by
    // lint::natural_text from the context (a literal under + is a number); printing only, evaluation never reads it.
    std::uint8_t print_form=0;
    using symbol_table=std::map<std::string,operand_t>;
    std::optional<symbol_table> sym;
    // F10c: named outside Xsearch/Xmatch's macro bodies below because a
    // bare `std::map<std::string,qtl::nfa>` inside those bodies confuses
    // the preprocessor -- the comma inside `<...>` looks like a macro
    // argument separator to T(n,o,f), which those bodies expand into ("too
    // many arguments provided to function-like macro invocation").
    using nfa_cache_t=std::map<std::string,qtl::nfa>;
    operator operand_t()const{ 
      if( cachevalue ){ return *cachevalue; }
      WARN( qtl::warn() << "warning: control may reach end of non-void function\n"; );
      return operand_t();
    }
  struct ps:public std::string{
    int precedence;
    public:
     ps(const std::string &s,int p):std::string(s),precedence(p){}
     ps(const std::string &s,const operation &o):std::string(s),precedence(optable[o.o].precedence){}
  };
    struct methods{
      operand_t(*eval)(/**/const operation &t,/**/const lazyvec<operand_t>&,const symbol_table &,const /**/V1/**/ /*std::vector<V>*/&);
      ps(*stringify)(const operation &t,const std::vector<ps> &v);
      std::string name;
      int arity;
      int precedence;
      methods(
	      operand_t(*eval)(/**/const operation &t,/**/const lazyvec<operand_t>&,const symbol_table &,const /**/V1/**/ /*std::vector<V>*/&),
              ps(*stringify)(const operation &t,const std::vector<ps> &v),
              const std::string &name,
              int arity,
              int precedence
	      ):eval(eval),stringify(stringify),name(name),arity(arity),precedence(precedence){}
    };
  inline int precedence()const{
    return optable.at(o).precedence;
   }
    operand_t static inline pow(const operand_t a, const operand_t b){
      if constexpr ( std::is_arithmetic_v<operand_t> ){
         return std::pow(a,b);
      }else{
	std::cerr << __PRETTY_FUNCTION__ << " not implemented\n";
	return a;
      }
    }
  operand_t static inline fact(/*const operation &t,*/ const operand_t &a){
    if constexpr ( std::is_arithmetic_v<operand_t> ){
         return std::tgamma(a+1);
      }else{
	std::cerr << __PRETTY_FUNCTION__ << " not implemented\n";
	return a;
      }
  }
  operand_t static inline fact(/*const operation &t,*/ std::vector<operand_t> &v){
    return fact(v[0]);
  }
    //    V operator^(const V&a, const V&b){
    //      return std::pow(a,b);
    //    }
    //    V eval(const std::vector<tree<operation>*>&v)const{

  template<typename... S_>
  operand_t eval(const std::vector<operand_t> &v,const S_&... s_)const{
        // PHASE2 B1 (ARCH §7 / DESIGN_NOTES §35): memoization is gated by
        // the structural `constant_subtree` flag, not the old ad hoc
        // `!cachevalue || !v.empty()` guard (F3's bug lived exactly in this
        // guard being narrowed to `!cachevalue` while Xfunc kept writing
        // unconditionally). `constant_subtree` is set by
        // optree::compute_constant_subtree() before recurse() reaches this
        // node; if it's still unset (nullopt) here -- e.g. operation::eval()
        // reached directly without going through optree::eval() -- treat as
        // "not proven constant" and never memoize, the safe default.
        const bool memoizable = constant_subtree && *constant_subtree;
	if( !(memoizable && memo) ){
	  if( o == op::greater ){
           NOTRACE( std::cout << __PRETTY_FUNCTION__ << '\n'; )
           NOTRACE( std::cout << "optable.at(" << (int)o << ").eval)(" << *this << "," << v << ",s_...)" << 'n'; )
	  }
	  if( auto t=(*optable.at(o).eval)(*this,v,s_...); t.is_null() ){
	     return t;
          }else{
	    NOTRACE( std::cout << "=" << t << '\n'; )
	    if( memoizable ){ memo=t; }
	    NOTRACE( std::cout << __LINE__ << '\n'; )
	    return t;
          }
        }else{
          NOTRACE( std::cout << __PRETTY_FUNCTION__ << '\n'; )
	  NOTRACE( std::cerr << "memo=" << *memo << '\n'; )
          return *memo;
        }
  }

  // Note: ob moved outside class to avoid incomplete type issue in C++17
#if 0
  ob bind(const std::vector<ob>&o,const std::map<std::string,operation>&b){
    if( auto t=(o==op::name&&identifier?b.at(o):b.end())!=b.end() ){
      return {t.second,true};
    }
    bool b=false;
    for( auto x:o ){
      b |= x;
    }
    return {*this,b};
  }
#endif
      //      template< class I=typename  std::vector<V>::const_iterator>
      //      V evalit( I it){
    //     template<class T=const vec<V>&>
    //       V evalit( T v ){
    operand_t evalit( const vec<operand_t> &v ){
      std::vector<operand_t>r;
      for( auto i=0;i<optable.at(o).arity;++i ){
	    r.push_back(v[i]);
      }
	       NOTRACE( std::cout << r << std::endl; );
	     return (optable.at(o).eval)(*this,r);
    }

/**/template<typename Vec=std::vector<operand_t>>
static V nary(const V &v0, V(*f)(const V&,const V&),Vec &v){
    NOTRACE(  std::cerr << __PRETTY_FUNCTION__ << '\n'; )
      V ret=v0;
      bool first=true;
      for( auto x:v ){
	  ret = first?x:f(ret,x);
	  first=false;
      }
      return ret;
}

operand_t  make_interval(const operand_t &a, const operand_t &b){
  return interval(a.l(),b.l());
}

#if 1
#define T(n,o,f) \
  template<typename V0=std::vector<operand_t>/**/, typename V2=std::vector<operand_t>/**/> \
 static inline operand_t eval_ ## n(const operation &t,const V0 &v,const symbol_table &syms={},const V2 /*std::vector<operand_t>*/ &cols={}){ \
 NOTRACE( std::cerr << __PRETTY_FUNCTION__  << std::endl; ) f \
}
#else
  //#define T(n,o,f)			       \
  // template<typename Vec=std::vector<operand_t>>			\
  // static inline operand_t eval_ ## n(const operation &t,const Vec &v,const symbol_table &syms={},const std::vector<operand_t> &cols={}){ \
  //    NOTRACE( std::cerr << __PRETTY_FUNCTION__  << std::endl; ) f	\
  // }
#endif
#if 0
#define X0(n,o)  T(n,o,					      \
  NORACE( std::cout << __PRETTY_FUNCTION__  << std::endl; ); \
		   if( !t.cachevalue ){				      \
		       NOTRACE( std::cerr << "!t.cachevalue" << '\n'; ) \
		     if( op::n==op::name ){    \
		       NOTRACE( std::cerr << "op::n==op::name" <<  t.identifier << '\n'; ) \
		       NOTRACE( std::cerr <<   *t.identifier << '\n'; ) \
                       if( auto p=syms.find(*t.identifier); p!=syms.end() ){ \
    		         NOTRACE( std::cerr << "__LINE__" << '\n'; ) \
    		         NOTRACE( std::cerr << p->second << '\n'; ) \
			 t.cachevalue = p->second;	\
                       }else{ \
                         std::cerr << *t.identifier << " undefined\n";  \
		         t.cachevalue = V(nullptr); \
		       } \
                     }else{						\
		       std::cerr << "don't know how to evaluate op::" << #n << '\n'; \
		       t.cachevalue = V(nullptr); \
		     } \
                   } \
		   NOTRACE( std::cerr << "__LINE__" << '\n'; ) \
                   return *t.cachevalue; \
 )
#endif
#define X1(n,o)  T(n,o, return operation::n((operand_t)(v[0])); )
#define X01(n,o) T(n,o, return std::n<operand_t>()((operand_t)(v[0])); )
#define X2(n,o)  T(n,o, using namespace std; return ((operand_t)(v[0]) o (operand_t)(v[1])); )
#define X02(n,o) T(n,o, NOTRACE( std::cerr << __PRETTY_FUNCTION__  << " X02\n"; ) return n()((operand_t)(v[0]),(operand_t)(v[1])); )
#define X002(n,o)  T(n,o, NOTRACE( std::cerr << __PRETTY_FUNCTION__  << " X002\n"; )  \
  /*return operation::nary((V)n ## _identity,&std::n<operand_t>::operator(),v ); */ \
     V ret=(operand_t)n ## _identity;			\
  bool first=true; \
  for( auto x:v ){ \
    ret = first?x:std::n()(ret,x);		\
    first=false; \
  } \
  return ret; \
)
#define Xlit(n,o)  T(n,o,					      \
  NOTRACE( std::cout << __PRETTY_FUNCTION__ << __LINE__ << std::endl; ); \
		   if( !t.cachevalue ){ \
                         std::cerr << *t.identifier << " undefined\n";  \
			 return V(nullptr); \
                   } \
                   return *t.cachevalue; \
)
#define Xcolumn(n,o)  T(n,o,					      \
  NOTRACE( std::cout << __PRETTY_FUNCTION__ << __LINE__ << std::endl; ); \
  unsigned long c = std::stoul(*t.identifier); \
  if( c < cols.size() ){ \
    return cols[c]; \
  }else{ \
    return  V(nullptr); \
  } \
)
#define Xname(n,o)  T(n,o,					      \
  NOTRACE( std::cout << __PRETTY_FUNCTION__ << __LINE__ << std::endl; ); \
		   if( !t.cachevalue ){ \
		       NOTRACE( std::cerr << "!t.cachevalue" << '\n'; ) \
			 NOTRACE( std::cerr << "t.identifier=" << (bool)t.identifier << '\n'; ) \
			 NOTRACE( std::cerr <<   t << '\n'; ) \
                       if( auto p=syms.find(*t.identifier); p!=syms.end() ){ \
    		         NOTRACE( std::cerr << "find" << '\n'; ) \
			 NOTRACE( std::cerr << "p->second=" << p->second << '\n'; ) \
			 t.cachevalue = p->second;	\
    		         NOTRACE( std::cerr << "*t.cachevalue=" << *t.cachevalue << std::endl; ) \
                       }else{ \
                         std::cerr << *t.identifier << " undefined\n";  \
		         return V(nullptr); \
		       } \
                   } \
		      /**/NOTRACE( std::cerr << "return " << *t.cachevalue << std::endl; ) \
                   return *t.cachevalue; \
 )

    // PHASE2 B1 (ARCH §7): functab entries carry a `pure` flag alongside the
    // callable -- `constant_subtree` (see optree::compute_constant_subtree)
    // only lets a functab call memoize (fold into the "constant subtree"
    // rule) when the function is pure. PRINT has an observable side effect
    // (writes to qtl::cout) every call and must never be memoized away;
    // ABS/NUMERIC_TO_STRING are ordinary pure computations.
    struct functab_entry{
      std::function<operand_t(const std::vector<operand_t>&)> fn;
      bool pure;
      // range_exact: called with a range of values it answers with a range that holds the answer for every value in
      // it (never too narrow), so a comparison of the call may be evaluated over the leaf's ranges to skip leaves.
      // Only functions that never decrease, or whose range version is argued sound, may say so; PRINT, ISNULL and
      // NUMERIC_TO_STRING must not (they answer for the range itself, not for the values in it).
      bool range_exact=false;
    };
// all the digits of a number: plain notation for moderate sizes, else d.ddde±n
static inline std::string decimal_text(const lex::number &x){
  const lex::number::sem d=(lex::number::sem)x;
  const std::string sign=d.s<0?"-":"";
  if( d.is_inf() ){ return sign+"inf"; }
  if( d.m.empty() ){ return "0"; }
  const int digits=(int)d.m.size();
  if( d.e>=0 && d.e<34 ){ // positional, integer part first
    if( d.e+1>=digits ){ return sign+d.m+std::string(d.e+1-digits,'0'); }
    return sign+d.m.substr(0,d.e+1)+"."+d.m.substr(d.e+1);
  }
  if( d.e<0 && d.e>=-7 ){ return sign+"0."+std::string(-d.e-1,'0')+d.m; }
  return sign+d.m.substr(0,1)+(digits>1?"."+d.m.substr(1):"")+"e"+std::to_string(d.e);
}

// for the <cmath> functions below: argument i as a double (false when it is not a single canonical number), and a double result as a number with 15 significant digits (unknown for NaN)
static inline bool cmath_number(const std::vector<operand_t> &v,std::size_t i,double &out){
  if( i>=v.size() || !v[i].is_point() ){ return false; }
  const lex::number n=(lex::number)v[i].l().value();
  if( !lex::is_canonical_number(n) ){ return false; }
  out=(double)n; return !std::isnan(out);
}
static inline operand_t cmath_result(double r){
  if( std::isnan(r) ){ return operand_t(nullptr); }
  if( std::isinf(r) ){ return operand_t(lex::scalar(lex::number(r))); }
  char b[40]; std::snprintf(b,sizeof b,"%.15g",r);
  return operand_t(lex::scalar(lex::number(std::string(b))));
}

// A monotone cmath function over a RANGE of numbers (DESIGN_NOTES 76b). Over a domain where the function never decreases or never increases, its values on [lo,hi] lie between f(lo) and f(hi). A C library is
// not guaranteed monotone in the last digit, and the answer is rounded to 15 digits, so each end of the answer is moved outward by ONE unit in its 15th significant digit: that is at least 5 times a double's
// spacing, so it covers the library's error, a last-digit non-monotonicity and the rounding. An end that is the overflow code is left as it is. Anything that is not a bounded range of numbers inside the domain
// (an unbounded end, a wrapped range, text, a domain edge crossed) is the universal range: never too narrow.
static inline lex::number cmath_step(double r,int dir){        // the 15-digit decimal of r, moved dir (+1 or -1) units in the 15th digit
  char b[48]; std::snprintf(b,sizeof b,"%.14e",r);              // d.dddddddddddddde+XX
  const char *e=std::strchr(b,'e'); const int ex=std::atoi(e+1);
  long long d=0; for( const char *c=b; c<e; ++c ){ if( *c>='0' && *c<='9' ){ d=d*10+(*c-'0'); } }
  if( r<0 ){ d=-d; }
  d+=dir;
  return lex::number(std::to_string(d)+"e"+std::to_string(ex-14));
}
// the range between two numbers, each end closed or open as the input's end it comes from was (an open end stays open: the answer's end is already strictly outside the true value, by the widening)
static inline operand_t cmath_bounded(const lex::number &L,bool lower_closed,const lex::number &U,bool upper_closed){
  return operand_t(lex::scalar(L),lower_closed?qtl::infi:qtl::supre,lex::scalar(U),upper_closed?qtl::supre:qtl::infi);
}
// The exact double bounds of a decimal: the largest double at or below it and the smallest at or above it (strtod under the directed rounding modes; the same double, twice, when the decimal IS a double, as 1e20 is).
// The function is evaluated at these, so the answer bounds the answer at the decimal itself with nothing added for the conversion (DESIGN_NOTES 76b).
static inline void cmath_bounds(const lex::number &n,double &down,double &up){
  const std::string t=decimal_text(n); const int was=std::fegetround();
  std::fesetround(FE_DOWNWARD); down=std::strtod(t.c_str(),nullptr);
  std::fesetround(FE_UPWARD);   up=std::strtod(t.c_str(),nullptr);
  std::fesetround(was);
}
template<class F,class D> static inline operand_t cmath_range(const operand_t &x,F f,D ok){
  if( x.is_null() ){ return x; }
  if( x.is_inf_point() || x.is_universal() || x.unbounded() || x.bipole() ){ return operand_t(); }
  const lex::number nl=(lex::number)x.l().value(), nu=(lex::number)x.u().value();
  if( !lex::is_canonical_number(nl) || !lex::is_canonical_number(nu) ){ return operand_t(); }
  const double lo0=(double)nl, hi0=(double)nu;
  if( std::isnan(lo0) || std::isnan(hi0) || !ok(lo0) || !ok(hi0) ){ return operand_t(); }
  // The ends are decimals and the function is evaluated at a double, which can be half a double away: for a large argument or a steep function that is many digits of the answer (TAN(10000000000.1) is wrong
  // from the 7th digit, EXP(700.1) from the 14th), far more than the unit below. So the lower end is the largest double at or below its decimal and the upper end the smallest at or above (cmath_bounds): the
  // function is monotone, so the answer there bounds the answer at the decimal, and an end that is a double (1e20) gets nothing added. At the edge of the domain the end falls back to the nearest double.
  double lo, hi, dummy; cmath_bounds(nl,lo,dummy); cmath_bounds(nu,dummy,hi);
  if( !ok(lo) ){ lo=lo0; } if( !ok(hi) ){ hi=hi0; }
  const double a=f(lo), b=f(hi);
  if( std::isnan(a) || std::isnan(b) ){ return operand_t(); }
  const double lower=a<b?a:b, upper=a<b?b:a;
  const lex::number L = std::isinf(lower) ? lex::number(lower) : cmath_step(lower,-1);
  const lex::number U = std::isinf(upper) ? lex::number(upper) : cmath_step(upper,+1);
  const bool lc=(int)x.l().ma()<0, uc=(int)x.u().ma()>0;      // closed lower / upper end of the input
  if( a==b ){ return cmath_bounded(L,true,U,true); }
  return a<b ? cmath_bounded(L,lc,U,uc) : cmath_bounded(L,uc,U,lc);   // a decreasing function (ACOS) turns the ends over
}

// TAN over a range: it rises between its poles (at pi/2 + k*pi) and is +-infinity at each. Over the exact double bounds of the decimals (cmath_bounds), the answer is [tan lo, tan hi], each end moved outward one unit
// in the 15th digit (cmath_step); when a pole lies between the ends that interval has its lower end above its upper end, which IS the range that wraps through the projective infinity (from tan lo up through infinity
// and on from minus infinity to tan hi). No branch needs to be found: with the ends less than pi apart there is at most one pole between them, tan lo is then above tan hi exactly when there is one, and tan is accurate
// relative to its value even beside a pole. What is needed is that the ends are less than pi apart by a margin (1e-6): closer to pi than that, tan lo and tan hi differ by less than the widening could hide and the two
// ends of a wrapped answer could overlap into an ordinary range, so the answer is universal, as it is for a range of pi or more, an unbounded or non-number range. Far from zero it is as narrow as the doubles allow:
// beyond 2^54 the spacing of doubles is over pi, so any range with two different decimals is universal, and one that is a single double is a point, answered as a point.
static inline operand_t cmath_range_tan(const operand_t &x){
  if( x.is_null() ){ return x; }
  if( x.is_inf_point() || x.is_universal() || x.unbounded() || x.bipole() ){ return operand_t(); }
  const lex::number nl=(lex::number)x.l().value(), nu=(lex::number)x.u().value();
  if( !lex::is_canonical_number(nl) || !lex::is_canonical_number(nu) ){ return operand_t(); }
  double lo, hi, dummy; cmath_bounds(nl,lo,dummy); cmath_bounds(nu,dummy,hi);   // exact double bounds of the decimals (see cmath_range)
  if( std::isnan(lo) || std::isnan(hi) || std::isinf(lo) || std::isinf(hi) || hi<lo || hi-lo > 3.14159 ){ return operand_t(); }
  const double a=std::tan(lo), b=std::tan(hi);
  if( std::isnan(a) || std::isnan(b) ){ return operand_t(); }
  const lex::number L=cmath_step(a,-1), U=cmath_step(b,+1);
  return cmath_bounded(L,(int)x.l().ma()<0,U,(int)x.u().ma()>0);
}

// A POINT argument (DESIGN_NOTES 76c). A computed float is an implied range: the answer is a point only where it is exact (SQRT(4) = 2, EXP(0) = 1, LOG10(1000) = 3), which is checked at 50 digits against the decimal
// itself (and only when the 15-digit answer has 12 or fewer significant digits: a transcendental value almost never looks that short). Every other answer is the range of what the function can be over the decimal's
// own double bounds, widened one unit in the 15th digit, closed at both ends. So TAN(x) = 5 is false for nearly every decimal and unknown only where 5 lies in that range, near 1.3734008 + n*pi.
using cmath_big = boost::multiprecision::number<boost::multiprecision::cpp_dec_float<50>>;
static inline int cmath_significant_digits(const char *b){   // significant digits of a %.15g text, trailing zeros not counted
  std::string d; for( const char *c=b; *c && *c!='e'; ++c ){ if( *c>='0' && *c<='9' ){ d+=*c; } }
  std::size_t f=0; while( f<d.size() && d[f]=='0' ){ ++f; }
  std::size_t e=d.size(); while( e>f && d[e-1]=='0' ){ --e; }
  return (int)(e-f);
}
// the range over the decimal's double cell of a function that need not be monotone (the cell is one double wide, so the hull of the answers at its two ends and at the nearest double holds the answer over it)
template<class F,class D> static inline operand_t cmath_hull(const lex::number &n,double a,double r,F f,D ok){
  double lo, hi, dummy; cmath_bounds(n,lo,dummy); cmath_bounds(n,dummy,hi);
  double lower=r, upper=r;
  for( double z : {lo,hi} ){ if( !ok(z) ){ continue; } const double y=f(z); if( std::isnan(y) ){ continue; } lower=std::min(lower,y); upper=std::max(upper,y); }
  (void)a;
  const lex::number L = std::isinf(lower) ? lex::number(lower) : cmath_step(lower,-1);
  const lex::number U = std::isinf(upper) ? lex::number(upper) : cmath_step(upper,+1);
  return cmath_bounded(L,true,U,true);
}
// the answer for a point argument: exact as a point, else as a range (by `inexact`, which is the range answer for a monotone function and the hull for the others)
template<class F,class D,class M,class R> static inline operand_t cmath_point(const std::vector<operand_t> &v,F f,D ok,M mpf,R inexact){
  double a; if( !cmath_number(v,0,a) || !ok(a) ){ return operand_t(nullptr); }
  const double r=f(a); if( std::isnan(r) ){ return operand_t(nullptr); }
  if( std::isinf(r) ){ return cmath_result(r); }
  char b[40]; std::snprintf(b,sizeof b,"%.15g",r);
  if( cmath_significant_digits(b)<=12 ){
    const cmath_big truth=mpf(cmath_big(decimal_text((lex::number)v[0].l().value()))), shown(b);
    const cmath_big gap=boost::multiprecision::abs(truth-shown);
    if( shown==0 ? gap<cmath_big("1e-40") : gap<boost::multiprecision::abs(shown)*cmath_big("1e-40") ){ return cmath_result(r); }
  }
  return inexact(a,r);
}

inline static const std::map<std::string,functab_entry>functab={
       {"ABS",{[](const std::vector<operand_t> &v){
          if( v.size()==0 ){
	    return operand_t();
          }
	  return operand_t::absolute(v[0]);
	 }, /*pure=*/true, /*range_exact=*/true}},
       {"FLOOR",{[](const std::vector<operand_t> &v){
          if( v.size()!=1 ){ return operand_t(); }
          return operand_t::rounded(v[0],lex::to_integer::floor);
	 }, /*pure=*/true, /*range_exact=*/true}},
       {"CEIL",{[](const std::vector<operand_t> &v){
          if( v.size()!=1 ){ return operand_t(); }
          return operand_t::rounded(v[0],lex::to_integer::ceil);
	 }, /*pure=*/true, /*range_exact=*/true}},
       {"TRUNC",{[](const std::vector<operand_t> &v){
          if( v.size()!=1 ){ return operand_t(); }
          return operand_t::rounded(v[0],lex::to_integer::trunc);
	 }, /*pure=*/true, /*range_exact=*/true}},
       {"ROUND",{[](const std::vector<operand_t> &v){
          if( v.size()!=1 ){ return operand_t(); }
          return operand_t::rounded(v[0],lex::to_integer::round);
	 }, /*pure=*/true, /*range_exact=*/true}},
       // ISNULL(x): T when x is unknown (a missing column, a null interval), else F. A range is not unknown.
       {"ISNULL",{[](const std::vector<operand_t> &v){
          if( v.size()!=1 ){ return operand_t(); }
          return operand_t(v[0].is_null() ? kleen::T : kleen::F);
	 }, /*pure=*/true}},
       // IS_VALID_NUMBER(x): T when x is a valid number: bytes that are a number's encoding (lex::is_canonical_number), the two overflow codes and the computed infinity included; F for anything else, which is text, bytes
       // that merely sort among the numbers (the byte string 03adfefefcff lies between -1e10 and -1e5 and is not a number), and an unknown (null is not a number, and the function never answers unknown for it, as
       // ISNULL does not). A range is unknown: it may hold both kinds. Arithmetic on a value that is not a valid number is the range between the numbers it lies between (interval.h, DESIGN_NOTES 77), so a column
       // that holds both can be split with this: `IS_VALID_NUMBER(col) AND col*2 > 5` reads numbers only, `NOT IS_VALID_NUMBER(col)` the rest. Not range_exact.
       {"IS_VALID_NUMBER",{[](const std::vector<operand_t> &v){
          if( v.size()!=1 ){ return operand_t(); }
          if( v[0].is_null() ){ return operand_t(kleen::F); }
          if( v[0].is_inf_point() ){ return operand_t(kleen::T); }
          if( !v[0].is_point() ){ return operand_t(kleen::U); }
          return operand_t(lex::is_canonical_number((lex::number)v[0].l().value()) ? kleen::T : kleen::F);
	 }, /*pure=*/true}},
       // STRING_TO_NUMBER(s): the number written in the string s, or unknown when s is not a plain decimal number
       // (optional sign, digits with an optional point, optional exponent; no spaces, no inf, nothing else) or does not
       // fit the number type. A range of strings is unknown. Not range_exact: string order is not number order.
       {"STRING_TO_NUMBER",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.size()!=1 || !v[0].is_point() ){ return operand_t(nullptr); }
          const std::string t=(std::string)(lex::string)v[0].l().value();
          std::size_t i=0; const std::size_t n=t.size();
          if( i<n && (t[i]=='-'||t[i]=='+') ){ ++i; }
          std::size_t digits=0;
          while( i<n && std::isdigit((unsigned char)t[i]) ){ ++i; ++digits; }
          if( i<n && t[i]=='.' ){ ++i; while( i<n && std::isdigit((unsigned char)t[i]) ){ ++i; ++digits; } }
          if( digits==0 || n>6600 ){ return operand_t(nullptr); }
          if( i<n && (t[i]=='e'||t[i]=='E') ){
            ++i; if( i<n && (t[i]=='-'||t[i]=='+') ){ ++i; }
            std::size_t ed=0; while( i<n && std::isdigit((unsigned char)t[i]) ){ ++i; ++ed; }
            if( ed==0 || ed>6 ){ return operand_t(nullptr); }
          }
          if( i!=n ){ return operand_t(nullptr); }
          const lex::number::sem d(t);
          if( !d.fits() ){ return operand_t(nullptr); }
          return operand_t(lex::scalar(lex::number(d)));
       }, /*pure=*/true}},
       // Dates are ISO 8601 strings (qtl/date.h). DATE(s): the canonical form of the date or datetime in s (UTC, order-preserving),
       // or unknown when s is not one. DATE_TO_DAYS(d): days since 1970-01-01 of d's date part (a number), unknown if d is not a
       // date. DAYS_TO_DATE(n): the date n days after 1970-01-01 as 'YYYY-MM-DD', unknown outside years 0000..9999 or when n is
       // not a whole number. Date arithmetic is then DAYS_TO_DATE(DATE_TO_DAYS(d) + 30). Not range_exact (a non-canonical input is
       // not in order with its output); a comparison against a constant DATE(...) prunes through string order as it is.
       {"DATE",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.size()!=1 || !v[0].is_point() ){ return operand_t(nullptr); }
          const auto c=qtl::date::canonical_date((std::string)(lex::string)v[0].l().value());
          return c ? operand_t(std::string(*c)) : operand_t(nullptr);
       }, /*pure=*/true}},
       {"DATE_TO_DAYS",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.size()!=1 || !v[0].is_point() ){ return operand_t(nullptr); }
          const auto d=qtl::date::day_number((std::string)(lex::string)v[0].l().value());
          return d ? operand_t(lex::scalar(lex::number((double)*d))) : operand_t(nullptr);
       }, /*pure=*/true}},
       {"DAYS_TO_DATE",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.size()!=1 || !v[0].is_point() ){ return operand_t(nullptr); }
          const lex::number n=(lex::number)v[0].l().value();
          if( !lex::is_canonical_number(n) ){ return operand_t(nullptr); }
          const double x=(double)n;
          if( !(x>=-800000 && x<=3000000) || x!=std::floor(x) ){ return operand_t(nullptr); }
          const auto t=qtl::date::date_text((std::int64_t)x);
          return t ? operand_t(std::string(*t)) : operand_t(nullptr);
       }, /*pure=*/true}},
       // POWER(x, y): x to the power y, by double arithmetic like every other arithmetic here (about 16 digits; a result beyond
       // about 1e308 is the overflow code). Unknown when an argument is not a single number, and for a negative base with an
       // exponent that is not a whole number (the result is not real). 0^0 is 1; 0 to a negative power is the projective
       // infinity (as 1/0 is). Not range_exact: the function is not monotone in either argument over all of its domain.
       {"POWER",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.size()!=2 || !v[0].is_point() || !v[1].is_point() ){ return operand_t(nullptr); }
          const lex::number na=(lex::number)v[0].l().value(), nb=(lex::number)v[1].l().value();
          if( !lex::is_canonical_number(na) || !lex::is_canonical_number(nb) ){ return operand_t(nullptr); }
          const double a=(double)na, b=(double)nb;
          if( std::isnan(a) || std::isnan(b) ){ return operand_t(nullptr); }
          if( a==0 && b<0 ){ return operand_t::infinity(); }
          if( a<0 && b!=std::floor(b) ){ return operand_t(nullptr); }
          const double r = (a==0 && b==0) ? 1.0 : std::pow(a,b);
          if( std::isnan(r) ){ return operand_t(nullptr); }
          return operand_t(lex::scalar(lex::number(r)));
       }, /*pure=*/true}},
       // The <cmath> functions (2027-01-01; DESIGN_NOTES 76). Each takes plain numbers, computes in double arithmetic and gives the answer to 15 significant digits, as a decimal (so SQRT(4) is 2 and EXP(0) is 1 and
       // no stray digits of the binary value appear; 15 digits is also what differs least between C libraries). Unknown when an argument is not a single number or the function has no real value there (SQRT of a negative,
       // LN of zero or less, ASIN outside -1..1, ...). A result beyond about 1e308 is the overflow code, as for POWER. Angles are in radians. SIN COS TAN COSH (not monotone over the domain), LOG ATAN2 HYPOT PI are not range_exact: a comparison reads the leaves it cannot rule out (as POWER does).
       // The twelve that are monotone over all their domain (CMATH1M) ARE range_exact: a range gives the range between the answers at its ends, widened one unit in the 15th digit (cmath_range, DESIGN_NOTES 76b).
       // SQRT CBRT EXP EXPM1 LN LOG10 LOG2 SIN COS TAN ASIN ACOS ATAN SINH COSH TANH (one argument); LOG(base, x) ATAN2(y, x) HYPOT(x, y) (two); PI() (none).
#define CMATH1(NAME,OK,CALL,MCALL) {#NAME,{[](const std::vector<operand_t> &v)->operand_t{ if( v.size()!=1 ){ return operand_t(nullptr); } auto f=[](double a){ return (double)(CALL); }; auto ok=[](double a){ return (bool)(OK); }; \
  return cmath_point(v,f,ok,[](const cmath_big &m){ return cmath_big(MCALL); },[&](double a,double r){ return cmath_hull((lex::number)v[0].l().value(),a,r,f,ok); }); }, /*pure=*/true}},
// the same, for a function that is monotone over all of its domain (OK): range_exact, by cmath_range above; a point that is not exact is the range over its double bounds
#define CMATH1M(NAME,OK,CALL,MCALL) {#NAME,{[](const std::vector<operand_t> &v)->operand_t{ if( v.size()!=1 ){ return operand_t(nullptr); } auto f=[](double a){ return (double)(CALL); }; auto ok=[](double a){ return (bool)(OK); }; \
  if( !v[0].is_point() ){ return cmath_range(v[0],f,ok); } \
  return cmath_point(v,f,ok,[](const cmath_big &m){ return cmath_big(MCALL); },[&](double,double){ return cmath_range(v[0],f,ok); }); }, /*pure=*/true, /*range_exact=*/true}},
       CMATH1M(SQRT, a>=0, std::sqrt(a), boost::multiprecision::sqrt(m))
       CMATH1M(CBRT, true, std::cbrt(a), (m<0 ? cmath_big(-boost::multiprecision::pow(cmath_big(-m),cmath_big(1)/3)) : cmath_big(boost::multiprecision::pow(m,cmath_big(1)/3))))
       CMATH1M(EXP, true, std::exp(a), boost::multiprecision::exp(m))
       CMATH1M(EXPM1, true, std::expm1(a), boost::multiprecision::exp(m)-1)
       CMATH1M(LN, a>0, std::log(a), boost::multiprecision::log(m))
       CMATH1M(LOG10, a>0, std::log10(a), boost::multiprecision::log10(m))
       CMATH1M(LOG2, a>0, std::log2(a), boost::multiprecision::log(m)/boost::multiprecision::log(cmath_big(2)))
       CMATH1(SIN, true, std::sin(a), boost::multiprecision::sin(m))
       CMATH1(COS, true, std::cos(a), boost::multiprecision::cos(m))
       {"TAN",{[](const std::vector<operand_t> &v)->operand_t{ if( v.size()!=1 ){ return operand_t(nullptr); } if( !v[0].is_point() ){ return cmath_range_tan(v[0]); }
          return cmath_point(v,[](double a){ return std::tan(a); },[](double){ return true; },[](const cmath_big &m){ return boost::multiprecision::tan(m); },[&](double,double){ return cmath_range_tan(v[0]); }); }, /*pure=*/true, /*range_exact=*/true}},
       CMATH1M(ASIN, a>=-1 && a<=1, std::asin(a), boost::multiprecision::asin(m))
       CMATH1M(ACOS, a>=-1 && a<=1, std::acos(a), boost::multiprecision::acos(m))
       CMATH1M(ATAN, true, std::atan(a), boost::multiprecision::atan(m))
       CMATH1M(SINH, true, std::sinh(a), boost::multiprecision::sinh(m))
       CMATH1(COSH, true, std::cosh(a), boost::multiprecision::cosh(m))
       CMATH1M(TANH, true, std::tanh(a), boost::multiprecision::tanh(m))
#undef CMATH1
       {"LOG",{[](const std::vector<operand_t> &v)->operand_t{ double b, x; if( v.size()!=2 || !cmath_number(v,0,b) || !cmath_number(v,1,x) || !(b>0) || b==1 || !(x>0) ){ return operand_t(nullptr); } return cmath_result(std::log(x)/std::log(b)); }, /*pure=*/true}},
       {"ATAN2",{[](const std::vector<operand_t> &v)->operand_t{ double y, x; if( v.size()!=2 || !cmath_number(v,0,y) || !cmath_number(v,1,x) ){ return operand_t(nullptr); } return cmath_result(std::atan2(y,x)); }, /*pure=*/true}},
       {"HYPOT",{[](const std::vector<operand_t> &v)->operand_t{ double x, y; if( v.size()!=2 || !cmath_number(v,0,x) || !cmath_number(v,1,y) ){ return operand_t(nullptr); } return cmath_result(std::hypot(x,y)); }, /*pure=*/true}},
       {"PI",{[](const std::vector<operand_t> &v)->operand_t{ if( v.size()!=0 ){ return operand_t(nullptr); } return operand_t(lex::scalar(cmath_step(3.14159265358979323846,-1)),qtl::infi,lex::scalar(cmath_step(3.14159265358979323846,+1)),qtl::supre); }, /*pure=*/true}},
       // PACK(a, b, ...): one value holding the components in order. It is a string scalar whose content is lex::vector<lex::scalar>'s
       // own framing (each component's encoding and its terminator), so it sorts like the components compared one after another (a
       // shorter pack first when it is a prefix), equality is equality of the components, and it needs no new value kind. Costs one
       // byte per component more than the same components as columns (DESIGN_NOTES §50, §51). At least one component; a component
       // that is unknown, or the computed infinity (which would be packed as the empty value), makes the pack unknown. A range
       // argument answers the universal range, which holds every pack (comparisons over columns never reach it: to_range_form
       // replaces a call that is not range_exact by U). UNPACK(p, i): the i-th component (1 is the first), unknown when p is not
       // the exact encoding of a pack (decoded and re-encoded bytes differ, which also rejects trailing bytes) or i is not a whole
       // number in 1..the number of components. A range argument is the universal range. Neither is range_exact.
       {"PACK",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.empty() ){ return operand_t(nullptr); }
          std::vector<lex::scalar> parts; parts.reserve(v.size());
          bool range=false;
          for( auto const &x : v ){
            if( x.is_null() || x.is_inf_point() ){ return operand_t(nullptr); }
            if( !x.is_point() ){ range=true; continue; }
            parts.push_back(x.l().value());
          }
          if( range ){ return operand_t(); }
          lex::vector<lex::scalar> framed(parts);
          return operand_t(lex::scalar(std::string(framed.view_())));
       }, /*pure=*/true}},
       {"UNPACK",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.size()!=2 ){ return operand_t(nullptr); }
          if( v[0].is_null() || v[1].is_null() ){ return operand_t(nullptr); }
          if( !v[0].is_point() || !v[1].is_point() ){ return operand_t(); }
          const lex::number ni=(lex::number)v[1].l().value();
          if( !lex::is_canonical_number(ni) ){ return operand_t(nullptr); }
          const double di=(double)ni;
          if( !(di>=1 && di<=1e9) || di!=std::floor(di) ){ return operand_t(nullptr); }
          try{
            const std::string content=(std::string)(lex::string)v[0].l().value();
            auto read=lex::vector<lex::scalar>(lex::raw(content));
            std::vector<lex::scalar> parts;
            for( auto it=read.begin(); it!=read.end(); ++it ){ parts.push_back(lex::scalar(lex::string(*it))); }   // copies the bytes
            lex::vector<lex::scalar> again(parts);
            if( std::string(again.view_())!=content ){ return operand_t(nullptr); }
            const std::size_t i=(std::size_t)di;
            if( i>parts.size() ){ return operand_t(nullptr); }
            return operand_t(parts[i-1]);
          }catch( ... ){ return operand_t(nullptr); }
       }, /*pure=*/true}},
       // COUNT(x), COUNT(): the aggregate COUNT of ONE row: 1 when x is not unknown (always, for COUNT()), else 0. The SQL layer folds the
       // per-row values of an aggregate in a select list by summing them (sql.h is_aggregate); used elsewhere it is just that indicator.
       {"COUNT",{[](const std::vector<operand_t> &v)->operand_t{
          return operand_t(lex::scalar(lex::number((double)((v.empty() || !v[0].is_null()) ? 1 : 0))));
       }, /*pure=*/true}},
       // SUM(x), AVG(x): the aggregates' per-row value: x when it is a single number, else unknown (a missing column, a string, a value
       // that is not the canonical encoding of a number: strings carry no tag, so a one-character string such as 'a' IS a number by its
       // bytes, and is added as one). The SQL layer adds the values that are not unknown and counts them; SUM is the sum (0 of nothing),
       // AVG the sum divided by the number of values added, by the engine's own division, so AVG of nothing is 0/0, the universal range.
       // A range argument is the universal range. Not range_exact.
       {"SUM",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.size()!=1 || v[0].is_null() ){ return operand_t(nullptr); }
          if( !v[0].is_point() ){ return operand_t(); }
          if( !lex::is_canonical_number((lex::number)v[0].l().value()) ){ return operand_t(nullptr); }
          return v[0];
       }, /*pure=*/true}},
       {"AVG",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.size()!=1 || v[0].is_null() ){ return operand_t(nullptr); }
          if( !v[0].is_point() ){ return operand_t(); }
          if( !lex::is_canonical_number((lex::number)v[0].l().value()) ){ return operand_t(nullptr); }
          return v[0];
       }, /*pure=*/true}},
       // MIN(x), MAX(x): the aggregates' per-row value: x itself when it is a single value (any value: the smallest and the largest are
       // found by the order of the encoded bytes, which is the engine's order and needs no reading of numbers or strings), else unknown
       // (a missing column, the computed infinity, which is not a value to compare). A range argument is the universal range. The SQL layer
       // keeps the smallest or largest and answers the projective infinity when there was none (DESIGN_NOTES section 56). Not range_exact.
       {"MIN",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.size()!=1 || v[0].is_null() || v[0].is_inf_point() ){ return operand_t(nullptr); }
          if( !v[0].is_point() ){ return operand_t(); }
          return v[0];
       }, /*pure=*/true}},
       {"MAX",{[](const std::vector<operand_t> &v)->operand_t{
          if( v.size()!=1 || v[0].is_null() || v[0].is_inf_point() ){ return operand_t(nullptr); }
          if( !v[0].is_point() ){ return operand_t(); }
          return v[0];
       }, /*pure=*/true}},
       {"NUMERIC_TO_STRING",{[](const std::vector<operand_t> &v){
          std::stringstream s;
	  int i=0;
	  for( auto x:v ){
	    if( i++ ){ s << ", "; }
	    if( x.is_point() ){
              s << decimal_text(x.l().value());
            }else{
	      if( !x.l().is_inf()||x.u().is_inf() ){
		s << decimal_text(x.l().value()) << ((lim)x.l().ma()==infi?" <=":" <");
              }
  	      s << " x::x ";
	      if( !x.u().is_inf()||x.l().is_inf() ){
                s <<  ((lim)x.u().ma()==infi?"< ":"<= ") << decimal_text(x.u().value());
	      }
	    }
	  }
          return operand_t(std::string(s.str()));
       }, /*pure=*/true}},
       {"PRINT",{[](const std::vector<operand_t> &v){
	   int i=0;
	   auto sep="";
	   qtl::cout << "{ ";
	   for( auto x:v ){
	     qtl::cout << sep;
	     qtl::cout << x;
	     sep = ", ";
	   }
	   qtl::cout << "}\n";
	   return kleen::T;
	}, /*pure=*/false}},
       // PHASE2 B1 §43 test hook: pure (no observable side effect other than
       // the counter, which is test-only instrumentation, not program state)
       // -- so a nullary call, or a call whose args are themselves all
       // constant, is a constant_subtree and memoizes; a call with a
       // non-constant (e.g. column) arg does not. See store.h §43.
       {"COUNT_CALLS",{[](const std::vector<operand_t> &v)->operand_t{
          ++qtl::count_calls_counter;
          return v.empty() ? operand_t(0) : v[0];
       }, /*pure=*/true}},
};

// PHASE2 B1: Xfunc no longer does its own cachevalue-keyed caching (that
// was F3's bug -- see operation::eval() above). Memoization for constant
// (pure-function-of-constant-args) calls now happens once, uniformly, in
// operation::eval() via `memo`/`constant_subtree`; Xfunc just looks up and
// calls the function every time it is actually invoked.
#define Xfunc(n,o) T(n,o,					      \
                       if( auto p=functab.find(*t.identifier); p!=functab.end() ){ \
			 return (p->second.fn)(v); \
                       }else{ \
                         std::cerr << "unknown function " << *t.identifier << "()\n";  \
		         return V(nullptr); \
		       } \
 )
 
#define Xpreop(n,o)  T(n,o, if( v[0].is_null() ) return v[0]; return o(operand_t)(v[0]); )
// logical_not: in the kleen domain, like Xlogical
#define Xlnot(n,o)  T(n,o, if( v[0].is_null() ) return v[0]; return V(!(qtl::kleen)(operand_t)v[0]); )
#define Xin2(n,o)  T(n,o, return ((operand_t)(v[0]) o (operand_t)(v[1])); )
// F10c: Xsearch/Xmatch previously called qtl::regex_to_nfa(pat_) -- a fresh
// parse + Thompson-construction -- on every single row/vertex evaluation.
// Each macro keeps a function-local static cache keyed by pattern string,
// so a given pattern is compiled once and reused for the rest of the query
// (and across queries, for the process lifetime). Not thread-safe -- this
// engine is single-threaded (see CODEBASE_GUIDE.md) -- a concurrent caller
// would race on the map insert; note this if the engine is ever threaded.
#define Xsearch(n,o) T(n,o, \
  if( v[0].is_null() || v[1].is_null() ) return V(nullptr); \
  if( !v[0].is_point() || !v[1].is_point() ) return V(nullptr); \
  std::string s_   = (std::string)v[0].l().value(); \
  std::string pat_ = (std::string)v[1].l().value(); \
  try { \
    static nfa_cache_t nfa_cache_; \
    auto c_ = nfa_cache_.find(pat_); \
    if( c_ == nfa_cache_.end() ){ c_ = nfa_cache_.emplace(pat_, qtl::regex_to_nfa(pat_)).first; } \
    return V(qtl::nfa_search(c_->second, s_) ? kleen::T : kleen::F); \
  } catch(...) { return V(nullptr); } \
)
#define Xmatch(n,o) T(n,o, \
  if( v[0].is_null() || v[1].is_null() ) return V(nullptr); \
  if( !v[1].is_point() ) return V(nullptr); \
  std::string pat_ = (std::string)v[1].l().value(); \
  static nfa_cache_t nfa_cache_; \
  const qtl::nfa *cn_ = nullptr; \
  try { \
    auto c_ = nfa_cache_.find(pat_); \
    if( c_ == nfa_cache_.end() ){ c_ = nfa_cache_.emplace(pat_, qtl::regex_to_nfa(pat_)).first; } \
    cn_ = &c_->second; \
  } catch(...) { return V(nullptr); } \
  if( !v[0].is_point() ) { \
    try { \
      std::string lo_ = v[0].l().is_inf() ? "" : (std::string)v[0].l().value(); \
      std::string hi_ = v[0].u().is_inf() ? "" : (std::string)v[0].u().value(); \
      /* ±ε boundary encoding: closed [a = a-ε (ma<0); closed b] = b+ε (ma>0) */ \
      bool locl_ = v[0].l().is_inf() || (int)v[0].l().ma() < 0; \
      bool hicl_ = !v[0].u().is_inf() && (int)v[0].u().ma() > 0; \
      return V(qtl::nfa_intersects_interval(*cn_, lo_, hi_, locl_, hicl_) \
               ? kleen::U : kleen::F); \
    } catch(...) { return V(nullptr); } \
  } \
  std::string s_   = (std::string)v[0].l().value(); \
  try { \
    return V(qtl::nfa_match(*cn_, s_) ? kleen::T : kleen::F); \
  } catch(...) { return V(nullptr); } \
)
#define Xright2(n,o)  Xin2(n,o)
#define Xleft_(n,o)  T(n,o, NOTRACE( std::cerr << __PRETTY_FUNCTION__  <<'\n'; )  \
  if( v.size()==0 ){ \
    return operand_t(n ## _identity);		\
  } \
  for( auto x:v ){ if( ((operand_t)x).is_null() ) return (operand_t)x; } /* null in, null out */ \
  V ret=v[0]; \
  bool first=true; \
  for( auto x:v ){ \
    if( first ){ \
      first=false; \
    }else{ \
      ret = (operand_t)std::n<V>()(ret,x);		\
    } \
  } \
  return ret; \
)
// Xlogical: logical_and / logical_or evaluated in the kleen domain.
// The interval operator&&/|| are SET ops (intersection/union), and
// std::logical_and<V> returns bool via operator bool (U counts as true) —
// both collapse three-valued truth, so conjunction predicates always
// evaluated U and matched nothing.  kleen's &&/|| (bool.h) preserve it.
#define Xlogical(n,o) T(n,o, \
  if( v.size()==0 ){ \
    return operand_t(n ## _identity);		\
  } \
  qtl::kleen k_=(qtl::kleen)(operand_t)v[0]; \
  bool first_=true; \
  for( auto x:v ){ \
    if( first_ ){ \
      first_=false; \
    }else{ \
      k_ = k_ o (qtl::kleen)(operand_t)x; \
    } \
  } \
  return V(k_); \
)

#define Xinterval(n,o) T(n,o, return interval(((operand_t)(v[0])).l(), ((operand_t)(v[1])).l() ); )

#define X(n,a,o,f,p,c) X ## f(n,o)
#if 0
template<typename Vec=std::vector<operand_t>> static inline operand_t eval_multiplies(const operation &t,const Vec &v){
  V ret=(operand_t)multiplies_identity; 
    bool first=true;
    for( auto x:v ){
      ret = first?x:std::multiplies()(ret,x);
      first=false; 
    } 
    return ret;
}
#else
    OP_TABLE
#endif
#undef T
#undef X
#undef X0
#undef X01
#undef X1
#undef X02
#undef X002
#undef X2

 static inline std::string str_lit(const operation &t,const std::string& s,const std::vector<std::string>&v={},int precedence=0){
#if 0
  std::strstream ss;
  ss << *t.cachevalue;
  std::string d(ss.str(),ss.pcount());
  ss.freeze(false);
  //~ss;
  ss.operator~();
#else
 std::stringstream ss;
  ss << *t.cachevalue;
  std::string d(ss.str());
  //  ss.freeze(false);
  //~ss;
//  ss.operator~();
  ss.imbue(std::locale());
//  ~ss();
#endif
  return d;
}
static inline std::string str_column(const operation &t,const std::string& s,const std::vector<std::string>&v={},int precedence=0){
  //  return s + "(" + *t.identifier + ")" ;
  return *t.identifier + "_" + s ;
}
static inline std::string str_name(const operation &t,const std::string& s,const std::vector<std::string>&v={},int precedence=0){
  NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
      return  *t.identifier;
}

static inline std::string str_pre(const operation &t,const std::string& s,const std::vector<std::string>&v={},int precedence=0){
  return s + " " +  par(t.precedence(),v[0]);
}
static inline std::string str_post(const operation &t,const std::string& s,const std::vector<std::string>&v={},int precedence=0){
    return v[0] + s;
}
static inline std::string str_left(const operation &t,const std::string& s,const std::vector<std::string>&v={},int precedence=0){
  NOTRACE( std::cout << __PRETTY_FUNCTION__ << "(" << s << ", " << v << ")" << std::endl; );
  return std::string(par(t.precedence(),v[0]) + s + v[1]);
}
static inline std::string str_right(const operation &t,const std::string& s,const std::vector<std::string>&v={},int precedence=0){
  return v[0]+  s +  "(" + v[1] + ")";
}
  static inline std::string str_non(const operation &t,const std::string& s,const std::vector<std::string>&v={},int precedence=0){
    return v[0] +  s +  v[1];
}
static inline std::string par(bool p,const std::string &s){
      using namespace std::string_literals;
      if( !p ){ return s; }
      return "("s + s + ")"s;
}
static inline std::string par(int precedence,const ps &s,bool a=false){
  return par(precedence-(a?1:0) < s.precedence, (std::string)s);
}
#if 0
template<template<typename...> typename Vec=std::vector>
static inline ps stri_lit(const operation &o, const std::string &s,const Vec<ps> &v){
#else
template<typename Vp=vec<ps>>
static inline ps stri_lit(const operation &o, const std::string &s,const Vp &v){
#endif
#if 0
}
#endif
  if( print_portable && o.cachevalue && o.cachevalue->is_point() ){
    const lex::scalar sv=o.cachevalue->l().value();
    if( lex::is_canonical_number((lex::number)sv) && (o.written_form==1 || o.print_form==1 || o.written_form==0) && !(o.written_form==2) ){ return ps(decimal_text((lex::number)sv)+"_d",o.precedence()); }
    return ps(cpp_escape(std::string_view(sv._this._this))+"_s",o.precedence());
  }
  if( print_natural && o.cachevalue && o.cachevalue->is_point() ){
    const unsigned form=o.written_form ? o.written_form : o.print_form;
    const lex::scalar sv=o.cachevalue->l().value();
    if( form==1 && lex::is_canonical_number((lex::number)sv) ){ return ps(decimal_text((lex::number)sv),o.precedence()); }
    if( form==2 ){
      std::string q="'"; for( char c : (std::string)(lex::string)sv ){ if( c=='\\' || c=='\'' ){ q+='\\'; } q+=c; }   // the parser's escape: a backslash before a quote or a backslash
      return ps(q+"'",o.precedence());
    }
  }
  std::string t;
{
#if 0
  std::strstream ss;
  ss << *o.cachevalue;
  t=std::string(ss.str(),ss.pcount());
ss.freeze(false);
//  ~ss;
#else
  std::stringstream ss;
  ss << *o.cachevalue;
  t=std::string(ss.str());
  //ss.imbue(std::locale());
  //ss.copyfmt(ss);
#endif
}
  return ps(t,o.precedence());
}
#if 0
template<template<typename...> typename Vec=std::vector>
static inline ps stri_name(const operation &o, const std::string &s,const Vec<ps>&v){
#else
template<typename Vp=vec<ps>>
static inline ps stri_name(const operation &o, const std::string &s,const Vp &v){
#endif
#if 0
}
#endif
  NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
    return  ps(*o.identifier,o.precedence());
}
template<typename Vp=vec<ps>>
static inline ps stri_column(const operation &o, const std::string &s,const Vp &v){
  //  return ps( s+"."+ *o.identifier,o.precedence());
  if( print_portable ){ return ps( *o.identifier + "_column",o.precedence()); }
  return ps( *o.identifier + "_" + s,o.precedence());
}
template<typename Vp=std::vector<ps>>
static inline ps stri_func(const operation &o,const std::string& s,const Vp &v){
  std::string a;
  std::string c;
  for( auto x:v ){
    a += c;
    c=",";
    a += x;
  }
  return ps( *o.identifier + "(" + a + ")" , o.precedence());
}

template<typename Vp=std::vector<ps>>
static inline ps stri_preop(const operation &o,const std::string& s,const Vp &v){
  if( print_portable ){
    if( s=="~" ){ return ps("(~("+(std::string)v[0]+"))",0); }                          // ~ binds looser than a comparison in the parser and tighter in C++: the operand and the whole node are parenthesized, so both read it alike
    // the parser cancels a run of prefix minus signs or NOTs by parity (- -x is x), so an operand that starts with a prefix operator is parenthesized; a prefix minus in front of a number has no space (-4_d)
    std::string a=par(o.precedence(),v[0]);
    if( !a.empty() && (a[0]=='-' || a[0]=='~' || a[0]=='!') ){ a="("+a+")"; }
    if( s=="-" && !a.empty() && std::isdigit((unsigned char)a[0]) ){ return ps("-"+a,o.precedence()); }
    return ps(s + " " + a,o.precedence());
  }
  return ps(s + " " +  par(o.precedence(),v[0]),o.precedence());
}
template<typename Vp=std::vector<ps>>
static inline ps stri_lnot(const operation &o,const std::string& s,const Vp &v){
  if( print_portable ){ return ps("(!("+(std::string)v[0]+"))",0); }                                 // see stri_preop: parenthesized for both readers
  return ps("! " + par(o.precedence(),v[0]),o.precedence());                 // `!` parses to logical_not; the keyword NOT builds complement, so printing NOT here would change the operator on a round trip
}
template<typename Vp=std::vector<ps>>
static inline ps stri_interval(const operation &o,const std::string& s,const Vp &v){
  return ps(v[0] + par(o.precedence(),v[1]), o.precedence());
}
template<typename Vp=std::vector<ps>>
static inline ps stri_post(const operation &o,const std::string& s,const Vp &v){
  return ps(v[0] + s,o.precedence());
}
template<typename Vp=std::vector<ps>>
static inline ps stri_left_(const operation &o,const std::string& s,const Vp&v){
  std::string ret;
  std::string s0;
  for( auto x:v){
    std::string t=par(o.precedence(),x,true);
    if( print_portable && s0=="-" && !t.empty() && t[0]=='-' ){ t="("+t+")"; }     // a-(-4_d), not a--4_d: C++ reads -- as a decrement
    ret += s0+t;
    s0=s;
  }
  return ps(ret,o.precedence());
}
template<typename Vp=std::vector<ps>>
static inline ps stri_logical(const operation &o,const std::string& s,const Vp&v){
  return stri_left_(o,s,v);
}
template<typename Vp=std::vector<ps>>
static inline ps stri_right2(const operation &o,const std::string&s,const Vp &v){
  if( print_portable ){ return ps("("+par(o.precedence(),v[0],true) +  s +  par(o.precedence(),v[1])+")",0); }   // C++ ^ is looser than a comparison: the node is parenthesized
  return ps(par(o.precedence(),v[0],true) +  s +  par(o.precedence(),v[1]),o.precedence());
}
template<typename Vp=std::vector<ps>>
static inline ps stri_in2(const operation &o,const std::string& s,const Vp &v){
  if( print_portable ){ return ps(par(o.precedence(),v[0],true) +  s + par(o.precedence(),v[1],true),o.precedence()); }   // a comparison inside a comparison is parenthesized: a==b<c would read back as a chained comparison
  return ps(par(o.precedence(),v[0]) +  s + par(o.precedence(),v[1]),o.precedence());
}
template<typename Vp=std::vector<ps>>
static inline ps stri_search(const operation &o,const std::string& s,const Vp &v){
  return ps(par(o.precedence(),v[0]) + " " + s + " " + par(o.precedence(),v[1]),o.precedence());
}
template<typename Vp=std::vector<ps>>
static inline ps stri_match(const operation &o,const std::string& s,const Vp &v){
  return ps(par(o.precedence(),v[0]) + " " + s + " " + par(o.precedence(),v[1]),o.precedence());
}

#if 0
#define X(n,a,o,f,p) {\
      op::n, \
      /*methods*/{ \
        /*eval*/ eval_ ## n, \
	  /*stringify*/ [](const operation &t,const std::vector<ps>&v){	\
	  return operation::stri_ ## f(t,std::string(#o),v);	\
        },\
	/*name*/ #o, \
        /*arity*/a, \
        /*precedence*/(int)op::p \
     } \
},
inline static const std::vector<methods> tmp={
  //OP_TABLE
};
#undef X
#endif

 inline static const  std::map<enum op,struct methods>optable{
#define X(n,a,o,f,p,c) {\
      op::n, \
      /*methods*/{ \
        /*eval*/ eval_ ## n, \
	  /*stringify*/ [](const operation &t,const std::vector<ps>&v){	\
	  NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )		\
	  NOTRACE( std::cerr << "stri_" << #f << "(" << #o << ")" <<  '\n'; ) \
	  return operation::stri_ ## f(t,std::string(#o),v);	\
        },\
	/*name*/ #o, \
        /*arity*/a, \
        /*precedence*/(int)op::p \
     } \
},
#if 0
    std::pair<enum op,struct methods>(
       op::lit, 
       methods(
         eval_lit,
	   [](const operation &t,const vec<ps>&v){ 
	   /*   	     vec<ps>p(
               v,
               [](const std::string &s,const operation &o){
		 return ps(s,o.precedence());
               }
            );
	   */
	    return stri_lit(t,std::string(""),v);
         },
	   "", /*name*/
	     0,  /*arity*/
	     (int)op::lit /* precedence*/
	       )
				      ),
#endif
#if 0
      {op::multiplies,
	  {
	    eval_multiplies,
            [](const operation &t,const std::vector<ps>&v){ return operation::stri_left(t,std::string("*"),v); },
	    "*",
	      002,
	      (int)op::lit
	  }
      },
#else
      OP_TABLE
#endif
#undef X
     };
    //    template<class T=const vec<std::string,operation>&>
    //    std::string stringify( T v){
  //  template<template<typename...> typename Vec=std::vector>
  ps stringify(const std::vector<ps>&v)const{
    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )	\
      if( (int)o<0 ){  ps(" invalid expr ",0); }
    return (*optable.at(o).stringify)(*this,v);
  }
#if 0
  ps stringify(const vec<ps>&v){
    return (*optable.at(o).stringify)(*this,v);
  }
#endif
  operation(){}
  operation(enum op o):o(o){
	    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << (int)o << ")"; )
  }
#if 1
      operation(enum op o,const V& v):o(o),cachevalue(v){
	    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << (int)o << ", " << v << ")\n"; )
	    if constexpr ( std::is_base_of_v<std::string,decltype(v)> ){
		NOTRACE( std::cerr << "v:id\n" );
		identifier=v;
	    }
	    if( o==op::name ){
		NOTRACE( std::cerr << "o:id\n" );
		if constexpr( std::is_convertible_v<V,std::string> ){
		  identifier=v;
		}else{
		  std::cerr << "don't know how to make " << qtl::type_name<V>() << " into an identifier\n";
		}
	    }
       }
       operation(enum op o,const std::string& s):o(o){
	    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(";
		   std::cerr << (int)o << ", " << s << ")\n"; )
	    switch( o ){
	    case op::lit:{ 
	      if constexpr( std::is_assignable_v<decltype(cachevalue),decltype(s)> ){
                  cachevalue=s;
	      }else{
		std::cerr << "don't know how to make " << s << " into a literal\n";
	      }
            };break;
	    case op::name:{ identifier=s; };break;
	    default:{  identifier=s; };break;
            }
       }
#else       
       operation(enum op o,const std::string& s):o(o){
	    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(";
		   std::cerr << (int)o << ", " << s << ")\n"; )
	    switch( o ){
	    case op::lit:{ cachevalue=s; };break;
	    case op::name:{ identifier=s; };break;
	    default:{  std::cerr << (int)o << ": don't know what to do with " << s << "\n"; };break;
            }
       }
#endif
friend std::ostream& operator<<(std::ostream& os, const operation &op){
   qtl::ios_base::fmtflags f;
   os >> f;  
   std::string t=qtl::type_name<decltype(op)>(f.verbosity);
   //   t="";
     os << t << "{";
   os<< "op=" ;
   os << (int)op.o;
   if( optable.count(op.o) ){
     os << ":" << optable.at(op.o).name;
   }
   os << ", ";
   if( op.cachevalue ){
       os << "V=";
       os  /* << qtl::setverbose(qtl::ios_base::fmtflags::show_cache) */ <<  *op.cachevalue;
       if( op.cachevalue->is_point() ){
         os << "=" << op.cachevalue->l().value().raw();
       }
       os <<  ", ";
    }
   if( op.identifier ){ os << "id=" << *op.identifier << ", "; }
   os << "}";
   return os;
 }

 }; // end class operation

// ob class moved outside operation to avoid incomplete type issue in C++17
template<class V=qtl::interval, class V1=intvec<lex::scalar>>
class ob:public operation<V,V1>{
  public:
  using base_t = operation<V,V1>;
  bool b=false;
  ob(const operation<V,V1> &o,bool b=false):base_t(o),b(b){}
  operator operation<V,V1>()const{ return (operation<V,V1>)*this; }
  operator bool()const{ return this->b; }
}; // end class ob;

// Forward declaration for ob_expr
template<typename V, typename V1> class ob_expr;

template<typename V=qtl::interval,typename V1=/*std::vector<V>*/intvec<lex::scalar>>
#define BASE_T tree<operation<V,V1>>
class optree:public BASE_T{
 using base_t=BASE_T;
#undef BASE_T
 using OP=operation<V,V1>;
 public:
 // using value_type=optree;
 using base_t::base_t;
 // optree(const base_t &o):base_t(o){}
 // optree(const OP &o):base_t(o){}
 optree(const OP &o,const std::vector<optree> &vo={}):base_t(o){
   for( auto i:vo ){
     this->branches.push_back(static_cast<const base_t&>(i));
   }
 }
 optree(enum op o,const std::vector<optree> &vo={}):base_t(OP(o)){
   for( auto i:vo ){
     this->branches.push_back(static_cast<const base_t&>(i));
   }
 }
 // A braced list of operands, optree(op, {a,b}): an exact match, so it beats both the vector above and the inherited
 // operation(op, const V&) (an interval can be made from {x} too). Without these g++ reports the call ambiguous.
 optree(enum op o,std::initializer_list<optree> vo):optree(o,std::vector<optree>(vo)){}
 optree(const OP &o,std::initializer_list<optree> vo):optree(o,std::vector<optree>(vo)){}
// optree(enum op o,const V &v):base_t(OP(o,v)){}
#if 0
 optree(enum op o,const std::string &id,const std::vector<optree> &vo={}):base_t(OP(o,id)){
   for( auto i:vo ){
     this->branches.push_back(static_cast<const base_t&>(i));
   }
 }
#endif
 optree(enum op o,const V &v,const std::vector<optree> &vo/*={}*/):base_t(OP(o,v)){
   for( auto i:vo ){
     this->branches.push_back(static_cast<const base_t&>(i));
   }
 }
 std::string stringify()const{
   return this->template recurse<struct OP::ps>(&OP::stringify);
  }
 // as stringify(), with literals printed as written (print_natural); the flag is restored when the call ends
 // as stringify(), in the syntax both the compiler and the parser read (print_portable)
 std::string stringify_portable()const{
   struct guard{ bool old; guard():old(print_portable){ print_portable=true; } ~guard(){ print_portable=old; } } g;
   return stringify();
 }
 std::string stringify_natural()const{
   struct guard{ bool old; guard():old(print_natural){ print_natural=true; } ~guard(){ print_natural=old; } } g;
   return stringify();
 }
#if 0
 // V eval(const typename OP::symbol_table &syms={},const std::vector<V> &cols={})const{
 //   return base_t::template recurse<V,const typename OP::symbol_table &,const std::vector<V> &>(&OP::eval,syms,cols);
 //  }
#else
 // template<typename Vec=std::vector<V>,V1=std::vector<V>>
 // V eval(const typename OP::symbol_table &syms={},const V1 &cols={})const{
 //   return base_t::template recurse<V,const typename OP::symbol_table &,const Vec &>(&OP::eval,syms,cols);
 // }
 // template<typename V1=std::vector<V>>
 V eval(const typename OP::symbol_table &syms={},const V1 &cols={})const{
   // PHASE2 B1: populate constant_subtree (this node + every descendant)
   // before recurse() copies branches out for evaluation -- see
   // tree<C>::compute_constant_subtree() for why this ordering matters.
   this->compute_constant_subtree();
   return this->template recurse<V,const typename OP::symbol_table &,const V1 &>(&OP::eval,syms,cols);
 }
#endif
 ob_expr<V,V1> bind(const std::map<std::string,optree>&s){
   NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
   if( auto p=(this->o==qtl::op::name &&this->identifier?s.find(*this->identifier):s.end()); p!= s.end() ){
     return {p->second,true};
   }
   NOTRACE( std::cerr << *this << '\n'; )
   std::vector<base_t>v;
   bool b=false;
   for( auto const &x:this->branches ){
     NOTRACE( std::cerr << "x=" << x << '\n'; )
       NOTRACE( std::cerr << "(base_t)x=" << (base_t)x << '\n'; )
       NOTRACE( std::cerr << "base_t(x)" << base_t(x) << '\n'; )
       auto y=(optree((base_t)x,x.branches)).bind(s);
     NOTRACE( std::cerr << "y=" << y << '\n'; )
     b = (b||y);
     v.push_back(y);
   }
   if( !b ){ return {*this,b}; }
   //   return {{(base_t)*this,v},b};
      return {{*(base_t*)this,v},b};
 }
 //  operator base_t(){ return (base_t)*this; }
 // The expression to test against a RANGE of rows: every column-dependent
 // part that must not be judged over a range is replaced by unknown, so
 // admits() on the result returns F only if no row in the range can match.
 // If a T verdict over a range of rows may be taken to mean "every row satisfies this": the number
 // of columns the expression reads (the largest column index plus one), else nothing. Only
 // comparisons of columns and constants, the arithmetic + - *, and AND, OR and NOT qualify; matches,
 // functions (PRINT must run for each row), names and division do not.
 std::optional<std::size_t> covered_columns()const{
   std::size_t need=0;
   if( !covered_columns_walk(*this,need) ){ return std::nullopt; }
   return need;
 }
 private:
 static bool covered_columns_walk(const base_t &t,std::size_t &need){
   switch( t.o ){
   case qtl::op::lit: break;
   case qtl::op::column:{
     if( !t.identifier || t.identifier->empty() ){ return false; }
     for( char c : *t.identifier ){ if( c<'0' || c>'9' ){ return false; } }
     need=std::max(need,(std::size_t)std::stoul(*t.identifier)+1);
   };break;
   case qtl::op::equal_to: case qtl::op::not_equal_to: case qtl::op::less: case qtl::op::greater:
   case qtl::op::less_equal: case qtl::op::greater_equal: case qtl::op::plus: case qtl::op::minus:
   case qtl::op::multiplies: case qtl::op::logical_and: case qtl::op::logical_or: case qtl::op::complement: break;
   default: return false;
   }
   for( auto const &b:t.branches ){ if( !covered_columns_walk(b,need) ){ return false; } }
   return true;
 }
 public:
 optree range_form()const{
   optree r(*this);
   to_range_form(r);
   return r;
 }
 private:
 // a call of a function marked range_exact, whose arguments are columns, constants or such calls
 static bool range_exact_call(const base_t &t){
   if( t.o!=qtl::op::function || !t.identifier ){ return false; }
   auto f=OP::functab.find(*t.identifier);
   if( !qtl::use_function_ranges || f==OP::functab.end() || !f->second.range_exact ){ return false; }
   for( auto const &b:t.branches ){
     if( !(b.o==qtl::op::column || !uses_column(b) || range_exact_call(b)) ){ return false; }
   }
   return true;
 }
 // + - * of columns, constants, range-exact calls or such sums, differences and products. Interval arithmetic answers these over a range with a superset of the values
 // (division is left out: a range holding 0 divides into two pieces; negate and pow are unproven, see operators.h).
 static bool range_arith(const base_t &t){
   if( !qtl::use_arithmetic_ranges || t.branches.size()!=2 ){ return false; }
   if( t.o!=qtl::op::plus && t.o!=qtl::op::minus && t.o!=qtl::op::multiplies ){ return false; }
   for( auto const &b:t.branches ){
     if( !(b.o==qtl::op::column || !uses_column(b) || range_exact_call(b) || range_arith(b)) ){ return false; }
   }
   return true;
 }
 static bool uses_column(const base_t &t){
   if( t.o==qtl::op::column ){ return true; }
   for( auto const &b:t.branches ){
     if( uses_column(b) ){ return true; }
   }
   return false;
 }
 // a comparison (or MATCH) whose every operand is a column, a constant, a range-exact function of those, or + - * of such: the range form keeps it
 static bool range_plain(const base_t &t){
   bool plain=true;
   for( auto const &b:t.branches ){
     plain = plain && (b.o==qtl::op::column || !uses_column(b) || range_exact_call(b) || range_arith(b));
   }
   // a MATCH pattern must be a constant
   if( t.o==qtl::op::match && uses_column(t.branches[1]) ){ plain=false; }
   return plain;
 }
 // whether range_form() keeps any comparison at all (false: the whole predicate is "unknown" over a range, so a split could never let a search skip anything)
 static bool range_prunes_walk(const base_t &t){
   if( !uses_column(t) ){ return false; }
   switch( qtl::capability(t.o) ){
   case qtl::range_capability::prunes: return range_plain(t);
   case qtl::range_capability::transparent:{ for( auto const &b:t.branches ){ if( range_prunes_walk(b) ){ return true; } } return false; }
   default: return false;
   }
 }
 static void collect_columns(const base_t &t, std::set<int> &out){
   if( t.o==qtl::op::column && t.identifier && !t.identifier->empty() ){
     bool digits=true; for( char c : *t.identifier ){ if( c<'0' || c>'9' ){ digits=false; } }
     if( digits ){ out.insert((int)std::stoul(*t.identifier)); }
   }
   for( auto const &b:t.branches ){ collect_columns(b,out); }
 }
 public:
 bool range_prunes()const{ return range_prunes_walk(*this); }
 // The bytes of the smallest and largest value column 0 can hold in a row that satisfies the predicate, as CLOSED bounds on the encoded bytes (a superset: `col0 > c` gives lo = c); an absent bound
 // means none. Comparisons of column 0 with a constant, joined by AND (both bounds apply) and OR (a bound only if every branch has it); anything else bounds nothing, so the answer can only be
 // wider than the truth. A row whose column 0 lies outside the bounds cannot satisfy the predicate, so a search may skip it.
 struct col0_bounds_t{ std::optional<std::string> lo, hi; };
 col0_bounds_t column0_bounds()const{ return col_walk(*this,0); }
 // the same for column c: the bounds on that column's value in any row that satisfies the predicate (alone: they say nothing about the other columns)
 col0_bounds_t column_bounds(int c)const{ return col_walk(*this,c); }
 private:
 static bool is_col(const base_t &t, int c){ return t.o==qtl::op::column && t.identifier && *t.identifier==std::to_string(c); }
 static col0_bounds_t col_walk(const base_t &t, int c){
   col0_bounds_t none;
   auto bytes_of=[](const base_t &c)->std::optional<std::string>{
     try{ if( !c.cachevalue || !c.cachevalue->is_point() ){ return std::nullopt; } return std::string(std::string_view(c.cachevalue->l().value()._this._this)); }catch( ... ){ return std::nullopt; }
   };
   switch( t.o ){
   case qtl::op::equal_to: case qtl::op::less: case qtl::op::less_equal: case qtl::op::greater: case qtl::op::greater_equal:{
     if( t.branches.size()!=2 ){ return none; }
     const bool left=is_col(t.branches[0],c), right=is_col(t.branches[1],c);
     if( left==right ){ return none; }
     auto k=bytes_of(t.branches[left?1:0]); if( !k ){ return none; }
     qtl::op o=t.o;                                                            // as `col0 <o> k`
     if( right ){ o = o==qtl::op::less ? qtl::op::greater : o==qtl::op::less_equal ? qtl::op::greater_equal : o==qtl::op::greater ? qtl::op::less : o==qtl::op::greater_equal ? qtl::op::less_equal : o; }
     col0_bounds_t r;
     if( o==qtl::op::equal_to ){ r.lo=k; r.hi=k; }
     else if( o==qtl::op::less || o==qtl::op::less_equal ){ r.hi=k; }
     else{ r.lo=k; }
     return r;
   }
   case qtl::op::logical_and:{
     col0_bounds_t r;
     for( auto const &b:t.branches ){ auto x=col_walk(b,c); if( x.lo && (!r.lo || *r.lo<*x.lo) ){ r.lo=x.lo; } if( x.hi && (!r.hi || *x.hi<*r.hi) ){ r.hi=x.hi; } }
     return r;
   }
   case qtl::op::logical_or:{
     if( t.branches.empty() ){ return none; }
     col0_bounds_t r=col_walk(t.branches[0],c);
     for( std::size_t i=1;i<t.branches.size();++i ){
       auto x=col_walk(t.branches[i],c);
       if( !x.lo ){ r.lo.reset(); } else if( r.lo && *x.lo<*r.lo ){ r.lo=x.lo; }
       if( !x.hi ){ r.hi.reset(); } else if( r.hi && *r.hi<*x.hi ){ r.hi=x.hi; }
     }
     return r;
   }
   default: return none;
   }
 }
 public:
 // the columns the expression reads
 std::set<int> columns_used()const{ std::set<int> out; collect_columns(*this,out); return out; }
 private:
 static void to_range_form(base_t &t){
   if( !uses_column(t) ){ return; } // constant: evaluate as usual
   switch( qtl::capability(t.o) ){
   case qtl::range_capability::prunes:{
     if( range_plain(t) ){ return; }
   };break;
   case qtl::range_capability::transparent:{
     for( auto &b:t.branches ){ to_range_form(b); }
     return;
   };break;
   case qtl::range_capability::opaque:{};break;
   }
   t=base_t(OP(qtl::op::lit, V(qtl::kleen::U)));
 }
 public:
#define BASE_T std::map<int,std::set<typename V::b_t,qtl::boundary_order<typename V::b_t>>>
 class hints:public BASE_T{
   using base_t=BASE_T;
   #undef BASE_T
   using base_t::base_t;
 }; // end class optree::hints
 // t as an affine function a*x+b of ONE column (col >= 0) or a constant (col < 0), in doubles. Used only to place split hints (a hint chooses where to split; a split anywhere is
 // correct), so rounding cannot change an answer.
 static bool affine_of(const base_t &t, long &col, double &a, double &b){
   col=-1; a=0; b=0;
   if( t.cachevalue ){
     try{ if( !t.cachevalue->is_point() ){ return false; } const double d=(double)(lex::number)t.cachevalue->l().value(); if( !std::isfinite(d) ){ return false; } b=d; return true; }catch( ... ){ return false; }
   }
   switch( t.o ){
   case qtl::op::column:{
     if( !t.identifier || t.identifier->empty() ){ return false; }
     for( char c : *t.identifier ){ if( c<'0' || c>'9' ){ return false; } }
     col=(long)std::stoul(*t.identifier); a=1; return true;
   }
   case qtl::op::plus: case qtl::op::minus:{
     if( t.branches.size()!=2 ){ return false; }
     long c1,c2; double a1,b1,a2,b2;
     if( !affine_of(t.branches[0],c1,a1,b1) || !affine_of(t.branches[1],c2,a2,b2) ){ return false; }
     if( c1>=0 && c2>=0 && c1!=c2 ){ return false; }
     const double s = t.o==qtl::op::plus ? 1 : -1;
     col = c1>=0 ? c1 : c2; a=a1+s*a2; b=b1+s*b2; return true;
   }
   case qtl::op::multiplies:{
     if( t.branches.size()!=2 ){ return false; }
     long c1,c2; double a1,b1,a2,b2;
     if( !affine_of(t.branches[0],c1,a1,b1) || !affine_of(t.branches[1],c2,a2,b2) ){ return false; }
     if( c1>=0 && c2>=0 ){ return false; }                    // column times column: not affine
     if( c1<0 ){ col=c2; a=b1*a2; b=b1*b2; } else{ col=c1; a=a1*b2; b=b1*b2; }
     return true;
   }
   default: return false;
   }
 }
 hints hints()const{
   class hints ret;
   auto set=[&ret,this](sign s){
    using b_t=typename V::b_t;
     if( this->branches[0].o==qtl::op::column && this->branches[1].cachevalue ){
       auto i=std::stoul(*this->branches[0].identifier);
       if( s==sign(0) ){
	 ret[i].insert(this->branches[1].cachevalue->l());
	 ret[i].insert(this->branches[1].cachevalue->u());
       }else{
         ret[i].insert({this->branches[1].cachevalue->l().value(),s});
       }
     }else if(  this->branches[1].o==qtl::op::column && this->branches[0].cachevalue ){
       auto i=std::stoul(*this->branches[1].identifier);
       if( s==sign(0) ){
	 ret[i].insert(this->branches[0].cachevalue->l());
	 ret[i].insert(this->branches[0].cachevalue->u());
        }else{
         ret[i].insert({this->branches[0].cachevalue->l().value(),-s});
       }
     }
   };
   // f(column) <op> constant, f a range-exact function (FLOOR, CEIL, TRUNC, ROUND): the x that matter lie within one
   // of the integers around the constant, so isolate those integers. Hints only choose where to split (a split
   // anywhere is correct), so this cannot change an answer; it makes the function's range answer prune something.
   auto call_hint=[&]()->bool{
     auto is_call=[&](const base_t &b)->const base_t *{
       if( !qtl::use_function_ranges || b.o!=qtl::op::function || !b.identifier || b.branches.size()!=1
           || b.branches[0].o!=qtl::op::column || !b.branches[0].identifier ){ return nullptr; }
       auto f=OP::functab.find(*b.identifier);
       return (f!=OP::functab.end() && f->second.range_exact) ? &b : nullptr;
     };
     const base_t *call=nullptr; const base_t *cst=nullptr;
     if( (call=is_call(this->branches[0])) && this->branches[1].cachevalue ){ cst=&this->branches[1]; }
     else if( (call=is_call(this->branches[1])) && this->branches[0].cachevalue ){ cst=&this->branches[0]; }
     else{ return false; }
     try{
       const auto i=std::stoul(*call->branches[0].identifier);
       const double d=(double)(lex::number)cst->cachevalue->l().value();
       if( !std::isfinite(d) || std::fabs(d)>1e15 ){ return false; }
       const bool symmetric = *call->identifier=="ABS";   // |x| = c holds at x = c and x = -c
       for( double p : {std::floor(d)-1,std::floor(d),std::floor(d)+1,std::floor(d)+2} ){
         for( double q : {p,-p} ){
           if( q!=p && !symmetric ){ continue; }
           const lex::scalar v{lex::number(q)};
           ret[i].insert({v,sign(-1)});
           ret[i].insert({v,sign(1)});
         }
       }
     }catch( ... ){ return false; }
     return true;
   };
   // (a*x + b) <op> constant, an affine function of one column: the value that matters is x0 = (k - b)/a, so hint it (the operator flips when a < 0). Without this, price*2+1 > 995
   // gave the splitter no cut at all, though price > 497 does.
   auto affine_hint=[&]()->bool{
     long c1,c2; double a1,b1,a2,b2;
     if( !affine_of(this->branches[0],c1,a1,b1) || !affine_of(this->branches[1],c2,a2,b2) ){ return false; }
     if( c1>=0 && c2>=0 && c1!=c2 ){ return false; }
     const long col = c1>=0 ? c1 : c2; if( col<0 ){ return false; }
     const double a=a1-a2, b=b1-b2;                            // a*x + b <op> 0
     if( a==0 || !std::isfinite(a) || !std::isfinite(b) ){ return false; }
     const double x0=-b/a; if( !std::isfinite(x0) || std::fabs(x0)>1e15 ){ return false; }
     const lex::scalar v{lex::number(x0)};
     const bool eq = this->o==qtl::op::equal_to || this->o==qtl::op::not_equal_to;
     if( eq ){ ret[col].insert({v,sign(-1)}); ret[col].insert({v,sign(1)}); return true; }
     const bool up = (this->o==qtl::op::greater || this->o==qtl::op::less_equal);       // boundary just above x0 for > and <=
     const bool flip = a<0;
     ret[col].insert({v, (up!=flip) ? sign(1) : sign(-1)});
     return true;
   };
   switch( this->o ){
   case qtl::op::equal_to: case qtl::op::not_equal_to: case qtl::op::less: case qtl::op::greater_equal:
   case qtl::op::greater: case qtl::op::less_equal: if( this->branches.size()==2 ){ call_hint(); affine_hint(); } break;
   default: break;
   }
   switch( this->o ){
   case qtl::op::equal_to: case qtl::op::not_equal_to: { set(sign(0)); }; break;
   case qtl::op::less: case qtl::op::greater_equal:{ set(sign(-1)); }; break;
   case qtl::op::greater: case qtl::op::less_equal:{ set(sign(1)); }; break;
   default: {
      if( qtl::capability(this->o)!=qtl::range_capability::transparent ){ break; }
      for( auto const &x:this->branches ){
	for( auto const &h:(optree((base_t)x,x.branches)).hints() ){
	  ret[h.first].insert(h.second.begin(),h.second.end());
        }
     }
   };break;
   }
   return ret;
 }
};//end class optree

// ob_expr class for optree - defined outside to avoid incomplete type
template<typename V=qtl::interval,typename V1=intvec<lex::scalar>>
class ob_expr:public optree<V,V1>{
   bool b=false;
   using base_t = optree<V,V1>;
 public:
    ob_expr(const optree<V,V1> &o,bool b=false):base_t(o),b(b){}
    operator optree<V,V1>()const{ return (optree<V,V1>)*this; }
    operator bool()const{ return this->b; }
}; // end class ob_expr

 using expr=optree<qtl::interval,intvec<lex::scalar>>;

template<typename V=qtl::interval,typename V1=std::vector<V>>
#define BASE_T std::optional<optree<V,V1>>
 class optexpr:public BASE_T{
   using base_t=BASE_T;
   #undef BASE_T
    public:
   using base_t::base_t;
   //    optexpr(const qtl::expr &e):base_t(std::optional<std::reference_wrapper<qtl::expr>>(std::ref(e))){}
   //   optexpr(const qtl::expr &e):base_t(e){
   //     (*(base_t*)this)=std::ref(e);
   //   }
   //   template<typename V/*=std::vector<qtl::interval>*/>
   kleen admits(const V1  &v)const{
     NOTRACE( std::cout << __PRETTY_FUNCTION__ << '(';
	    for( auto i:v ){ std::cout << i << ", "; }
	    std::cout << ')' << '\n'; )
       if( !(*this).has_value() ){ return kleen::T; }
     NOTRACE(
	     if( (*this).value().cachevalue.has_value() ){
	     std::cerr << (*this).value();
	   }
     )
       NOTRACE( std::cerr << (*this).value().stringify() << '=' << (*this).value().eval({},v) << '\n'; )
       return (*this).value().eval({},v);
   }  
   // see optree::range_form()
   optexpr range_form()const{
     if( !(*this).has_value() ){ return *this; }
     return optexpr((*this).value().range_form());
   }
 }; // end class optexpr
#if 1
// lit_expr: wrap a plain value as a literal expr leaf (op::lit + cachevalue),
// the same shape the parser produces for constants.
template<class L>
qtl::expr lit_expr(const L &l){ return qtl::expr(qtl::operation(qtl::op::lit, qtl::interval(l))); }
// Constraint for the value-operand comparison overloads below: plain values
// only — never expr/ob_expr (the exact overload handles those) and never
// bool (bind() and kleen logic mix bools with exprs; e.g. `b = (b||y)`).
template<class L>
inline constexpr bool is_expr_value_operand =
    !std::is_convertible_v<const L&, qtl::expr> && !std::is_same_v<std::decay_t<L>, bool>;
#define X(o,p) \
 qtl::expr operator o(const qtl::expr &l,const qtl::expr &r){	\
   return qtl::expr(qtl::op::p,{l,r}); \
 } \
 template<class L, typename = std::enable_if_t<is_expr_value_operand<L>>> \
 qtl::expr operator o(const L &l,const qtl::expr &r){ return operator o(lit_expr(l),r); } \
 template<class R, typename = std::enable_if_t<is_expr_value_operand<R>>> \
 qtl::expr operator o(const qtl::expr &l,const R &r){ return operator o(l,lit_expr(r)); } \
 // end define
   X(*,multiplies)
   X(/,divides)
   X(+,plus)
   X(-,minus)
   X(&&,logical_and)
   X(||,logical_or)
#undef X
// Chained comparisons (F13, restored from upstream): applying a comparison to
// an expr that is itself a comparison — or a conjunction ending in one —
// rewrites into a conjunction sharing the middle operand, so in C++ source
// `lo < col < hi` builds lo<col && col<hi rather than less(less(lo,col),hi).
// (The SQL parser's `lo <= x::x < hi` interval syntax is separate: op::interval.)
#define X(O,p) \
qtl::expr operator O(const qtl::expr &l,const qtl::expr &r){ \
 switch( l.o ){ \
 case qtl::op::logical_and: \
   switch( l.branches[1].o ){ \
   case qtl::op::less: case qtl::op::less_equal: case qtl::op::not_equal_to: \
   case qtl::op::equal_to: case qtl::op::greater_equal: case qtl::op::greater: \
     return qtl::expr(qtl::op::logical_and, {l, operator O ( l.branches[1],r ) }); \
   default: \
     return qtl::expr(qtl::op::p,{l,r}); \
   } \
 case qtl::op::less: case qtl::op::less_equal: case qtl::op::not_equal_to: \
 case qtl::op::equal_to: case qtl::op::greater_equal: case qtl::op::greater: \
   return qtl::expr(qtl::op::logical_and,{l,qtl::expr(qtl::op::p,{l.branches[1],r})}); \
 default: \
   return qtl::expr(qtl::op::p,{l,r}); \
 } \
} \
template<class L, typename = std::enable_if_t<is_expr_value_operand<L>>> \
qtl::expr operator O(const L &l,const qtl::expr &r){ return operator O(lit_expr(l),r); } \
template<class R, typename = std::enable_if_t<is_expr_value_operand<R>>> \
qtl::expr operator O(const qtl::expr &l,const R &r){ return operator O(l,lit_expr(r)); } \
// end define
   X(<,less)
   X(<=,less_equal)
   X(!=,not_equal_to)
   X(==,equal_to)
   X(>=,greater_equal)
   X(>,greater)
#undef X
#endif
   //   double operator~(const operation<double>&x){
   //     return !x;
   //  }
   //  double operator|(const operation<double>&l,operation<double>&r){
   //    return (long)l | (long)r;
   //  }
   // The prefix operators and ^ on expressions (2027-01-01): what the portable print writes (stringify_portable) must compile as written. `-a` is negate, `~a` complement, `!a` logical_not, `a ^ b` pow. Note C++
   // gives ^ a LOWER precedence than a comparison and ! and ~ a HIGHER one than the parser's, so the portable print parenthesizes a ^ node and the operand of ~ and ! (DESIGN_NOTES 77).
   inline qtl::expr operator-(const qtl::expr &a){ return qtl::expr(qtl::op::negate,{a}); }
   inline qtl::expr operator~(const qtl::expr &a){ return qtl::expr(qtl::op::complement,{a}); }
   inline qtl::expr operator!(const qtl::expr &a){ return qtl::expr(qtl::op::logical_not,{a}); }
   inline qtl::expr operator^(const qtl::expr &l,const qtl::expr &r){ return qtl::expr(qtl::op::pow,{l,r}); }
 namespace literals{
     // a decimal number literal as an expression: the source text is parsed, not converted through a double, so 9.8_d is the decimal 9.8 (lex::number(9.8) is the binary value nearest it). Both `5_d` and `9.8_d` reach this raw operator.
     expr operator""_d(const char *c){
       expr e(qtl::op::lit,qtl::interval(lex::scalar(lex::number(std::string(c)))));
       e.print_form=1; return e;
     }
     expr operator""_name(const char *c){
       return expr(qtl::op::name,std::string(c));
     }
     expr operator""_column(unsigned long long int i){
        std::stringstream s;
	s << i;
        return expr(qtl::op::column,s.str());
     }
   }
}
#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1+defined TEST_H
//using qtl::expr=optree<qtl::interval,intvec<lex::string>>;
qtl::expr e5(qtl::operation(qtl::op::lit,qtl::interval(5)));
qtl::expr e2(qtl::operation(qtl::op::lit,qtl::interval(2)));
qtl::expr e2p5(qtl::op::plus,{e5,e2});
qtl::expr e2t5(qtl::op::multiplies,{e5,e2});
qtl::expr e(qtl::op::minus,{e2t5,e2p5});
qtl::expr _e(qtl::op::negate,{{e}});
int main(){
#if 0
    std::cout << e.recurse<&qtl::operation<long>::eval>() << std::endl;
#elif 0
    //std::cout << e.recurse<&decltype(e)::eval>(0) << std::endl;
    //    std::cout << e.recurse<&qtl::operation<long>::eval>() << std::endl;
    std::cout << e.eval() << std::endl; 
    std::cout << e.recurse<&qtl::expr<long>::eval>() << std::endl;
    std::cout << e.recurse<&decltype(e)::eval>() << std::endl;
    //    std::cout << e.recurse<&(e.eval)>() << std::endl;
    std::cout << (long)e << std::endl;
    std::cout << e.re()  << std::endl;
#else
std::cout << e2.stringify() << std::endl;
exit(0);
std::cout << e.eval() << std::endl;
std::cout << e.stringify() << std::endl;
#endif

    //    std::cout << operator+(1,2) << std::endl;
          std::cout << std::operator+(std::string("a"),std::string("b")) << std::endl;

	  //          std::cout << std::operator+(1.2,2.3) << std::endl;
	  //	  std::cout << (1).std::operator+(2) << std::endl;
	  //          std::cout << std::string("a").operator+(std::string("a"),std::string("b")) << std::endl;

	  //	  std::cout << e.inorder(&decltype(e)::evalit ) << std::endl;
	  //	  std::cout << e.traverse(&decltype(e)::evalit ) << std::endl;

	  int x=1;
#ifdef __clang__
#define π M_PI // g++ error: macro names must be identifiers
#define π M_PI // g++ error: macro names must be identifiers
//#define  …  U342_200_246
#define º degree // g++ error: macro names must be identifiers  
	  //#define ⋯  uU+22EF
	    //	    int x…=0;  error: non-ASCII characters are not allowed outside of literals and identifiers

	  //	  int ∞=0; /*∞*/ // non-ASCII characters are not allowed outside of literals and identifiers
	    //	  int \U00e2889e=0; /*∞*/ // expected unqualified-id

	    //#define § section
	    //#define \U00e2889e xx  error: macro name must be an identifier
	    //	  int \U00e28baf/*⋯*/=0;
	    //	    int \u03C0 = 3;
#define ω omegaU+03C9 cf 89
#endif
#define \u03c9 ω omegaU+03C9 cf 89 // clang warning: 'ω' macro redefined 
#ifdef __clang__
#define ¨ U+00A8 DIAERESIS
#define ª U+00AA FEMININE ORDINAL INDICATOR
#define ¯ U+00AF MACRON
#define ˈ U+02C8 MODIFIER LETTER VERTICAL LINE
#define ᐞ U+141E CANADIAN SYLLABICS GLOTTAL STOP
#define ⁔ U+2054 INVERTED UNDERTIE
#define ₍ U+208D SUBSCRIPT LEFT PARENTHESIS
#define ₎ U+208E SUBSCRIPT RIGHT PARENTHESIS
#endif
// (g++ rejects the extended character in this macro name even in a skipped #ifdef, so it is a comment; nothing used it)
//#define \uFE5F ﹟                    ⟺
//#define ⟺	 U+27FA
//#define \u27FA LONG LEFT RIGHT DOUBLE ARROW
   //#define  ﹌   U+FE4C
#ifdef __clang__
  //	  /*
#define ð U+100B7 LINEAR B IDEOGRAM B176 TREE
	  //#define ð ð 
#define ð U+1F814 LEFTWARDS ARROW WITH EQUILATERAL ARROWHEAD  ð
//#define ð ðð
#endif
//#define \u2202 boundary
#define \u02da interor

	    //#define \u221E infinity
	    //#define \u29DE ⧞ INFINITY NEGATED WITH VERTICAL BAR
	    //#define \u29DD ⧝ TIE OVER INFINITY 
	    //#define \u267E ♾ PERMANENT PAPER SIGN
	    ///#define \u29DC ⧜ INCOMPLETE INFINITY
	    //#define \u00B1 ± PLUS-MINUS SIGN
	    //
	    //#define \u2213  minus-plus sign (∓) 
	    //#define ⋕ incomparable 
#define \u03B4 δ
#define \u1D5F ᵟ
	    //#define \u27e0  ⟠
#define \U0001d789 ð
#define \U0001d6db  ð
	    //#define \u2044 ⁄ Fraction slash
#define \u9650 é
//#define \u2300 null // error: macro name must be an identifier
//#define \u25CB ○ // error: macro name must be an identifier
//#define \u2193 ↓ // error: macro name must be an identifier
//#define \u22A5 ⊥ // error: macro name must be an identifier
//#define \u2349 ⍉ // error: macro name must be an identifier
//#define \u22A3 ⊣ // error: macro name must be an identifier
//#define \u22A2 ⊢ // error: macro name must be an identifier
}
#endif
