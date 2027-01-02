#pragma once
#include <chrono>
#include <filesystem>
#include <fstream>
#define HAVE_SPLIT_COUNTERS 1
#define HAVE_SPLIT_POLICY 1     // store::split_min_rows, split_waste_factor, split_vertex_rows   // tools/bench/mixed.cpp uses the split counters when they exist
#include <random>
//#define _LIBCPP_BEGIN_NAMESPACE_STD namespace std{
//#define _LIBCPP_END_NAMESPACE_STD }
#include "bounds.h"
#include "interval.h"
#include "out.h"
//#include <strstream>
#include "container.h"
#include "tree.h"
#include "recorder.h"
#include <cmath>
#include <functional>
//#include <optional>
#include <type_traits>
#include <typeinfo>
#include <unordered_set>
#include <cstddef>
#include <algorithm>
#include <variant>
#include "radix_map.h"
// Coroutines for C++20
#include <coroutine>
// using std::experimental::suspend_always=std::suspend_always;
#include "generator.h"
#include <sys/types.h>
#include <unistd.h>
#include "row.h"
#include "path.h"
#include "lattice.h"
#if 0
template<typename T>
  std::shared_ptr<T>::operator void*()const{
   return this->get();
  }
#endif
namespace qtl {
// NOELIDECOLUMN: defined in path.h, before it is first used
//class path;

// Phase2 C1: per-query traversal counters (ARCH §6/F10d observability).
// Same pattern as A1's warn_count (out.h) -- plain inline globals, always
// compiled, resettable from test code. Incremented at the four traversal
// sites in store::search_vertex / store::search_leaf (dedup_search calls
// search_vertex and adds no counted work of its own beyond what
// search_vertex/search_leaf already count). Printed under TRACE; read
// directly by test code (qtl::traversal_stats::...).
struct traversal_stats {
  // search_vertex() invoked (once per lattice vertex visited, leaf or interior).
  inline static unsigned long vertices_visited = 0;
  // interior vertex child pruned: re.admits(p2) == kleen::F before recursing.
  inline static unsigned long vertices_pruned = 0;
  // search_leaf() considered a row (called satisfies() on it).
  inline static unsigned long leaf_rows_evaluated = 0;
  // search_leaf() row satisfied the predicate and was co_yield-ed (before
  // dedup_search drops duplicates and rows outside the handle's prefix).
  inline static unsigned long rows_yielded = 0;
  // leaves returned whole because the predicate is T over the leaf's range (their rows are not
  // evaluated, so they are not counted in leaf_rows_evaluated), and the rows in them.
  inline static unsigned long leaves_accepted = 0;
  // leaves not read at all because the predicate cannot be T over the values the leaf holds
  inline static unsigned long leaves_skipped = 0;
  inline static unsigned long rows_accepted = 0;
  // leaves of which only a run of the sorted part was read, found by binary search on a bound on column 0 in the predicate (search_leaf, tree.h use_leaf_seek); the rows of the sorted
  // part that were not read (neither evaluated nor counted in leaf_rows_evaluated); and the rows of the unsorted tail, which are always read.
  inline static unsigned long leaves_sought = 0;
  inline static unsigned long tail_prefiltered = 0;   // tail rows of a sought leaf rejected by their column bytes, without being expanded or evaluated
  inline static unsigned long leaf_rows_skipped = 0;
  inline static unsigned long tail_merges = 0;        // leaves merged because a lookup prefiltered a long tail (store::tail_merge_rows) or by store::compact()
  inline static unsigned long leaf_tail_rows_read = 0;
  // COUNT: leaves counted without reading their rows (store::count_sink), and the rows counted so
  inline static unsigned long leaves_counted = 0;
  inline static unsigned long rows_counted = 0;
  static void reset(){
    leaves_counted = 0;
    rows_counted = 0;
    leaves_accepted = 0;
    leaves_skipped = 0;
    rows_accepted = 0;
    vertices_visited = 0;
    vertices_pruned = 0;
    leaf_rows_evaluated = 0;
    rows_yielded = 0;
    leaves_sought = 0;
    tail_prefiltered = 0;
    leaf_rows_skipped = 0;
    tail_merges = 0;
    leaf_tail_rows_read = 0;
  }
  static void print(std::ostream &os = std::cerr){
    os << "traversal_stats{vertices_visited=" << vertices_visited
       << ", vertices_pruned=" << vertices_pruned
       << ", leaf_rows_evaluated=" << leaf_rows_evaluated
       << ", rows_yielded=" << rows_yielded
       << ", tail_prefiltered=" << tail_prefiltered << ", leaves_sought=" << leaves_sought << ", leaf_rows_skipped=" << leaf_rows_skipped << ", tail_merges=" << tail_merges << ", leaf_tail_rows_read=" << leaf_tail_rows_read
       << ", leaves_accepted=" << leaves_accepted << ", rows_accepted=" << rows_accepted << "}\n";
  }
};

class store {
  /*
      usage:
      store data;
      auto rows=data[expr];  
      for( auto row:rows ){
        std::cout << row << '\n';
      }
      data[{"col0"}]={"col1","col2","col3"};
      data[{"col0","col1","col2","col3"]=nulptr;
     */
  using boundary_t = qtl::boundary_t;
public:
  using splits     = qtl::splits;
  using facets     = qtl::facets;
  using vertex     = qtl::vertex;
  using vertex_ptr = qtl::vertex_ptr;
  class lattice;
  class trie;
  using segment    = qtl::segment;
  using path       = qtl::path;

  using expr    = path::expr;
  using optexpr = path::optexpr;


  // confluence: intended to track DAG-shared subtrees — paths that converge on the
  // same splits structure (consensus via ^=: keep if both sides agree, clear if they
  // differ). Currently only read in debug/TRACE output; never influences control flow.
  // The adaptive-splitting scheme that would use it is not yet complete.
  static inline std::map<path,std::optional<std::vector<splits>>,path::lexicographical_less> confluence;

// Legacy iterator engine (kv, section, kve, stack, lattice::iterator, split(ki...)).
// Superseded by route() + search_vertex/search_leaf/split_leaf. Kept for reference only:
// it compiled with -DDTREE_LEGACY_ITERATOR until a leaf became a block (it takes
// pointers to a leaf's `rows`, which no longer exist) and is NOT maintained since.
// Nothing outside this fence uses it.
#ifdef DTREE_LEGACY_ITERATOR
#define BASE_T std::pair<path, std::shared_ptr<vertex>>
  class kv : public BASE_T , public std::enable_shared_from_this<kv> {
    using base_t = BASE_T;
#undef BASE_T
    using this_t = kv;

  public:
    using base_t::base_t;
    GET(path,0)
    GET(vertex,1)
    kv(const qtl::path &p)
      : base_t(p, root[p]){
      /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << "(" << p << ")" << '\n';)
     /**/NOTRACE(std::cerr << "this=" << this << '\n';)
     /**/NOTRACE(std::cerr << "path()=" << path() << '\n';)
     /**/NOTRACE(std::cerr << "vertex()=" << vertex() << '\n';)
    }
    //       #define BASE_T std::tuple<this_t *,facets::iterator>
    //       #define BASE_T std::tuple<std::shared_ptr<kv>,facets,facets::iterator>
    class iterator /*:public BASE_T*/
    {
      /* using base_t=BASE_T;*/
      /*#undef BASE_T*/
    public:
      //      kv* _r;
      std::shared_ptr<kv> _r;
      facets              _f;
      facets::iterator    _it;
      auto it()const{ return _it; }
      auto& it(){ return _it; }
      auto f(){
        return _f;
      }
      auto r()const{ return _r; }
      auto& r(){ return _r; }
      iterator(){
       /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
      }
    iterator(std::shared_ptr<kv> k)
        : _r(k)
        , _f(&(k->vertex()->divs()))
        , _it(_f.begin()){
	
       /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
       /**/NOTRACE(std::cerr << "this=" << this << '\n';)
       /**/NOTRACE(std::cerr << "k=" << k << " r()=" << r() << '\n';) ///
       /**/NOTRACE(std::cerr << "f=" << f() << '\n';)
       /**/NOTRACE(std::cerr << "it().d()=" << it().d() << '\n';)
       /**/NOTRACE(std::cerr << "it().it().base=" << it().it().base << '\n';)
       /**/NOTRACE(std::cerr << "r()=" << r() << '\n';)
       /**/NOTRACE(std::cerr << "r()->vertex()=" << r()->vertex() << '\n';)
      }
      auto operator*(){
        return *it();
      }
      auto operator++(){
	NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
        NOTRACE(std::cerr << it() << '\n';)
        ++it();
	NOTRACE(std::cerr << __FUNCTION__ << '=' << it() << '\n';)
	  //        if(it() == r()->vertex()->divs()[it().d()].end()){
	  // if(it() == it().end() ){
         /**/NOTRACE(std::cerr << "split()\n";)
	  //        }
        return *this;
      }
      auto operator=(nullptr_t n){
	NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
        it()=nullptr;
	return *this;
      }
      bool operator!=(const iterator &e)const{ return it()!=e.it(); }
      bool operator!=(nullptr_t n)const{
       /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
       /**/NOTRACE(std::cerr << "r()=" << /*(void*)*/ r() << '\n';)
       /**/NOTRACE(std::cerr << "r()->vertex():" << r()->vertex() << '\n';)
        assert(!r()->vertex()->is_leaf());
	NOTRACE(std::cerr << "return:" << (it() != n) << '\n';)
        return it() != n;
      }
      bool operator==(nullptr_t n)const{
        return !(*this != n);
      }
      auto end()const{ return nullptr; }
      // iterator operator=(const iterator &i){ return *this=i; } // infinite recursion
      inline auto& write(std::ostream &os=std::cout)const{
	os << "{" << it().d() << ":" << !it().it().first << ","<< it().it() << "," << !(it().it()!=nullptr)<<  "}";
	return os;
      }
    }; // end class kv::iterator
    friend std::ostream& operator<<(std::ostream &os, const iterator &o){
      o.write(os);
      return os;
    }
    auto begin(){
     /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
	NOTRACE( std::cerr << "vertex():" << vertex() << "\n"; )
	NOTRACE( std::cerr << "*vertex():" << *vertex() << "\n"; )
	//      NOTRACE( std::cerr << "*this:" ; this->write(); std::cerr << "\n"; )
      assert(!vertex()->is_leaf());
     /**/NOTRACE(std::cerr << "this=" << (void *)this << '\n';)
     /**/NOTRACE(std::cerr << "vertex().use_count()=" << vertex().use_count() << '\n';)
     /**/NOTRACE(std::cerr << "vertex().get()=" << (void *)vertex().get() << '\n';)

	auto ret = iterator( shared_from_this() );
     /**/NOTRACE(std::cerr << "this=ret.r()=" << /*(void*)*/ ret.r() << '\n';)
     /**/NOTRACE(std::cerr << "ret.r()->vertex().use_count()=" << ret.r()->vertex().use_count() << '\n';)
     /**/NOTRACE(std::cerr << "ret.r()->vertex().get()=" << (void *)ret.r()->vertex().get() << '\n';)
      return ret;
    }
    nullptr_t end(){
     /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
     /**/NOTRACE(std::cerr << "this=" << (void *)this << '\n';)
     /**/NOTRACE(std::cerr << "vertex().use_count()=" << vertex().use_count() << '\n';)
     /**/NOTRACE(std::cerr << "vertex().get()=" << (void *)vertex().get() << '\n';)
     /**/NOTRACE(std::cerr << "path()=" << path() << '\n';)
      assert(!vertex()->is_leaf());
      return nullptr; /*iterator(this,facets(vertex()->divs()).end());*/
    }
    auto this_p(){
      return this;
    }
    inline auto& write(std::ostream &os=std::cout )const{
	os << "{path="<<path()<<" *("<< vertex() << ")=" << *vertex() << "}"; 
	return os;
    }
    friend std::ostream& operator<<(std::ostream &os, const kv &o){
      o.write(os);
      return os;
    }
  }; // end class kv
  //     template<int i,typename T>
  //     inline auto getbase(T *t){ return std::get<i>(*(T::base_t*)t); }

#define BASE_T std::tuple<kv, int>
  class section : public BASE_T {
    using base_t = BASE_T;
#undef BASE_T
    using this_t = section;

  public:
    using base_t::base_t;
    auto kv(){
      return std::get<0>(*this);
    }
    auto i(){
      return std::get<1>(*this);
    }
#define BASE_T std::tuple<section *, facets::iterator>
    class iterator : public BASE_T {
      using base_t = BASE_T;
#undef BASE_T
    public:
      using base_t::base_t;
      auto v() const {
        return std::get<0>(*(base_t *)this);
      }
      auto &v(){
        return std::get<0>(*(base_t *)this);
      }
      auto it() const {
        return std::get<1>(*(base_t *)this);
      }
      auto &it(){
        return std::get<1>(*(base_t *)this);
      }
      auto operator*() const {
        return *it();
      }
      auto operator++(){
        /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
        return ++it();
      }
      auto operator!=(const iterator &i) const {
        return it() != i.it();
      }
      auto operator!=(nullptr_t n) const {
        return it() != v()->kv().end();
      }
      template<typename T>
      auto operator==(T t) const {
        return !(*this != t);
      }
    }; // end class section::iterator
  }; // end class section
#endif // DTREE_LEGACY_ITERATOR

  //#define BASE_T std::map<path, std::shared_ptr<vertex>,path::lexicographical_less,questrel::shared_memory_allocator<std::map<path,std::shared_ptr<vertex>>::value_type>>
// add a filter to a handle's predicate: both must hold
static inline void conjoin(path::optexpr &p, const qtl::expr &e){
  if( p.has_value() ){
    p = qtl::expr(qtl::op::logical_and, {p.value(), e});
  }else{
    p = e;
  }
}

#define BASE_T std::map<path, std::shared_ptr<vertex>, path::lexicographical_less>
  class lattice : public BASE_T {
    using base_t = BASE_T;
#undef BASE_T
  using lex_t=lex::vector<lex::tuple<path::lex_t,vertex::lex_t>>;
  std::optional<lex_t> buf;
  public:
    using base_t::base_t;
    base_t *m;
#if 1
  lattice():lattice((std::string)__BASE_FILE__){}
  lattice(std::string file_name){
     NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '(' << file_name << ")" << '\n';);
#if 0
    const char *map_file_name_c_str = (file_name + ".map").c_str();
    if (access(map_file_name_c_str, F_OK) == 0) { // file already exists
      questrel::shared_memory_allocator<base_t> a(map_file_name_c_str);
	m = a.get_root();
    } else { // file does not exist
      questrel::shared_memory_allocator<base_t> a(map_file_name_c_str);
	base_t *root = reinterpret_cast<base_t*>(a.allocate(sizeof(base_t)));
	a.set_root(root);
	m = new (root) base_t(a);
    }
    NOTRACE( std::cerr << "m=" << m << "\n"; )
	std::cerr << m->size() << ": " << m->max_size() << "\n"; 
    //    std::cerr << std::distance(m->begin(),m->end()) << "\n"; 
	for( auto x:*m ){
	     std::cerr << '{' << x.first << ", " << x.second  << "}" << '\n';
	}

    std::cerr << (*m)[{}] << "\n";
    (*m)[{}]= (*m)[{}];
	std::cerr << m->size() << ": " << m->max_size() << "\n"; 
	for( auto x:*m ){
	     std::cerr << '{' << x.first << ", " << x.second  << "}" << '\n';
	}
#endif
	m=&root;
  }
#endif

     base_t::mapped_type operator[](const path &p) const {
     /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '(' << p << ")const" << '\n';);
      auto v = (*m)[p];
      if(!v){
        NOTRACE(std::cerr << "!v\n";);
        v = std::make_shared<vertex>();
        NOTRACE(std::cerr << (void *)v.get() << '\n';)
        NOTRACE(std::cerr << *v << '\n';)
        //	   base_t::operator[](p)=v;
        (*m)[p] = v;
        NOTRACE(std::cerr << (void *)base_t::operator[](p).get() << '\n';)
        NOTRACE(std::cerr << *base_t::operator[](p) << '\n';)
      }
      NOTRACE(std::cerr << (void *)v.get() << '\n';)
      NOTRACE(std::cerr << *v << '\n';)
      return v;
    }
#if 1
    base_t::mapped_type &operator[](const path &p){
     /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '(' << p << ')' << '\n';);
      auto v = (*m)[p];
      if(!v){
        NOTRACE(std::cerr << "!v\n";);
        v = std::make_shared<vertex>();
       /**/NOTRACE(std::cerr << v << '\n';)
        //	   base_t::operator[](p)=v;
        (*m)[p] = v;
        NOTRACE(std::cerr << (void *)base_t::operator[](p).get() << '\n';)
        NOTRACE(std::cerr << *base_t::operator[](p) << '\n';)
      }
      NOTRACE(std::cerr << (void *)v.get() << '\n';)
      NOTRACE(std::cerr << *v << '\n';)
	return (*m)[p];
    }
#endif

#ifdef DTREE_LEGACY_ITERATOR
#if 1
#  define BASE_T std::tuple<std::shared_ptr<kv>, path::requirements>
    class kve : public BASE_T {
      using base_t = BASE_T;
#  undef BASE_T
      using this_t = kve;

    public:
      using base_t::base_t;
      auto k() const {
       /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
       /**/NOTRACE(std::cerr << "this=" << this << '\n';)
        return *std::get<0>(*this);
      }
      auto &k(){
       /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
       /**/NOTRACE(std::cerr << "this=" << this << '\n';)
        return *std::get<0>(*this);
      }
      auto ksp()const{
	return std::get<0>(*this);
      }
      auto v() const {
        return k().vertex();
      }
      auto req() const {
        return std::get<1>(*this);
      }
      auto& req(){
        return std::get<1>(*this);
      }
      //         auto end(){ return kv().r()->end(); }
      kve(const path &p, const path::requirements &r)
        : base_t( std::make_shared<kv>(p), r){
	 
      }
      //         #define BASE_T std::tuple<const kve *,kv::iterator>
      class iterator /*:public BASE_T*/
      {
        /*     using base_t=BASE_T; */
        /* #undef BASE_T */
      public:
        //     using base_t::base_t;
        std::shared_ptr<kve> _r; 
	std::shared_ptr<kv>  _kv;
        kv::iterator         _it;
        kleen                e;
	std::vector<splits> links;
        auto it()const{ return _it; }
        auto& it(){ return _it; }
        auto r()const{ return _r; }
        auto& r(){ return _r; }
        //	   auto index(){ return it().it().index(); }
        auto path()const{
          return r()->k().path();
        }
        auto begin(){
         /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
         /**/NOTRACE(std::cerr << "this==" << this << '\n';)
         /**/NOTRACE(std::cerr << "r()=" << /*(void*)*/ r() << '\n';)
         /**/NOTRACE(std::cerr << "r()->k().this_p()=" << r()->k().this_p() << '\n';)
         /**/NOTRACE(std::cerr << "&_kv=" << &_kv << '\n';)
          auto ret = _kv->begin();
         /**/NOTRACE(std::cerr << "ret.r()=" << /*(void*)*/ ret.r() << '\n';)
         /**/NOTRACE(std::cerr << "ret.k()=" << /*(void*)*/ ret.r() << '\n';)
         /**/NOTRACE(std::cerr << "ret.r()->vertex().use_count()=" << ret.r()->vertex().use_count() << '\n';)
         /**/NOTRACE(std::cerr << "ret.r()->vertex().get()=" << (void *)ret.r()->vertex().get() << '\n';)
          return ret;
        }
        auto end(){
         /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
         /**/NOTRACE(std::cerr << "this=" << (void *)this << '\n';)
         /**/NOTRACE(std::cerr << "r()=" << /*(void*)*/ r() << '\n';)
         /**/NOTRACE(std::cerr << "it().r()=" << /*(void*)*/ it().r() << '\n';)
         /**/NOTRACE(std::cerr << "it().r()->vertex().get()=" << (void *)it().r()->vertex().get() << '\n';)
         /**/NOTRACE(std::cerr << "it().r()->vertex().use_count()=" << it().r()->vertex().use_count() << '\n';)
          return r()->k().end();
        }

        iterator(){
         /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
	    
        }
        iterator(std::shared_ptr<kve> r)
          : _r(r)
          , _kv( r->ksp() )
          , _it(_kv->begin()){
	  /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << "(" << r << ")" << '\n';)
         /**/NOTRACE(std::cerr << "r=" << r << '\n';)
	    /**/NOTRACE(std::cerr << "r->req()=" << r->req() << '\n';)
         /**/NOTRACE(std::cerr << "*this=" << *this << '\n';)
         /**/NOTRACE(std::cerr << "r()=" <<  this->r() << '\n';)
          //     /**/NOTRACE( std::cerr << "&r->k()=" << &r->k() << '\n'; ) // error: taking the address of a temporary object of type 'qtl::store::kv' [-Waddress-of-temporary]
         /**/NOTRACE(std::cerr << "*_kv=" << *_kv << '\n';)
         /**/NOTRACE(std::cerr << "it().r()=" << /* (void*)*/ it().r() << '\n';)
          assert(it().r());
         /**/NOTRACE(std::cerr << "*it().r()->vertex():" << *it().r()->vertex() << '\n';)
	    //	    NOTRACE( std::cerr <<  "_r" << _r << '\n'; )
	    //	    NOTRACE( std::cerr <<  "_r->req():" << _r->req() << '\n'; )
	 NOTRACE( std::cerr << "path():" << path() << "\n"; );

	  NOTRACE( std::cerr <<  "confluence[" << path() << "]=" << confluence[path()] << "\n"; )
{
  //TRACE( std::cerr << "confluence:" <<  confluence << '\n'; )
	    //  static std::map<std::string,std::string> mss;
	    //   TRACE( std::cerr << "std::map<std::string,std::string>:" <<  mss << '\n'; )
	    //  static std::map<int,int> mii;
	    //   TRACE( std::cerr <<  mii << '\n'; )
	    //     static std::map<std::vector<int>,std::vector<int>> mvivi;
	    //   TRACE( std::cerr <<  mvivi << '\n'; )
	    //   static  std::map<store::path,std::vector<splits>> mpvs;
	    //   TRACE( std::cerr << "std::map<path,std::vector<splits>>:" <<  mpvs << '\n'; )

     //     static  std::map<splits,store::path> msp;
     //   TRACE( std::cerr << "std::map<path,std::vector<splits>>:" <<  msp << '\n'; )

     //   static  std::map<store::path,splits> mps;
     //   TRACE( std::cerr << "std::map<path,splits>:" <<  mps << '\n'; )

     //     static  std::map<std::vector<splits>,splits> mvss;
     //   TRACE( std::cerr << "mvss:" <<  mvss << '\n'; )
 }
	  TRACE( std::cerr << "confluence:" <<  confluence << '\n'; )
	    satisfy();
	  // links= it().
        }
        //	   iterator(const kve &r):base_t(&r,r.k().begin()){
        //	    /**/NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
        //           }
        iterator(const qtl::path &p, const path::requirements &r)
          : iterator(std::make_shared<kve>(p, r)){
         /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << "(" << p << "," << r << ")" << '\n';)
         /**/NOTRACE(std::cerr << "this=" << this << '\n';)
         /**/NOTRACE(std::cerr << "r()=" << this->r() << '\n';)
	 /**/NOTRACE(std::cerr << "r()->req*(=" << this->r()->req() << '\n';)
        }
#  if 0
	   auto operator=(const iterator&i){
	    /**/NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
                *(base_t*)this=i;
                std::get<0>(*(base_t*)this)=std::get<0>(i);
                std::get<1>(*(base_t*)this)=std::get<1>(i);
	   }
#  endif
         void satisfy(){
         TRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
	  NOTRACE( std::cerr <<  "r()" << r() << '\n'; )
	 NOTRACE( std::cerr << "r()->req():" << r()->req() << '\n'; )
	   TRACE( std::cerr << "path():" << path() << '\n'; )
	   while( it()!=it().end() && (path() + *it()).satisfies(r()->req()) == kleen::F ){
	     TRACE( std::cerr << "skip " << *it() << '\n'; )
	     ++it();
           }
	   NOTRACE( if( it()!=it().end() ){ std::cerr << "satisfied:" << *it() << "\n"; } )
	   NOTRACE( if( it()==it().end() ){ std::cerr << "satisfy:end()" << "\n"; } )
	 }
         auto operator++(){
         /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
	  ++it();
	  satisfy();
	  if( it() != it().end() ){
           /**/NOTRACE(std::cerr << "split()\n";)
          }
	NOTRACE(std::cerr << __FUNCTION__ << '=' << *this << '\n';)
          return *this;

        }
          auto operator*(){
          return *it();
        }
	bool operator!=(const iterator &e)const{ return it()!=e.it(); }
        template<typename E>
        bool operator!=(E e)const{
         /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
         /**/NOTRACE(std::cerr << "this=" << (void *)this << '\n';)
         /**/NOTRACE(std::cerr << "r()=" << /*(void*)*/ r() << '\n';)
         /**/NOTRACE(std::cerr << "r()->v().use_count()=" << r()->v().use_count() << '\n';)
         /**/NOTRACE(std::cerr << "r()->v().get()=" << (void *)r()->v().get() << '\n';)
         /**/NOTRACE(std::cerr << "it().r()=" << /*(void*)*/ it().r() << '\n';)
          assert(it().r());
         /**/NOTRACE(std::cerr << "it().r()->vertex().get()=" << (void *)it().r()->vertex().get() << '\n';)
         /**/NOTRACE(std::cerr << "it().r()->vertex().use_count()=" << it().r()->vertex().use_count() << '\n';)
         /**/NOTRACE(std::cerr << "it().r()->path()=" << it().r()->path() << '\n';)
          return it() != e;
        }
        template<class E>
        bool operator==(const E &e)const{
          return !(*this != e);
        }
        iterator(const iterator &) = default;
        iterator &operator=(const iterator &other) = default; // lldb error: call to implicitly-deleted copy constructor of 'qtl::store::lattice::kve::iterator'
        //copy constructor of 'iterator' is implicitly deleted because field '_it' has a deleted copy constructor
        //copy constructor of 'iterator' is implicitly deleted because base class 'std::__1::tuple<int, qtl::store::splits::iterator>' has a deleted copy constructor
        //copy constructor is implicitly deleted because 'tuple<int, qtl::store::splits::iterator>' has a user-declared move assignment operator
     	inline std::ostream &write(std::ostream &os=std::cout )const{
	  os << "{"<< path()<< ",";
	  if( it()==_r->k().end() ){
  	    os << "end()";
 	  }else{
	    os << *it();
	  }
	  os << "}";
	  return os;
        }
      }; // end class kve::iterator
      friend std::ostream &operator<<(std::ostream &os, const iterator &o){
	o.write(os);
        return os;
     }

#  if 1
      iterator begin(){
       /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
       /**/NOTRACE(std::cerr << "this=" << (void *)this << '\n';)
       /**/NOTRACE(std::cerr << "v().use_count()=" << v().use_count() << '\n';)
       /**/NOTRACE(std::cerr << "v().get()=" << (void *)v().get() << '\n';)
        //	     auto it=iterator(this); ///
        iterator it(std::shared_ptr<kve>(this));
       /**/NOTRACE(std::cerr << "&it=" << (void *)&it << '\n';)
       /**/NOTRACE(std::cerr << "it.r()=" << /*(void*)*/ it.r() << '\n';)
       /**/NOTRACE(std::cerr << "it.it().r()=" << /*(void*)*/ it.it().r() << '\n';)
       /**/NOTRACE(assert(it.it().r());)
       /**/NOTRACE(std::cerr << "it.it().r()->vertex().get()=" << (void *)it.it().r()->vertex().get() << '\n';)
       /**/NOTRACE(std::cerr << "it.it().r()->vertex().use_count()=" << it.it().r()->vertex().use_count() << '\n';)

        if(it != it.end() && (path() + *it).satisfies(req()) == kleen::F){
          ++it;
        }
        return it;
      }
#  endif
      std::ostream & write(std::ostream &os)const{
	os << "{/*k:*/" << k() << ", req:" << req() << "}";
        return os;
      }
      friend std::ostream &operator<<(std::ostream &os, const kve &o){
	o.write(os);
        return os;
     }      
    }; // end class kve
#endif
//#if 1
#define BASE_T std::vector<kve::iterator>
    class stack : public BASE_T {
      using base_t = BASE_T;
#undef BASE_T
    public:
      using base_t::base_t;
      std::shared_ptr<vertex> l;
      mutable path::requirements      predicate;
      class leaf {
      public:
        using iterator = range<rows>;
      };
      class branch {
      public:
        using iterator = kve::iterator;
      };
      leaf::iterator   li;
      //    mutable branch::iterator bi;
      mutable path p;
      //	 auto index(){ return base_t::back().index(); }
      auto it()const{ 
	if( empty() ){
             NOTRACE( std::cerr << __PRETTY_FUNCTION__ << " empty()\n"; )
              return branch::iterator();
        }
        return back();
      }
      auto& it(){
	if( empty() ){
             NOTRACE( std::cerr << __PRETTY_FUNCTION__ << " empty()\n"; )
        }
	return back();
      }
      #if 0
      auto path()const{
	if( empty() ){ return p;}
        p=back().path();
	return back().path();
      }
      #endif
      auto path()const{
	return p;
      }
      auto& path(){
	return p;
      }
      auto path(const qtl::path &p){
	path()=p;
	l=root[path()];
	return l;
      }
      auto req0()const{
	return predicate;
      }
      auto req()const{
	if( empty() ){
	  NOTRACE( std::cerr << __PRETTY_FUNCTION__ << " empty()\n"; )
            return predicate;
        }else{
	  //predicate=it().r()->req();
          return it().r()->req();
	}
      }
      auto& req(){
	if( empty() ){
	  NOTRACE( std::cerr << __PRETTY_FUNCTION__ << " empty()\n"; )
            return predicate;
        }else{
	  //predicate=it().r()->req();
          return it().r()->req();
	}
      }
      bool is_leaf() const {
        return l->is_leaf();
      }
      auto leaf_it() const {
        assert(is_leaf());
        return li;
      }
      auto &leaf_it(){
        assert(is_leaf()); 
        return li;
      }
      bool push_back(const branch::iterator &b, bool e = false){
         TRACE(std::cerr << __PRETTY_FUNCTION__ << "(" << b << ", " << e << ") !" << empty() << "&&" << is_leaf() << '\n';)
	 TRACE( std::cerr << *this << "\n"; )
	   if( empty() ){
	     l=root[{}];
	     if( !is_leaf() ){
	       if(  b.it() != b.it().end() ){
		 NOTRACE( std::cerr << "root=" << root << '\n'; )
               }
	       assert( b.it() != b.it().end() );
	       base_t::push_back(b);
	       assert( b.it() != b.it().end() );
   	       NOTRACE( std::cerr << path() << " <- " << path() << "+" << *b.it() << '='; )
	       path() += *b.it();
	       l=root[path()];
	       NOTRACE( std::cerr << *this << '\n'; )
	       return true;
             }
	   }
           if( is_leaf() ){
	    NOTRACE( std::cerr << "leaf()\n"; )
	    leaf_it() = &(l->log());
            return false;
           }
	   NOTRACE( if( !empty() ){ std::cerr << "it():" << it() << "\n"; } ) //7404

   	  base_t::push_back( kve::iterator(p, req()) );

	   NOTRACE( std::cerr << "*this:" << *this << '\n'; )
	   NOTRACE( std::cerr << "b:"  << b << '\n'; )
	   NOTRACE(  std::cerr << b.it() << '\n'; ) 
	   assert( b.it() != b.it().end() );
	 NOTRACE( std::cerr << path() << " <- " << path() << "+" << *b.it() << '='; ) //7434
	   auto p=path()+*b.it();
	  NOTRACE( std::cerr << p << "\n"; )

	  NOTRACE( std::cerr << "l:" << l << " <- "; )
	    path(p);
	NOTRACE( std::cerr << l << "\n"; )

	assert(root[path()]==l);

        if(is_leaf()){
	  NOTRACE( if( is_leaf() ){ std::cerr << "li.r():" << li.r() << "\n";  } )
          leaf_it() = &(l->log());
	  TRACE( std::cerr << "leaf_it():"  << leaf_it() << "\n"; )
	  TRACE(std::cerr << "stack():" << *this << '\n'; )
          return false;
        } else {
          req()  = e ? path::requirements(req().prefix()) : req();
          NOTRACE( std::cerr << __LINE__ << " req(): " << req() << '\n'; );
  	//NOTRACE( std::cerr << __LINE__ << *this << '\n'; )
	  NOTRACE( std::cerr << "branch_it():"  << it() << "\n"; )
	  TRACE(std::cerr << "stack():" << *this << '\n'; )
          return true;
        }
      }
      leaf::iterator push_to_leaf(){	
	TRACE(std::cerr << __PRETTY_FUNCTION__ <<  '\n';)
	  //assert(root[path()]==l);
	while( !is_leaf() ){ 
	  if( it()==it().end() ){
	      NOTRACE( std::cerr << *this << "end()\n"; );
	      return nullptr;
	  }
	  NOTRACE(std::cerr << __LINE__ <<  '\n';)
  	  NOTRACE( std::cerr << *this << '\n'; )
  	  NOTRACE( std::cerr << l << '\n'; )
  	  NOTRACE( std::cerr << *l << '\n'; )
  	  NOTRACE( std::cerr << "it():" << it() << '\n'; )
  	  NOTRACE( std::cerr << "it().it()" << it().it() << '\n'; )
  	  NOTRACE( std::cerr << "it().it().it():" << it().it().it() << '\n'; )
  	  assert( it() != it().end() );
  	  NOTRACE( std::cerr << "*it()" << *it() << '\n'; )
          auto p=path() + *it();
  	  NOTRACE( std::cerr << p << '=' <<path() << "+" << *it() << '\n'; )
	  if( auto e=(p).satisfies(req()); e !=  kleen::F ){
	     NOTRACE(std::cerr << __LINE__ <<  '\n';)
	      l=root[p];
	      NOTRACE( std::cerr << "*l:" << l << '\n' << *l << "\n"; )
	      if( !is_leaf() ){
      	        base_t::push_back(/*bi = */kve::iterator(p, e==kleen::T?path::requirements(req().prefix()) : req()));
              }
              path()=p;
  	      //assert(root[path()]==l);
  	      //assert( it() != it().end() ); // fail
	  }else if( it()!=it().end() ){
	    NOTRACE( std::cerr << "skip it():" << *it() << '\n'; );
	      ++it();
  	      //assert(root[path()]==l);
	    NOTRACE( std::cerr << "++it():" << *it() << '\n'; );
	    NOTRACE(std::cerr << __LINE__ <<  '\n';)
	   }else{
	    NOTRACE( std::cerr << __LINE__ << *this << "end()\n"; );
	      return nullptr;
          }
	}
	assert(root[path()]==l);
	leaf_it()=&(l->log());
	NOTRACE( std::cerr << "leaf_it():"  << leaf_it() << "\n"; )
        NOTRACE(std::cerr << "stack():" << *this << '\n'; )
	return leaf_it();
      }
      bool pop_back(){
	TRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
        if( empty() ){
	  NOTRACE(std::cerr << "assert failed !stack().empty()" << '\n';)
	  path()={};
          return false;
        }
	NOTRACE(std::cerr << *this << '\n'; )
	NOTRACE( std::cerr << "it:{" << it()  << " <- "; ) 
        base_t::pop_back();
        if( empty() ){
	  path({});
	  NOTRACE( std::cerr << "empty()}\n"; ) 
          return false;
        }
	NOTRACE( std::cerr << it() << "}\n"; );
	  NOTRACE( std::cerr << "it().it().r():" << it().it().r()  << "\n"; )	  
	  NOTRACE( std::cerr << "it().it().r()->vertex():" << it().it().r()->vertex()  << "\n"; )	  
	  NOTRACE( std::cerr << "*it().it().r()->vertex():" << *it().it().r()->vertex()  << "\n"; ) 

	  NOTRACE( std::cerr << "l:{" << l  << " <- "; ) 
        l         = it().r()->v();
	  TRACE( std::cerr << l  << "}" << '\n'; ) 

	  NOTRACE( std::cerr << "*it().it().r()->vertex():" << *it().it().r()->vertex()  << "\n"; ) 
	  NOTRACE( std::cerr << "path():" << path() << "\n"; )
       return true;
      }
      std::optional<leaf::iterator> operator++(){
	  TRACE(std::cerr << __PRETTY_FUNCTION__ << '\n'; )
	if( empty() ){ return {}; }

	while( it() == it().end() /*|| is_leaf()*/ ){
	  NOTRACE(std::cerr << "it():" << it() << " is_leaf():" << is_leaf() << '\n'; )
	  NOTRACE( std::cerr << "it().it():"  << it().it() << '\n');
  	  NOTRACE( if( it() == it().end() ){ std::cerr << "end()\n"; }else{ std::cerr << *it() << '\n'; } )
          pop_back();
	  NOTRACE( if( !empty() ){ std::cerr << "it():"  << it() << '\n'; }else{  std::cerr << "it(): empty()" << "\n"; } )
	  NOTRACE( if( empty() || it() == it().end() ){ std::cerr << "end()\n"; }else{ std::cerr << *it() << '\n'; } )
	  if( empty() ){ return {}; }

       }
       NOTRACE( std::cerr << "is_leaf():" << is_leaf() << '\n'; );
       NOTRACE( std::cerr << "*l:" << *l << '\n'; );
       NOTRACE( std::cerr << "it()!=it().end() : " <<  std::boolalpha << (it() != it().end())  << '\n'; )
       if( empty() || it()==it().end() ){ 
	   NOTRACE( std::cerr << "end(" << size() << ")\n"; ); 
	   return {};
       }else{
	   NOTRACE( std::cerr << *it() << ")\n"; ); 
       }
       NOTRACE( std::cerr << "path():" << path() <<  "\n"; )
	 
       TRACE( std::cerr << "it():" << it() << '\n'; ) 
       TRACE( std::cerr << "it()!=it().end() : " <<  std::boolalpha << (it() != it().end())  << '\n'; )
       ++it();
       TRACE( std::cerr << "++it():" << it() << '\n'; )
       TRACE( std::cerr << "it()!=it().end() : " <<  std::boolalpha << (it() != it().end())  << '\n'; )

       if( it()==it().end() ){
	 return operator++();
       }
       //push_back(*it());
       TRACE( std::cerr << "path():" << path() <<  " <- "; )
       path() = it().path() + *it();
       TRACE( std::cerr << path() << "=" << it().path() << " + " << *it() << "\n"; )
       l      = root[path()];
      
       push_to_leaf();
      
       if( it()!=it().end() ){
	 return leaf_it();
       }
       return operator++();
      }
      inline auto& write(std::ostream &os=std::cout )const{

	os << "path=" << path() << '\n';
        TRACE( os << "ptr<vertex>:" << l << '\n'; )
	if( l ){ os << "*vertex=" << *l << '\n'; }
	if( is_leaf() ){
	  os << "leaf::iterator=" << leaf_it() << '\n';
        }else if( stack().size() ){
	  os << "branch::iterator=" << it() << '\n';
        }
	os << "stack: size()=" << size() ;
        if( size() > 1 ){ os << ": {\n"; }
	for( auto x:*(base_t*)this ){
	  os << /*x.path() << ":" <<*/ x << "\n";
        }
        if( size()>1 ){ os << "}//stack"; }
	os << "\n";
	return os;
      }
      friend std::ostream& operator<<(std::ostream &os, const stack &o){
	o.write(os);
        return os;
     }

    }; // end class stack

#define BASE_T std::tuple<stack,  range<rows>>
    class iterator : public BASE_T {
      using base_t = BASE_T;
#undef BASE_T
    public:
      using base_t::base_t;
      // Adaptive trie restructuring (database cracking):
      // pass/fail accumulate O(log²(n)) samples of rows seen by this query.
      // On each leaf exhaustion, split() inspects these samples to find a
      // boundary that separates pass from fail rows, then calls split(ki,i,b)
      // to add a new trie node — improving future queries on the same data.
      // The split optimisation is not yet complete; split() currently only
      // collects candidates without committing (see choosesplit / partcount).
      mutable sample<row>pass;
      mutable sample<row> fail;
      //qtl::tree::optree::hints mutable hints;
      auto stack() const {
        return std::get<0>(*this);
      };
      auto &stack(){
        NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
        return std::get<0>(*this);
      };
      auto v() const {
        return stack().l;
      };
      auto it() const { // leaf iterator
        return std::get<1>(*this);
      };
      auto &it(){
        NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
        return std::get<1>(*this);
      };
      auto req() const {
        return stack().req();
      }
      auto path()const{
        return stack().path();
      }
      /*std::vector<lex::string>*/ auto operator*(){
       NOTRACE(std::cerr << __PRETTY_FUNCTION__ << stack().predicate << '\n';)

	  assert( it()!=it().end() );

	auto ret=(*it()) + path();
       	while( ret.size() && ret.back()== nullptr/* "\0xff\0xff\0xff"*/ ){ ret.pop_back(); }
        return ret;
      }

      //    iterator(nullptr_t p){}

    iterator(const path::requirements &r, bool lval=false) :  base_t({}, {}){
	/**/TRACE(std::cerr << __PRETTY_FUNCTION__ << "(" << r << ")" << '\n';)
       /**/NOTRACE(std::cerr << (void *)root[{}].get() << '\n';)
        //auto p=root[{}];
	  //TRACE(std::cerr << "p.get()=" << (void *)p.get() << '\n';)
	  stack().path({});
	  NOTRACE( std::cerr << "stack().path()" << stack().path() << "\n"; )
	  NOTRACE( std::cerr << "*root[" << path() << "]:" << *root[path()] << "\n"; )
	  NOTRACE( std::cerr << "*stack().l" << *stack().l << "\n"; )
        //stack().l         = root[stack().path()];
	    stack().req() = r;  // 7290
        stack().predicate = r;
	//TRACE( std::cerr << "stack().req():" << stack().req() << "\n"; );
       /**/NOTRACE(std::cerr << stack().l << '\n');
        //TRACE(std::cerr << "p.get()=" << (void *)p.get() << '\n';)
	/**/NOTRACE(std::cerr << stack().l << " -> " << *(stack().l) << '\n');
        assert(stack().l);

        while(!stack().is_leaf()){
          NOTRACE( std::cerr << __LINE__ << " r:" <<r );
	  NOTRACE( std::cerr << "*root[" << path() << "]:" << *root[path()] << "\n"; ) // 7291. 7359
	  NOTRACE( std::cerr << "stack().path()" << stack().path() << "\n"; )
	  NOTRACE( std::cerr << "*stack().l" << *stack().l << "\n"; )
          NOTRACE( std::cerr << kve::iterator(path(), r) << '\n'; )
	    stack().push_back(kve::iterator(stack().path(), r)); // 7393
        }

       /**/NOTRACE(std::cerr << (void *)&(stack().l->log()) << '\n';)
       NOTRACE(std::cerr << (stack().l->log()) << '\n';)
        it() = &(stack().l->log());
	NOTRACE( std::cerr << "stack().req():" << stack().req() << "\n"; );
	if( !lval ){
	  while( !stack().empty() && it()==it().end() ){
	     NOTRACE( std::cerr << __LINE__ << " end()" << '\n'; )
	     it()=(++stack()).value_or(nullptr);
	  }
	  TRACE(
             if( it()!=it().end() ){
	       std::cerr << "(" << path() << " + " << *it() << " = " << (path() + *it()) << ").satisfies(" << stack().req() << ")" << '\n';
             }
           )
	  if(it() != it().end() && (path() , *it()).satisfies(stack().req0()) != kleen::T){
	    fail.push_back(*it());
	    TRACE( std::cerr << "fail(" << *it() << ")\n"; )
            ++*this;
          }{
	    if( it() != it().end() ){
	      TRACE( std::cerr << "else pass(" << *it() << ")\n"; );
	      pass.push_back(*it());
	    }{
	      TRACE( std::cerr << "else end(" << ")\n"; );
	    }
	  }
	}else{
	  TRACE( std::cerr << "elsif( lval )" << "\n"; )
        }
       /**/NOTRACE( std::cerr << "it().r():" << (void *)it().r() << '\n';)
    }
    iterator operator++(){
        NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
        while(1){
	  NOTRACE( std::cerr << "it():" << it() << "\n"; )
	  assert( it()!=it().end() );
	  ++it();
	  NOTRACE( std::cerr << "++it():" << it() << "\n"; ) // ++it():{0x606000003638,end()}
          NOTRACE( std::cerr << "it() == it().end():" << (it() == it().end()) << '\n'; )
	while( it()==it().end() ){
	  TRACE( std::cerr << "stack().size() : " << stack().size() << '\n'; )
	    split(*this); //
	  pass.clear(); fail.clear();
	  NOTRACE( std::cerr << "stack().size() : " << stack().size() << '\n'; )
	    if( stack().empty() ){
              return *this;
	    }
	  it()=(++stack()).value_or(nullptr);
	  NOTRACE( std::cerr << it().r() << "->begin()" << &it().r()->begin()[0]<< "->end()" << &it().r()->end()[0] << ",end()-it()=" << it().end()-it().it() << "\n"; )

	  NOTRACE( std::cerr << "stack().size() : " << stack().size() << '\n'; )  // leaf_it():{0x6060000036f8,end()} // stack().size() : 1
	    if( stack().empty() ){
	      it()=nullptr;
              return *this;
	    }
        }
	assert( it()!=it().end() ); 
	TRACE( std::cerr << it() << '\n'; )
	if( (path() , *it()).satisfies(stack().req0()) != kleen::T){
          fail.push_back(*it());
	  TRACE( std::cerr<<"fail(" << *it() << ")\n"; )
	    //   return ++*this;  // // //
        } else {
	  TRACE( std::cerr<<"pass(" << *it() << ")\n"; )
          pass.push_back(*it());
          return *this;
        }
	}
      }
      bool operator!=(nullptr_t n){
	NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
        NOTRACE( std::cerr << stack().size() << ":"<< it().end()-it().it() << '\n'; )
        return !stack().empty() || it() != it().end();
      }
      auto end()const{ return nullptr; }
      inline auto &write(std::ostream &os=std::cout)const{
	if( it() == it().end() ){
	  os << "end()";
	}else{
	  os << *it();
	}
	return os;
      }
      friend std::ostream &operator<<(std::ostream &os, const iterator &o){
        o.write(os);
        return os;
      }
    }; // end class lattice::iterator;
#endif // DTREE_LEGACY_ITERATOR
    //#endif

    operator lex_t()const{
      TRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
      lex_t ret;
      std::vector<lex::tuple<path::lex_t,vertex::lex_t>>r;
      //      for( auto x:*this ){
      for( auto x:*m ){
	path::lex_t p=x.first;
	vertex::lex_t v=*x.second;;
	TRACE( std::cerr << "[" << p << "]" NOTRACE( << " = " << v ) << "\n"; );
	lex::tuple<path::lex_t,vertex::lex_t>l{p,v};
        NOTRACE( std::cerr << "l:" << l << '\n'; )
	TRACE( std::cerr << l.size() << "\n"; )
	r.push_back(l);
      }
      ret=r;
      return ret;
    }
  lattice(const base_t& b):base_t(b){  }
  lattice(const lex_t& t){
      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << t << ")" << '\n'; )
      std::vector<lex::tuple<path::lex_t,vertex::lex_t>>v;
      base_t b;
      //      lex::vector<lex::string>lvls=t;
      std::vector<lex::tuple<path::lex_t,vertex::lex_t>>svls=t;
      //      v=t; 
      for( auto x:svls ){
        NOTRACE( std::cerr << "x=(" << qtl::type_name<decltype(x)>() << ")" << x << '\n'; )
	  lex::tuple<path::lex_t,vertex::lex_t> lt=x;
          NOTRACE( std::cerr << "lt=" << lt << '\n'; )
	  std::tuple<path::lex_t,vertex::lex_t> st=lt; 
          NOTRACE( std::cerr << "std::get<0>(st)._this.__size" << std::get<0>(st)._this.size() << '\n'; )
          NOTRACE( std::cerr << "st=" << "{" << std::get<0>(st) << "," << std::get<1>(st) << "}" << '\n'; )
          auto [lp,lv]=st;
	  NOTRACE( std::cerr << "[(" << qtl::type_name<decltype(lp)>() << ")" << lp << ",(" << qtl::type_name<decltype(lv)>() << ")" << lv << "]\n"; )
	  path p=lp;
	  if( lv._this.data()[0]=='f' ){
	    auto a=1;
	  }
	  vertex v=lv;
          NOTRACE( std::cerr << "{p,v}:" << "{" << p << "," << v << "}" << '\n'; )
	  auto sv=std::make_shared<vertex>(std::move(v));   // a loaded leaf's bytes are moved, not copied again
	  b[p]=sv;
      }   
      //      NOTRACE( std::cerr << r << '\n'; )
      *this=b;
    }
    inline std::ostream &write(std::ostream &os=std::cout, int indent = 0)const{
      os << *(base_t *)this;
      return os;
    }
     void save(const std::string &f="store.dat"){
       //TRACE(
       std::cerr << __PRETTY_FUNCTION__ << "(" << f << ")" << '\n';
       //)
     std::ofstream o(f, std::ios::binary);
     NOTRACE( std::cerr << "*this="<< *this << '\n'; )
     NOTRACE( std::cerr << "*m=" << *m << '\n'; )
       auto l=(lex_t)*this;
       //       auto l=(lex_t)*m;
     NOTRACE( std::cerr << "l=" << l << '\n'; )
       auto s=lex::string::_string(l); // the encoded bytes: converting would decode them
     NOTRACE( std::cerr << "s=" << qtl::visible(s) << '\n'; )
       //       auto v=(std::string_view)l;
       //     NOTRACE( std::cerr << "v=" << qtl::visible(v) << '\n'; )
     o.write(s.data(),s.size());
    }
    void get(const std::string &f="store.dat"){
      //NOTRACE(
      std::cerr << __PRETTY_FUNCTION__ << "(" << f << ")" << '\n';
      //)
       std::ifstream i(f, std::ios::binary | std::ios::ate);
     //     std::streambuf sb;
     //     std::stringbuf sb;
     //     std::basic_streambuf<char> sb;
     // i>>sb;
     i.seekg(0,std::ios_base::end);
     //i.seekg(0,std::istringstream::end);
     auto size=i.tellg();
     std::cerr << "size=" << size << "\n";
     if( size<=0 ){
       *(base_t*)this=lattice();
       //std::cerr << __LINE__ << '\n';
       return;
     }
     std::string s1(size,'\0');
     i.seekg(0,std::ios_base::beg);
     //i.seekg(0,std::istrstream::beg);

     //      std::cerr << __LINE__ << '\n';
     i.read(s1.data(),size);
     NOTRACE( std::cerr << "s1:" << qtl::visible(s1) <<  '\n';  )
       //      std::cerr << __LINE__ << '\n';
     auto r=(lex::raw)s1;
     //      std::cerr << __LINE__ << '\n';
     NOTRACE( std::cerr << "r:" << qtl::visible(r) <<  '\n';  )
       buf=(lex_t)r;
     //*(base_t*)this=lattice(*buf);
     //      std::cerr << __LINE__ << '\n';
       *(base_t*)m=lattice(*buf);
       // std::cerr << __LINE__ << '\n';
       NOTRACE( std::cerr << *this << '\n'; )
	 if( NOTRACE(1+)0 ){
	   std::string b=(std::string)*buf;
	   std::string s2=(std::string)(lex_t)*this;
           if( s2!=b ){
	     std::cerr << "*this" << *this << '\n';
             std::cerr << "buf:" << qtl::visible((std::string)*buf) <<  '\n'; 
	     std::cerr << "s2:" << qtl::visible(s2) << '\n';
           }
	   assert(s2==(std::string)*buf);
	 }
    }

  }; // end class lattice;
  friend std::ostream &operator<<(std::ostream &os, const lattice &o){
    for( auto x:*(o.m) ){
      os << "{" << x.first << " -> " << x.second << "},\n";
    }
    return os;
  }

  static inline lattice root;

  static inline std::shared_ptr<class lattice> rp = std::make_shared<class lattice>(root);

  friend std::ostream &operator<<(std::ostream &os, const store &o){
    //    o.rp.get()->write(os);
    root.write(os);
    return os;
  }
  void clear(){
    root.clear();
  }

#if 1
  template<class Set>
  static std::optional<boundary_t> partcount0(int i, const sample<row> &p, const sample<row> &f, const Set &B){
    TRACE( std::cerr << __PRETTY_FUNCTION__ << "(\n" << i << ","  << p << ",\n" << f << "," << B << ")" << '\n'; )

    if( p.empty()||f.empty() ){ return {}; }
    std::optional<boundary_t> ret;
    int                       p0 = -1, p1;
    int                       f0, f1;
    boundary_t b0;
    // want all pass on one side, at least one failure on the other sidr
    for(auto b : B){
      auto lt = [b, i](const row &r){ return r.size()<=i || r[i] < b; };
      p1      = std::count_if(p.begin(), p.end(), lt);
      f1      = std::count_if(f.begin(), f.end(), lt);
      if( p1==0 && f1>0 ){  // some fail | all pass
        TRACE(std::cerr << p1 << "," << f1 << "," << b << '\n'; )
	b0=b; // possible higher bound
        p0=p1;
        f0=f1;
      }
      if( p0 == 0 && p1 > 0 ){
	ret = b0; // highest possible low bound
        TRACE(std::cerr << p0 << "," << p1 << "," << f1 << "," << b << '\n';)
        p0=p1;
      }
      if( p1 == p.size() && f1 < f.size() ){ // all pass | some fail
        TRACE(std::cerr << p1 << "," << f1 << "," << b << '\n';)
        if( p0<=0 || f0 < f.size() - f1 ){ // if no low bound or high bound isolates more failures
          ret = b;  // lowest possible high bound
        }
        break;
      }
    }
    TRACE( if( ret ){ std::cerr << *ret << '\n'; } )
    return ret;
  }
  template<class Set>
  static std::tuple<int,boundary_t> partcount(int i, const sample<row> &p, const sample<row> &f, const Set &B){
    TRACE( std::cerr << __PRETTY_FUNCTION__ << "(\n" << i << ","  << p << ",\n" << f << "," << B << ")" << '\n'; )
    std::tuple<int,boundary_t> ret={-1,{}};
    using val_t=std::remove_cv_t<std::remove_reference_t<decltype((*p.begin())[i])>>;
    if( p.empty()||f.empty() ){ return ret; }
    std::vector<val_t> pi;
    std::vector<val_t> fi;
    fi.reserve(f.size());
    for( auto x:f ){
      if( i<x.size() ){ fi.push_back( x[i] ); }
    }
    if( f.size()<=0 ){ return ret; }
    pi.reserve(p.size());
    for( auto x:p ){
      if( i<x.size() ){ pi.push_back( x[i] ); }
    }
    std::vector<decltype(pi.begin())>pp;
    std::vector<decltype(fi.begin())>fp;
    pp.reserve(B.size());
    fp.reserve(B.size());
    TRACE( std::cerr << pi.size() << ":" << fi.size() << "\n"; )
    for( auto b:B ){
      auto bp=[b](val_t x){ return x<b; };
      pp.push_back(std::partition(pp.empty()?pi.begin():pp.back(),pi.end(),bp));
      fp.push_back(std::partition(fp.empty()?fi.begin():fp.back(),fi.end(),bp));
      NOTRACE( std::cerr << b <<":"<< pp.back()-pi.begin() << ":" << fp.back()-fi.begin() << "\n"; )
      if( pp.back()==pi.begin() && fp.back()!=fi.begin() ){
        ret={fp.back()-fi.begin(),b};
      }else if( pp.back()==pi.end() && fp.back()!=fi.end() ){
        if( std::get<0>(ret) < fi.end()-fp.back() ){
          ret={fi.end()-fp.back(),b};
        }
        break;
      }
    }
    TRACE( std::cerr << __FUNCTION__ << "=" << ret << '\n'; )
    return ret;
  }
#endif
  //     auto partcount(int i,const rows &p,const rows &f,const lex::string &s){
  //       return partcount(i,p,f,std::array<boundary_t,2>{{{s,infi},{s,supre}}});
  //     }

#ifdef DTREE_LEGACY_ITERATOR
  template<class Set>
  static std::optional<boundary_t> choosesplit(int i, const lattice::iterator &ki, const Set &B){
    TRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << i << "," << ki.stack().predicate.expr()->stringify() << "," << B << ")" << "\n"; );
    std::optional<boundary_t> ret;
    path p=ki.path();
    for(auto b : B){
     TRACE( std::cerr << b << "\n"; );
      auto s0= p + segment(i, interval({}, b)) ;
      auto s1= p + segment(i, interval(b,{})) ;
      auto l0=ki.stack().predicate.expr().admits(s0);
      auto l1=ki.stack().predicate.expr().admits(s1);
      TRACE( std::cerr << s0 <<":"<< l0 << ", " << s1 << ":"<< l1 << "\n"; );
    }
    return ret;
  }

  // Phase2 C2b.2b: split(ki) / split(ki, i, b) below are kept intact as the
  // upstream-reference (non-coroutine) implementation -- they are still the
  // path used by the insert-time `lattice::iterator` (lval=true bypasses
  // their trigger; see PHASE2_PLAN.md C1 findings). The coroutine query
  // engine (search_leaf) now calls the decoupled `split_leaf(...)` below
  // instead, which takes (lattice&, path, optexpr, pass, fail) in place of a
  // `lattice::iterator`. See split_leaf's own comment (after split(ki,i,b))
  // for exactly what carries over and what's simplified.
  static void split(const lattice::iterator &ki){
   TRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';);

    constexpr int threshhold = 2;
    if(ki.fail.size() <= threshhold){
      return;
    }
   TRACE(std::cerr << "ki.path():" << ki.path()<< '\n';);
   TRACE(std::cerr << "confluence[ki.path()]:" << confluence[ki.path()] << '\n';);

    auto hints=ki.req().expr()->hints();
    int i = 0;
#if 1
    auto p=ki.req().prefix();
    for(auto x : p )
#else // 
    for( auto x:ki.req().prefix() )
#endif
    {
      NOTRACE(std::cerr << "p:" << i << ":" << x << '\n';);
      hints[i].insert({x,infi});
      hints[i].insert({x,supre});
      ++i;
    }

    for(auto [i, x] : 
#if 0
     hints 
#else
         ki.req().expr()->hints() 
#endif
    ){
      NOTRACE(std::cerr << "hint:" << i << ":" << x << '\n';);
      if( i<ki.path().size() && ki.path()[i].is_point() ){ continue; }
      NOTRACE( choosesplit( i%ki.path(),ki,x); )
      NOTRACE( partcount0(i%ki.path(), ki.pass, ki.fail, x) );
      // C2b: re-enabled — disabled since 30911f3 ("remove broken
      // partcount()", C++20 migration); partcount was later restored but
      // this committing call stayed commented, leaving every store a single
      // leaf (no interior vertices, no pruning; see PHASE2_PLAN.md C1
      // findings). Correctness oracle: qtl::test model comparison + fuzz
      // replay + §39b/§41 store-vs-oracle checks.
      if( auto b = partcount(i%ki.path(), ki.pass, ki.fail, x); std::get<0>(b)>0 ){
        split(ki, i, std::get<1>(b));
        return;
     }
    }
  }
  
  static void split(const lattice::iterator &ki, int i, const boundary_t &b){
    TRACE( std::cerr << __PRETTY_FUNCTION__ << '(' << ki << "," << i << ',' << b << ")\n"; )
    NOTRACE( std::cerr << "root:" << root << '\n'; )
    TRACE( std::cerr << "ki.path():" << ki.path() << '\n'; )
    TRACE( std::cerr << "ki.stack():" << ki.stack() << '\n'; )
      boundary_t lb={};
      boundary_t ub={};
      path p=ki.path();
    TRACE( std::cerr << "p:" << p << '\n'; )
    TRACE( std::cerr << "p.size():" << p.size() << "\n"; )
    NOTRACE( std::cerr << "confluence[p]:" << confluence[p] << "\n"; )

      if( ki.stack().size() ){
        NOTRACE( std::cerr << "ki.stack().it()" << ki.stack().it() << '\n'; )
        NOTRACE( std::cerr << "*ki.stack().it()" << *ki.stack().it() << '\n'; )
        NOTRACE( std::cerr << "ki.stack().it().it().it()" << ki.stack().it().it().it().it() << '\n'; )
	
	p += *ki.stack().it();
        NOTRACE( std::cerr << p << " = " << ki.path() << "+" << *ki.stack().it()<< '\n'; )
      }
    auto r  = std::get<0>(*ki.v());
    auto j=i%p;
    auto rp = std::partition(r.begin(), r.end(), [b, j](const row &r){ return r.size()<=j || r[j] < b; });
    auto r0 = rows(r.begin(), rp);
    auto r1 = rows(rp, r.end());
    auto v0 = std::make_shared<vertex>(r0);
    auto v1 = std::make_shared<vertex>(rows(rp, r.end()));

   /**/NOTRACE(std::cerr << "r0:" << r0 << '\n';)
   /**/NOTRACE(std::cerr << "r1:" << r1 << '\n';)

      auto s0= p + segment(i, interval({}, b)) ;
      auto s1= p + segment(i, interval(b,{})) ;
      TRACE( std::cerr << s0 << " = " << p <<"+"<< segment(i, interval({}, b)) << '\n'; )
      TRACE( std::cerr << s1 << " = " << p <<"+"<< segment(i, interval(b, {})) << '\n'; )

      root[s0] = std::make_shared<vertex>(r0);
      root[s1] = std::make_shared<vertex>(r1);

      NOTRACE(std::cerr << "root:" << root << '\n';)
      NOTRACE( std::cerr << "stack().path():" <<  stack().path() << '\n'; );

     if( !ki.stack().empty()){
      auto pp=ki.stack().back().path();
      NOTRACE( std::cerr << "ki.stack().back().path():" << pp << '\n'; )
      
       NOTRACE( std::cerr << root[pp] << '\n'; );
       NOTRACE( std::cerr << *root[pp] ; );

       NOTRACE( std::cerr << std::get<1>(*root[pp]) << "[" << i << ']' << '\n'; );

       auto v=std::get<1>(*root[pp]);

	NOTRACE(
	       std::cerr << pp << ", " << i << ", " << b << " " << p << "\n";
	       if( p.size() > i ){
		 std::cerr << (b.ma()<qtl::sign(0)?p[i].u():p[i].l()) << " " << b[nullptr] << "\n";
	       }
	       
	 )
	 if( p.size() > i && (b.ma()<qtl::sign(0)?p[i].u():p[i].l())==b[nullptr] ){
#ifndef NOELIDECOLUMN
	   auto n=i%p;
	   for( auto &x:(b.ma()<qtl::sign(0))?r1:r0 ){
	     if( x.size()>n && x[n]==b.value() ){
	       x.erase(x.begin()+n);
             }
           }
#endif
	 }

       if( v.size()>i && !v[i].div().empty() ){
         //while( v.size()<=i ){ v.push_back({}); }
         NOTRACE( std::cerr << v[i] << '\n'; );
         NOTRACE( std::cerr << v[i].div() << '\n'; );
         v[i].div().insert(b);
         TRACE( std::cerr << "root[" << p + segment(i, interval({}, b)) << "]= make_shared<vertex>(r0)\n"; )
         TRACE( std::cerr << "root["  << p + segment(i, interval(b, {})) << "]= make_shared<vertex>(r1)\n"; )

          root[p + segment(i, interval({}, b))] = std::make_shared<vertex>(r0);
          root[p + segment(i, interval(b, {}))] = std::make_shared<vertex>(r1);

	  TRACE( std::cerr << "root[pp] = " <<  root[pp] << "\n"; )
	  TRACE( std::cerr << "root["  << pp << "= make_shared<vertex>(v)\n"; )

         root[pp]=std::make_shared<vertex>(v);

         NOTRACE( std::cerr << std::get<1>(*root[pp])[i] << '\n'; );
	 TRACE( std::cerr << "root[" << p << "]=" << root[p] << '\n'; );
          NOTRACE(std::cerr << "root=" << root << '\n';)
	 TRACE( std::cerr << "root.erase(" << p << ")\n"; );
	  root.erase(p);
	 return;
       }
     }

     NOTRACE( std::cerr << "s0" << p + segment(i, interval({}, b)) << '\n'; )
     NOTRACE( std::cerr << "s1"  << p + segment(i, interval(b, {})) << '\n'; )

#if 1
      NOTRACE( std::cerr << interval(lex::string(std::string(""))) << '\n'; )
      if( b==interval(lex::scalar(std::string("")))++ ){
#ifndef NOELIDECOLUMN
	   auto n=i%p;
	   for( auto &x:r0 ){
	     if( x.size()>n && x[n]==b.value() ){
	       x.erase(x.begin()+n);
             }
           }
#endif
      }
#endif      

    NOTRACE( std::cerr << "root[" << p + segment(i, interval({}, b)) << "= make_shared<vertex>(r0)\n"; )
    NOTRACE( std::cerr << "root["  << p + segment(i, interval(b, {})) << "= make_shared<vertex>(r1)\n"; )

    root[p + segment(i, interval({}, b))] = std::make_shared<vertex>(r0);
    root[p + segment(i, interval(b, {}))] = std::make_shared<vertex>(r1);

    auto v = std::vector<splits>(i + 1);
    v[i]   = { {}, { b } };
    TRACE( std::cerr << "root[" << p << "] = std::make_shared<vertex>(v) \n" );
    root[p] = std::make_shared<vertex>(v);
    NOTRACE(std::cerr << "["<< p << "]" << '\n';)
    NOTRACE(std::cerr << "root="<< root << '\n';)
}

  // Phase2 C2b.2b: decoupled split entry point for the coroutine query
  // engine -- a refactor of split(ki)/split(ki,i,b) above that takes what
  // search_leaf has (lattice&, path, optexpr, pass/fail samples) instead of
  // a lattice::iterator. Called once, after a leaf's row loop completes
  // (mirrors upstream operator++'s "on leaf exhaustion" trigger,
  // upstream:2185-2189), so it never mutates the lattice mid-row-iteration.
  //
  // What's carried over from split(ki)/split(ki,i,b): the threshold check,
  // the hints()-driven column/boundary search via partcount, and the
  // row-partition + two-child-vertex + single-boundary-parent-vertex
  // construction (store.h ~1360-1366, ~1456-1462 above).
  //
  // What's simplified, and why it's still correct:
  //  - `p` IS the leaf's full path already: search_vertex only calls
  //    search_leaf once it has descended to a genuine leaf, building `p` by
  //    `p + segment(d,s)` at every level. split(ki,i,b)'s
  //    "if(ki.stack().size()){ p += *ki.stack().it(); }" (:1352-1359 above)
  //    existed to handle the OLD engine's `ki.path()` potentially lagging
  //    behind by one level mid-iteration -- but even there it re-ANDs the
  //    SAME interval into the SAME column (path::operator+= intersects), an
  //    idempotent no-op. There is nothing to collapse here beyond simply not
  //    needing the adjustment.
  //  - split(ki,i,b)'s "confluence" merge special case (:1382-1434 above,
  //    reachable only when the leaf's PARENT vertex already carries a
  //    division on the SAME column) needs `ki.stack().back().path()` -- the
  //    parent's path -- which a flat `path` value can't reconstruct (a path
  //    stores current per-column bounds, not a history of how they were
  //    reached). Omitting it is NOT a correctness gap: it only changes
  //    whether a new boundary is folded into an existing multi-boundary
  //    interior vertex at the parent, or becomes a new one-boundary interior
  //    vertex nested one level deeper at `p`. search_vertex's traversal
  //    recurses through interior vertices regardless of depth (choose(divs())
  //    picks a column, then recurses per segment), so either shape yields the
  //    same reachable rows -- this is a tree-shape/performance difference,
  //    not a semantic one. This is the one deliberate simplification vs. the
  //    ki-based originals.
  //  - The `#ifndef NOELIDECOLUMN` column-elision blocks in split(ki,i,b) are
  //    dead code under this build (NOELIDECOLUMN is #defined near the top of
  //    this file) and are simply omitted here, matching the originals'
  //    actual (as-built) behavior.
  //
  // Re-entrancy: `l.m` is a raw pointer into the single shared backing map
  // (every `lattice` instance's `m` points at `store::root`'s own inherited
  // std::map -- see `lattice::lattice(std::string)` above, `m=&root;`), so
  // mutating via `root[...]` here is visible to every lattice reference.
  // Safe because (a) we only run after this leaf's OWN row loop is done, so
  // no in-flight use of `r`/`i` in *this* frame survives the mutation, and
  // (b) any other in-flight frame that already fetched the old vertex holds
  // its own shared_ptr<vertex> (log() returns rows BY VALUE, decoupled from
  // the map entry), so replacing `root[p]` doesn't invalidate it; frames that
  // look the path up fresh afterward simply see the new interior structure
  // (and, since a split only partitions the leaf's own rows into two
  // disjoint children, they see the same total rows either way).
#endif // DTREE_LEGACY_ITERATOR

  // route: the one place that decides which leaf a row belongs to. Insert, delete
  // and split_leaf all use it, so they cannot disagree. Starting at the root, at
  // each interior vertex take the column d that search_vertex iterates (choose()),
  // and the child interval whose upper boundary lies above the row's value in that
  // column. A row too short to have column d, or below the first boundary, goes to
  // the lowest child: this is the same rule split_leaf partitions by
  // (below(): a short row, or one under the boundary, is the lower child).
  // Returns the leaf's path (the root's if the store has none yet; inserting creates the leaf).
  static bool below(const row &rw, int d, const boundary_t &bnd){ return (int)rw.size() <= d || rw[d] < bnd; }
  static path route(const lattice &l, const row &r){
    path p;
    for(;;){
      auto at = (*(l.m)).find(p);           // a lookup writes nothing: a missing leaf is the caller's to create
      if( at == (*(l.m)).end() || !at->second || at->second->is_leaf() ){ return p; }
      auto v = at->second;
      auto d = choose(v->divs());
      const auto &sp = v->divs()[d];
      auto it = sp.begin();
      auto chosen = *it;
      for( ; it != nullptr; ++it ){
        chosen = *it;
        auto up = it.u();
        if( below(r, d, up) ){ break; }
      }
      p = p + segment(d, chosen);
    }
  }

  // The invariants of the lattice, checked from the map alone: "" when all hold, else the FIRST violated, named (a test and soak tool; the engine never calls it, and it only reads):
  //  1. no vertex is null, and a store that has any vertex has the root (the empty path), from which route() starts;
  //  2. every leaf is a valid block (block::check);
  //  3. ROUTING: every row stored in the leaf at path p routes to p (route(), the rule inserts, deletes and splits use). A row that does not is a row a search can skip, because a
  //     search prunes by the path: the wrong answers of a lost row, and the reason a checker names the leaf and the row is worth having.
  static std::string check(const lattice &l){
    const std::map<path, std::shared_ptr<vertex>, path::lexicographical_less> &m = *(l.m);
    if( m.empty() ){ return ""; }
    if( m.find(path()) == m.end() ){ return "store 1: the map has vertices but no root"; }
    path::lexicographical_less lt;
    for( auto const &kv : m ){
      std::ostringstream where; where << kv.first;
      if( !kv.second ){ return "store 1: a null vertex at path " + where.str(); }
      if( !kv.second->is_leaf() ){ continue; }
      if( const std::string c = kv.second->leaf().check(); !c.empty() ){ return "store 2: the leaf at path " + where.str() + ": " + c; }
      std::size_t i = 0;
      for( auto const &rw : kv.second->log() ){
        const path got = route(l, rw);
        if( lt(got, kv.first) || lt(kv.first, got) ){ std::ostringstream o; o << got; return "store 3: row " + std::to_string(i) + " of the leaf at path " + where.str() + " routes to " + o.str() + " instead"; }
        ++i;
      }
    }
    return "";
  }
  static std::string check(){ return check(root); }

  // Splitting a leaf is two steps that can be taken apart: CHOOSE a column and boundary (from what a query
  // learned), and APPLY it to the leaf that holds a given row. A reader that must not change the store can
  // choose and record (row, column, boundary), and a writer apply it later.

  // Does a boundary on column i fall strictly inside the range leaf p has on that column? If not, one
  // child's path would equal p, root[p] would be overwritten by an interior vertex listing itself as a
  // child, and the next search would recurse until the stack ended (store.h section 52).
  static bool boundary_divides_range(const path &p, int i, const boundary_t &bnd){
    const path k0 = p + segment(i, interval({}, bnd)), k1 = p + segment(i, interval(bnd, {}));
    path::lexicographical_less lt;
    return !((!lt(k0,p) && !lt(p,k0)) || (!lt(k1,p) && !lt(p,k1)));
  }

  // CHOOSE. Calls f(column, boundary) for each candidate split of the leaf at p, best first, until f returns
  // true; candidates are columns the expression gives hints for, with the boundary partcount picks from the
  // sampled rows that passed and failed. Nothing is changed.
  template<class F>
  static void for_each_split_candidate(const path &p, const qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> &e, const sample<row> &pass, const sample<row> &fail, F f){
    constexpr int threshhold = 2; // mirrors split(ki)'s threshhold, store.h ~1294 above
    if( fail.size() <= threshhold ){ return; }
    if( !e.has_value() ){ return; }
    auto hints = e.value().hints();
    for( auto [i, x] : hints ){
      if( i<(int)p.size() && p[i].is_point() ){ continue; } // already pinned by an ancestor split
      if( auto b = partcount(i, pass, fail, x); std::get<0>(b) > 0 ){
        auto bnd = std::get<1>(b);
        if( !boundary_divides_range(p, i, bnd) ){ continue; }
        if( f(i, bnd) ){ return; }
      }
    }
    // No hinted split. A predicate such as price*qty > 49000 gives no hint (no column <op> constant), but a column it reads may still have a pure-fail end: the rows that PASSED all lie
    // above some value of that column, so the rows below it can be cut off, and the range form (interval arithmetic) can then reject that piece whole. The candidate boundaries are the
    // extremes of the sampled passing rows (a sample: the extremes are inside the true spread, so the cut leaves some passing rows below it and later searches refine it); partcount picks the
    // cut that leaves every sampled pass on one side and the most sampled fails on the other. Only for a predicate whose range form can prune at all, and never for a pinned column.
    if( !qtl::use_sampled_split_candidates || pass.empty() || !e.value().range_prunes() ){ return; }
    struct cand{ std::size_t gain; int col; boundary_t bnd; };
    std::vector<cand> found;
    for( int i : e.value().columns_used() ){
      if( i<(int)p.size() && p[i].is_point() ){ continue; }
      const lex::scalar *lo = nullptr, *hi = nullptr;
      for( auto const &r : pass ){
        if( i>=(int)r.size() ){ continue; }
        const auto &v = r[i];
        if( !lo || v < *lo ){ lo = &v; }
        if( !hi || *hi < v ){ hi = &v; }
      }
      if( !lo ){ continue; }
      std::set<boundary_t, qtl::boundary_order<boundary_t>> B;
      B.insert(boundary_t(*lo, infi)); B.insert(boundary_t(*hi, supre));
      if( auto b = partcount(i, pass, fail, B); std::get<0>(b) > 0 ){
        auto bnd = std::get<1>(b);
        if( boundary_divides_range(p, i, bnd) ){ found.push_back({(std::size_t)std::get<0>(b), i, bnd}); }
      }
    }
    std::stable_sort(found.begin(), found.end(), [](const cand &a, const cand &b){ return a.gain > b.gain; });
    for( auto const &c : found ){ if( f(c.col, c.bnd) ){ return; } }
  }
  // the first candidate, if there is one
  static std::optional<std::pair<int,boundary_t>> choose_split(const path &p, const qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> &e, const sample<row> &pass, const sample<row> &fail){
    std::optional<std::pair<int,boundary_t>> ret;
    for_each_split_candidate(p, e, pass, fail, [&](int i, const boundary_t &bnd){ ret = std::make_pair(i, bnd); return true; });
    return ret;
  }

  // APPLY to the leaf at path p. Does nothing, and returns false, if there is no leaf there, if the boundary
  // is outside the leaf's range on the column, or if it leaves one side without rows. Otherwise the leaf
  // becomes an interior vertex with two leaf children, and the result is true.
  // Counted for tools/bench/mixed.cpp (how much splitting costs): attempts, splits made, rows in the leaves that were split, and the time inside.
  inline static unsigned long split_attempts = 0, splits_made = 0, split_rows = 0;   // (HAVE_SPLIT_COUNTERS, for the bench)
  inline static double split_seconds = 0;
  static bool split_at_path(const lattice &l, const path &p, int i, const boundary_t &bnd){
    const auto t0 = std::chrono::steady_clock::now();
    struct timer{ std::chrono::steady_clock::time_point t0; ~timer(){ split_seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); } } timed{t0};
    ++split_attempts;
    if( !boundary_divides_range(p, i, bnd) ){ return false; }
    auto at = (*(l.m)).find(p);
    if( at == (*(l.m)).end() || !at->second || !at->second->is_leaf() ){ return false; }
    auto v = at->second;
    // the same rule as below(), asked of one column's bytes: no row is expanded, and a row without the column goes low
    // On column 0 of a leaf with a sorted part the split is a binary search and two copies of runs of bytes (halves inherit
    // the leaf's summary ranges, which are then too wide, never wrong); a boundary with no value keeps the general rule.
    const block &leaf = v->leaf();
    const std::string_view key(bnd.value()._this._this);
    auto [r0, r1] = (i == 0 && leaf.sorted_rows() > 0 && !key.empty() && bnd.ma() != sign(0))
      ? leaf.split_sorted_column0(key, sign(0) < bnd.ma())
      : leaf.split_column((std::size_t)i, [&bnd](const lex::scalar &x){ return x < bnd; });
    if( r0.empty() || r1.empty() ){ return false; }
    root[p + segment(i, interval({}, bnd))] = std::make_shared<vertex>(std::move(r0));
    root[p + segment(i, interval(bnd, {}))] = std::make_shared<vertex>(std::move(r1));
    auto nv = std::vector<splits>(i + 1);
    nv[i]   = { {}, { bnd } };
    TRACE( std::cerr << "split: root[" << p << "] -> interior on column " << i << " at boundary " << bnd << "\n"; )
    root[p] = std::make_shared<vertex>(nv);
    ++splits_made; split_rows += leaf.size();
    return true;
  }
  // APPLY to the leaf that holds row r (found with route(), the rule inserts and deletes use).
  static bool split_at(const lattice &l, const row &r, int i, const boundary_t &bnd){
    return split_at_path(l, route(l, r), i, bnd);
  }

  // A read-only store: with split_on_read false a search never changes the lattice. What it would have
  // done is reported to learned_split instead, as (a row of the leaf, the column, the boundary), so a
  // writer can apply it later with split_at(). (A reader of a mapped file cannot write; it records.)
  inline static bool split_on_read = true;
  inline static std::function<void(const row &, int, const boundary_t &)> learned_split;

  // A leaf's unsorted tail is prefiltered by every lookup that seeks in it (search_leaf), and block::auto_merge lets it grow to a sixteenth of the sorted part: in one big leaf of 1.7 million rows that is 45,000
  // rows per lookup, 2.6 ms, where a merged leaf costs 6 us (DESIGN_NOTES 72). So a lookup that prefilters more than tail_merge_rows tail rows of a leaf merges the leaf once it has finished reading (the
  // same moment a read splits: the rows it yielded are copies, so nothing it borrowed is moved). 0 turns it off; a read-only store (split_on_read false) never writes, so never merges. The merge costs
  // about what 10 to 30 such lookups do, and the tail is then empty. compact() merges every leaf's tail at once (after a bulk load, before a read-heavy phase); it returns how many leaves it merged.
  inline static std::size_t tail_merge_rows = 4096;
  static std::size_t compact(const lattice &l){
    std::size_t n = 0;
    for( auto const &kv : *(l.m) ){
      if( kv.second && kv.second->is_leaf() && kv.second->leaf().tail_rows() > 0 ){ kv.second->leaf().merge(); ++n; }
    }
    traversal_stats::tail_merges += n;
    return n;
  }
  static std::size_t compact(){ return compact(root); }

  // Cut every leaf of more than target_rows rows again and again until none is, at the boundary on column 0 that is the SHORTEST value within +-window (a fraction of the leaf's rows) of the median, the one
  // nearest the median among equals (lex::shortest_value_between: a canonical number between numbers, a byte string otherwise). For a loader that knows the load is over, like compact(): the engine
  // splits only from reads. A boundary between "apples" and "banana" is one byte, "b"; one at the median key is the whole key, and cuts a group of values that share a prefix in two. Measured on a 236,000-word
  // list cut into leaves of 2,000 rows: a 1-letter prefix search reads 394 rows in leaves the range cuts against 3,546, 2-letter 1,581 against 3,095, with 30% more leaves (tools/bench/split_natural.cpp, DESIGN_NOTES 74).
  // window 0 cuts at the exact median gap. A leaf with no sorted part, or whose column 0 cannot be cut (one value), is left. Returns what it did.
  struct presplit_result{ std::size_t splits = 0, boundary_bytes = 0, skipped = 0; };
  static presplit_result presplit(std::size_t target_rows, double window = 0.1){
    presplit_result res;
    std::vector<path> work;
    for( auto const &kv : *(root.m) ){ if( kv.second && kv.second->is_leaf() && kv.second->leaf().size() > target_rows ){ work.push_back(kv.first); } }
    while( !work.empty() ){
      const path p = work.back(); work.pop_back();
      auto at = (*(root.m)).find(p);
      if( at == (*(root.m)).end() || !at->second || !at->second->is_leaf() ){ continue; }
      block &blk = at->second->leaf();
      if( blk.size() <= target_rows ){ continue; }
      if( blk.tail_rows() > 0 ){ blk.merge(); ++traversal_stats::tail_merges; }
      const std::size_t n = blk.sorted_rows();
      if( n < 4 ){ ++res.skipped; continue; }
      const std::size_t m = n / 2, w = (std::size_t)(window * (double)n);
      const std::size_t a = std::max<std::size_t>(1, m > w ? m - w : 0), z = std::min(n - 1, m + w);
      auto col0 = [&](std::size_t i){ auto c = blk.row_at(i).column_view(0); return c ? std::string(*c) : std::string(); };
      const std::string lo = col0(a), hi = col0(z), mid = col0(m);
      if( hi < lo ){ ++res.skipped; continue; }
      const auto sep = lex::shortest_value_between(lo, hi, &mid, 0);
      if( !sep ){ ++res.skipped; continue; }
      const boundary_t bnd(lex::scalar(lex::raw(*sep)), infi);
      if( !split_at_path(root, p, 0, bnd) ){ ++res.skipped; continue; }
      ++res.splits; res.boundary_bytes += sep->size();
      for( auto const &child : { p + segment(0, interval({}, bnd)), p + segment(0, interval(bnd, {})) } ){ work.push_back(child); }
    }
    return res;
  }

  // Replay a recorded log (qtl/recorder.h) against the store: inserts and deletes in order, queries run to the end. Recording is off while it runs. Returns what the replay did and the counters it cost: the
  // same log on the same starting store gives the same numbers every time, so two settings of the engine can be compared exactly. A log written at the "shape" level, or with a line the encoder could not
  // write (U), cannot be replayed: `unreplayable` says how many such lines there were, and the replay still runs the rest.
  struct replay_result{ unsigned long queries = 0, inserts = 0, deletes = 0, unreplayable = 0, rows = 0, visited = 0, evaluated = 0, leaves = 0, vertices = 0; unsigned long long checksum = 0; };
  static replay_result replay(const std::string &path);      // defined after the class: its body uses the query iterator, whose return types are deduced

  // Removes every stored row equal to one of rs, in one pass over each leaf that holds any (deleting them one at
  // a time rewrites a leaf per row: quadratic). Returns how many stored rows went.
  static std::size_t erase_rows(const std::vector<row> &rs){
    std::map<path, std::vector<row>, path::lexicographical_less> by_leaf;
    for( auto const &r : rs ){ by_leaf[route(root, r)].push_back(r); }
    std::size_t gone = 0;
    for( auto &[p, rows_here] : by_leaf ){
      auto at = (*(root.m)).find(p);
      if( at == (*(root.m)).end() || !at->second || !at->second->is_leaf() ){ continue; }
      gone += at->second->leaf().erase_rows(rows_here);
    }
    return gone;
  }

  // Choose and apply, for the leaf a search has just read: the first candidate that can be applied.
  // When a read may split the leaf it has just read (DESIGN_NOTES section 64). Both settings are OFF by default: a read then splits as it always did (the
  // first leaf it reads with more than two rows failing the predicate). A split makes one more leaf, and every later query that reaches the leaf visits
  // one more vertex or two, which costs about as much as evaluating split_vertex_rows rows (measured: 300 on generalize); it pays only for a leaf that
  // many rows are read from in vain.
  //   split_min_rows:     a leaf with fewer rows than this is not split by a read.
  //   split_waste_factor: "rent or buy". Count, per leaf (in memory, never in the file: a read must write nothing), the rows read from it that failed the
  //                       predicate; split it only once that count reaches factor * (its rows + 2 * split_vertex_rows), what the split costs in row
  //                       evaluations. 1 is the break-even; a leaf that is read for what it holds, or only once, is left alone. The counter is dropped
  //                       when the leaf splits. (Keyed by path: after root.clear() a stale counter only brings a split earlier.)
  inline static std::size_t split_min_rows = 0;
  inline static double split_waste_factor = 0;
  inline static double split_vertex_rows = 300;
  inline static std::map<path, double, path::lexicographical_less> split_waste;
  inline static unsigned long split_leaf_calls = 0; inline static double split_leaf_seconds = 0;   // the whole step, choosing included (tools/bench/mixed.cpp)
  static void split_leaf(const lattice &l, const path &p, const qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> &e, const sample<row> &pass, const sample<row> &fail){
    const auto t0 = std::chrono::steady_clock::now();
    struct timer{ std::chrono::steady_clock::time_point t0; ~timer(){ split_leaf_seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); } } timed{t0};
    ++split_leaf_calls;
    {
      // The leaf's own size, not the rows this search read: a search that seeks reads a run of the sorted part and the tail, so pass.count + fail.count can be a small part of a big leaf (Chris's minleaf2, 2027-01-01).
      const auto here = (*(l.m)).find(p);
      const std::size_t n = (here != (*(l.m)).end() && here->second && here->second->is_leaf()) ? here->second->leaf().size() : (std::size_t)(pass.count + fail.count);
      if( split_min_rows && n < split_min_rows ){ return; }
      if( split_waste_factor > 0 ){
        double &w = split_waste[p]; w += fail.count;
        if( w < split_waste_factor * (n + 2 * split_vertex_rows) ){ return; }
      }
    }
    TRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << p << ")\n"; )
    if( !split_on_read ){
      if( !learned_split ){ return; }
      auto c = choose_split(p, e, pass, fail);
      if( !c ){ return; }
      auto at = (*(l.m)).find(p);
      if( at == (*(l.m)).end() || !at->second || !at->second->is_leaf() ){ return; }
      for( auto cur : at->second->leaf() ){ learned_split(cur.expand(), c->first, c->second); break; }   // any row of the leaf
      return;
    }
    for_each_split_candidate(p, e, pass, fail, [&](int i, const boundary_t &bnd){ const bool done = split_at_path(l, p, i, bnd); if( done ){ split_waste.erase(p); } return done; });
  }

   static void dumpsharedmap(){
     auto m=root.m;
     std::cerr << "m=" << m << "\n"; 
	std::cerr << m->size() << ": " << m->max_size() << "\n"; 
	for( auto x:*m ){
	     std::cerr << '{' << x.first << ", " << x.second  << "}" << '\n';
	}
       std::cerr << (*m)[{}] << "\n";
   }
   static void dumpconfluence(){
   NOTRACE( std::cerr << "confluence:" << qtl::store::confluence << "\n"; );
   NOTRACE( operator<<(std::cerr << "confluence:",qtl::store::confluence) << "\n"; ); 
  }


   inline static path trace_path;   // inline: a static data member that is odr-used (co_search_*, operator<<) needs a definition; g++ at -O0 links it, clang drops the unused callers
   inline static row trace_row;
  #define BASE_T recursive_generator<qtl::row>
   class lval:public BASE_T {
     using base_t = BASE_T;
#undef BASE_T
     //      std::vector<lex::string>prefix;
     //      path prefix;
     //      std::shared_ptr<class trie> t;
   public:
     std::shared_ptr<class lattice> l;
     path::requirements  predicate;
     //lval(const std::vector<std::string> &v={}):prefix(v){}
     //     lval(const std::vector<lex::string> &v={},const expr &e={}):prefix(v),predicate(e),t(tp){
     /*static constexpr*/ auto co_search_leaf(const rows &r)-> recursive_generator<qtl::row>{
       TRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
      for( auto i:r ){
	if( (path(),i).satisfies(this->predicate) == kleen::T ){
	  trace_row=i;
	  co_yield i;
	}else{
	  // TRACE(std::cerr << "fail(" << i << ")" << '\n';)
        }
      }
    TRACE( std::cerr << __FUNCTION__ << " co_return;\n"; )
      co_return;
    };
    /*static*/ auto co_search_vertex(path p)->recursive_generator<qtl::row>{ // C2a: by value (see search_vertex)
      TRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
    NOTRACE(std::cerr << l->m << '\n';)
    NOTRACE(std::cerr << *l->m << '\n';)
      auto v=(*(this->l->m))[p];
      trace_path=p;
	TRACE(std::cerr << v << '\n';)
    NOTRACE(std::cerr << *v << '\n';)
    NOTRACE(std::cerr << !v << '\n';)
      //    if( !v ){ co_return; };
    if( v->is_leaf() ){
      co_yield co_search_leaf(v->log());
    }else{
      TRACE(std::cerr <<  qtl::type_name<decltype(*v)>() << "\n"; )
      TRACE(std::cerr <<  qtl::type_name<decltype(v->divs())>() << "\n"; )
	auto d=choose(v->divs());
	for( auto s:v->divs()[d] ){
	  TRACE(std::cerr <<  qtl::type_name<decltype(s)>() << "\n"; ) 
          TRACE(std::cerr << s << "\n"; )
	  TRACE(std::cerr << p+segment(d,s) << "\n"; )
	    co_yield co_search_vertex(p+segment(d,s));
	}
    }
    TRACE( std::cerr << __FUNCTION__ << " co_return;\n"; )
    co_return;
  };



     auto prefix(){
       return predicate.prefix();
     }
   lval(const row &p,  const optexpr &e):lval(path::requirements(p,e)){}
   lval(const path::requirements &r) : predicate(r), l(rp){
     NOTRACE(std::cerr << __PRETTY_FUNCTION__ << "(" << &tr << " : " << t.use_count() << ":" << t.get() << ")\n";)
       /*NO*/TRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << r << ")" << "\n"; );

      /**/NOTRACE(if(e.has_value()){ std::cerr << __FUNCTION__ << '(' << e.value().stringify() << ")\n"; })
     }
   lval(const expr &e)
       : predicate((std::vector<lex::scalar>){}, e)
       , l(rp){
       //t=&trie;
       TRACE( std::cerr << __PRETTY_FUNCTION__ << "\n"; )
       TRACE( std::cerr << __FUNCTION__ << ".predicate=" << this->predicate << "\n"; )
     }
     lval(const lval &l):lval(l.predicate){
       TRACE( std::cerr << __PRETTY_FUNCTION__ << "\n"; )
	 TRACE( std::cerr << __FUNCTION__ << ".predicate=" << this->predicate << "\n"; )
     }
#if 0
     lval operator=(const lval&l){
       TRACE( std::cerr << __PRETTY_FUNCTION__ <<  "\n"; )
       return lval(l);
     }
#endif
     operator std::vector<std::shared_ptr<class lattice>>() const {
       std::vector<std::shared_ptr<class lattice>> ret;
       for(auto x : *l){
	 ret.push_back(l);
       }
       return ret;
     }
     auto operator[](const expr &e){
      /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '(' << e.stringify() << ')' << '\n';)
	 auto ret = *this;
      /**/NOTRACE(
	   if(ret.predicate.expr().has_value()){
	     std::cerr << ret.predicate.expr()->stringify() << ' := ' << '\n';
	   })
       conjoin(ret.predicate.expr(), e);
      /**/NOTRACE(std::cerr << ret.predicate.expr().has_value() << ": " << ret.predicate.expr()->stringify() << '\n';)
       return ret;
     }
     auto operator[](const row &v){
       auto ret               = *this;
       ret.predicate.prefix() = ret.predicate.prefix() + v;
       return ret;
     }
     void operator=(const row  &v){
       /*NO*/TRACE(std::cerr << __PRETTY_FUNCTION__ << "(";
	     std::cerr << predicate << ",";
	     std::cerr << v;
	     std::cerr << ")\n";
      )
       NOTRACE(std::cerr << "l=" << l << '\n';)
       NOTRACE(std::cerr << "*l=" << *l << '\n';)

      if( v.size() ){     
	auto ll=(*this)[v];
	/*NO*/TRACE( std::cerr << "ll.predicate=" << ll.predicate << '\n'; );
	/*NO*/TRACE( std::cerr << "ll.l=" << ll.l << '\n'; );
	/*NO*/TRACE(std::cerr << "l=" << l << '\n';)
	  /*NO*/TRACE(std::cerr << "*l=" << *l << '\n';)
	  /*NO*/TRACE(std::cerr << "l->size()=" << l->size() << '\n';)
#if 0
	  TRACE( std::cerr << "this=" << *this << "\n";  );
	  /*
Undefined symbols for architecture x86_64:
  "qtl::store::trace_path", referenced from:
      qtl::operator<<(std::__1::basic_ostream<char, std::__1::char_traits<char> >&, qtl::store::lval::iterator const&) in test-ba4671.o
  "qtl::store::trace_row", referenced from:
      qtl::operator<<(std::__1::basic_ostream<char, std::__1::char_traits<char> >&, qtl::store::lval::iterator const&) in test-ba4671.o
ld: symbol(s) not found for architecture x86_64
	  */
#endif

	ll=row();

	//TRACE( std::cerr << "this=" << *this << "\n"; );
	
	/*NO*/TRACE( std::cerr << "ll.l=" << ll.l << '\n'; );
	/*NO*/TRACE(std::cerr << "l=" << l << '\n';)
	  /*NO*/TRACE(std::cerr << "*l=" << *l << '\n';)
	  /*NO*/TRACE(std::cerr << "l->size()=" << l->size() << '\n';)
	return;
      }
      // the leaf is found by route(), the same function split_leaf partitions by
      auto full = prefix() + v;
      auto pth  = route(root, full);
      auto leaf = root[pth];
      assert(leaf->is_leaf());
      recorder::insert(full);
      leaf->leaf().insert(full % pth);
     }

     void operator=(const std::nullptr_t &n){
      auto pth  = route(root, prefix());
      auto leaf = root[pth];
      assert(leaf->is_leaf());
      recorder::erase(prefix());
      auto d = prefix() % pth;
      leaf->leaf().erase(d);
     }
     class iterator:public
     #if 0
     base_t::iterator
     #else
     std::optional<recursive_generator<qtl::row>>
     #endif
     {
       using base_coro=std::optional<recursive_generator<qtl::row>>;
       using base_iterator=base_t::iterator;
       // using base_iterator::base_iterator;
     using base_coro::base_coro;
       const lval* B;
       base_iterator base_it;
#if 0
       /*
 ==49366==ERROR: AddressSanitizer: heap-use-after-free on address 0x6190000447a0 at pc 0x000100f7dbfd bp 0x7ffeeeeb6b40 sp 0x7ffeeeeb6b38 
freed by thread T0 here:
    #5 0x100f76482 in recursive_generator<qtl::row>::~recursive_generator() /Users/dmi/github/questrel/dtree.coroutine/./cppcoro/recursive_generator.hpp:205:3
    #6 0x100f733d3 in qtl::store::lval::iterator::begin() /Users/dmi/github/questrel/dtree.coroutine/./qtl/store.h:2945:10
       */
#else
       //       std::optional<recursive_generator<qtl::row>> coro;
       /*
./qtl/store.h:3363:94: error: call to implicitly-deleted copy constructor of 'store::lval::iterator'
        iterator(const model::lval::iterator &m, const store::lval::iterator &s):m(m),s(s){}
                                                                                             ^ ~
./qtl/store.h:2937:47: note: copy constructor of 'iterator' is implicitly deleted because field 'coro' has a deleted copy constructor
       recursive_generator<qtl::row> coro;
                                              ^
./cppcoro/recursive_generator.hpp:201:3: note: 'recursive_generator' has been explicitly marked deleted here
                recursive_generator(const recursive_generator& other) = delete;
*/
       
#endif
     public:
#if 0
       iterator(const lval *b,const recursive_generator<qtl::row> &c):B(b),base_coro(c),base_it(base_coro.begin()){
	 TRACE( std::cerr << 
		__PRETTY_FUNCTION__ << "(" << b << "," /* << p */ << ")" <<  "\n"; )
         TRACE( std::cerr << "m_promise=" << this-> m_promise << "\n"; )
	 //	 return( search_vertex(*B.l,{},B.predicate.expr()).begin() );
       }
#endif
       iterator(const lval *b,const lattice &l,const path &p,const qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> &e):B(b),base_coro(std::in_place,dedup_search(l,p,e,b->predicate.prefix())),base_it(base_coro::value().begin()){
	 TRACE( std::cerr << 
		__PRETTY_FUNCTION__ << "(" << b << "," /* << p */ << ")" <<  "\n"; )
	   TRACE( std::cerr << "m_promise=" << base_coro::value().m_promise << "\n"; )
	 //	 return( search_vertex(*B.l,{},B.predicate.expr()).begin() );
       }
       iterator():base_it(nullptr){
       }
       iterator begin(){
	 TRACE( std::cerr << __PRETTY_FUNCTION__ << ":" << __LINE__ << "\n"; )
	   //  coro=search_vertex(*(B->l),{},B->predicate.expr());
	   auto i=iterator(B,*(B->l),{},B->predicate.expr());
	 //         TRACE( std::cerr << "i.m_promise=" << i.m_promise << "\n"; )
  return i;
  //         return iterator(B,search_vertex(*(B->l),{},B->predicate.expr()).begin().m_promise);
	 //	 TRACE( std::cerr << "m_promise=" << this-> m_promise << "\n"; )
	 //	 TRACE( std::cerr << __FUNCTION__ << " return *this;\n"; )
	 //	 return *this;
       }
       iterator end(){
	 TRACE( std::cerr << __PRETTY_FUNCTION__ << ":" << __LINE__ << "\n"; )
	 return iterator();
	 //	 return *this;
       }
       bool operator!=(const iterator &r){
	 return base_it != r.base_it;
       }
       iterator & operator++(){
	 ++base_it;
	 return *this;
	 /*
./qtl/store.h:3004:10: error: call to implicitly-deleted copy constructor of 'qtl::store::lval::iterator'
         return *this;
                ^~~~~
./qtl/store.h:2932:21: note: copy constructor of 'iterator' is implicitly deleted because base class 'std::optional<recursive_generator<qtl::row>>' has a deleted copy constructor
     class iterator:public
                    ^
/usr/local/Cellar/llvm/12.0.0/include/c++/v1/optional:689:41: note: explicitly defaulted function was implicitly deleted here
    _LIBCPP_INLINE_VISIBILITY constexpr optional(const optional&) = default;
                                        ^
/usr/local/Cellar/llvm/12.0.0/include/c++/v1/optional:587:7: note: copy constructor of 'optional<recursive_generator<qtl::row>>' is implicitly deleted because base class '__optional_sfinae_ctor_base_t<recursive_generator<qtl::row>>' (aka '__sfinae_ctor_base<is_copy_constructible<recursive_generator<row>>::value, is_move_constructible<recursive_generator<row>>::value>') has a deleted copy constructor
    , private __optional_sfinae_ctor_base_t<_Tp>
      ^

	 */
       }
       auto operator *(){
	 return *base_it;
       }
     }; /* end class store::lval::iterator */
     friend std::ostream &operator<<(std::ostream &os, const store::lval::iterator &i){
       return os << trace_path << ":" << trace_row;
     }
     iterator begin(){
	 TRACE( std::cerr << __PRETTY_FUNCTION__ << ":" << __LINE__ << "\n"; )
	   recorder::query(this->predicate.expr());
	   return iterator(this,*(this->l),{},this->predicate.expr());
     }
     iterator end(){
	 TRACE( std::cerr << __PRETTY_FUNCTION__ << ":" << __LINE__ << "\n"; )
	   return iterator();
     }
     // The number of different rows in view. The same rows a loop over this handle would visit, and so the same number as counting
     // them one by one; a leaf that is wholly in view and can say how many different rows it holds is not read (count_sink).
     // need_columns: count only the rows that have at least that many columns (COUNT(x) of the column x = need_columns - 1); 0 counts every row.
     std::size_t count_rows(std::size_t need_columns = 0){
       count_sink sink; sink.need_columns = need_columns; auto *old = active_count_sink; active_count_sink = &sink;
       std::size_t n = 0;
       try{ for( auto r : *this ){ if( r.size() >= need_columns ){ ++n; } } }catch( ... ){ active_count_sink = old; throw; }
       active_count_sink = old;
       return n + sink.n;
     }
   }; /* end class store::lval */
public:
   /* index by expression or vector */
   lval operator[](const expr &e){
    return lval(e);
  }
  lval operator[](const std::vector<lex::scalar> &v){
    assert(!lval(v).predicate.expr().has_value());
    return lval(v);
  }
  lval operator[](const std::string &v){
    std::vector<lex::scalar> c={v};
    return lval(c);
  }
  template<class V=std::vector<lex::string>>
    lval operator[](const V &v){
    std::vector<lex::scalar> c;
    c.reserve(v.size());
    for( auto x:v ){
      c.push_back(x);
    }
    assert(!lval(c).predicate.expr().has_value());
    return lval(c);
  }
  lval operator[](const lex::string &s){
    std::vector<lex::scalar> c;
    c.reserve(1);
    c.push_back(s);
    assert(!lval(c).predicate.expr().has_value());
    return lval(c);
  }
  auto begin(){
   /**/NOTRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
    return root.begin();
  }
  auto end(){
    return root.end();
  }
  inline std::ostream& write(std::ostream &os, int indent = 0)const{
    os << root;
    return os;
  }
  inline std::ostream& write()const{
    return write(std::cout);
  }
  void save(const std::string &f="store.dat"){
    //TRACE(
    std::cerr << __PRETTY_FUNCTION__ << '\n';
    //);
    NOTRACE( std::cerr << "rp=" << rp << '\n'; );
    NOTRACE( std::cerr << "*rp=" << *rp << '\n'; );
    NOTRACE( std::cerr << "this=" << this << '\n'; );
    NOTRACE( std::cerr << "*this=" << *this << '\n'; );
    rp->save(f);
 }

  void get(const std::string &f="store.dat"){
    //TRACE(
    std::cerr << __PRETTY_FUNCTION__ << '\n';
    //);
    rp->get(f);
  }

template <class T0,class T1>
friend std::ostream& operator<<(std::ostream& os, const std::pair<T0,T1>& obj){
  // os << boost::core::demangle(typeid(obj).name()) ;
  using namespace qtl;
  qtl::ios_base::fmtflags f;
  os >> f;
  //  if( f.verbosity>qtl::ios_base::fmtflags::generic ){
  //    os << "std::pair";
  //  }else{
  os << boost::core::demangle(typeid(obj).name());
  //  }
  os << "{"_r << obj.first <<  /*s.sep0*/ ", "_r << obj.second << "}"_r /* << s.sep1 "\n" */ ;
  return os;
}
  void cosearch(const expr &e){
    TRACE(std::cerr << __PRETTY_FUNCTION__ << '(' << e.stringify() << ')' << '\n';)
    qtl::store s;
#if 0
    for( auto x:coiterate(s[e]) ){
      std::cerr << x << "\n";
    }
#endif
    // C2a: materialize an lvalue for the by-ref `e` param — the expr→optexpr
    // conversion at the old call was a dangling temporary; `p` is by value.
    qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> oe(e);
    const auto re = oe.range_form();
    for( auto x:search_vertex(root,{},oe,re) ){
      std::cerr << x << "\n";
    }
  }
  void cosearch(lval l){
    TRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
      TRACE(std::cerr << l.begin() << '\n';)    
    TRACE(std::cerr << l.end() << '\n';)    
    for( auto i=l.begin();i!=l.end(); ++i ){
      std::cerr <<  qtl::type_name<decltype(*i)>() << "\n"; 
      std::cerr << *i << "\n";
      //      auto j=(i->second)->begin();
      //      std::cerr << *j << "\n";
    }
  }

#if 0
  cppcoro::generator<qtl::row> coiterate(lval l){
#undef TRACE
#define TRACE(x) x
    TRACE(std::cerr << __PRETTY_FUNCTION__ << '\n';)
      std::cerr <<  qtl::type_name<decltype(l.begin())>() << "\n"; 
    /* TRACE(std::cerr << l.begin() << '\n';)    */
    /*TRACE(std::cerr << l.end() << '\n';)   */
    std::cerr <<  qtl::type_name<decltype(l)>() << "\n"; 
      for( auto i:l.begin().stack()[0] ){ 
	      std::cerr <<  qtl::type_name<decltype(i)>() << "\n"; 
	      std::cerr << i;
      }
     
    for( auto i=l.begin();i!=l.end(); ++i ){
      std::cerr <<  qtl::type_name<decltype(i)>() << "\n"; 
      co_yield  *i;
    }
    TRACE( std::cerr << __FUNCTION__ << " co_return;\n"; )
    co_return;
  }
#endif
  // C2a: `p` is BY VALUE — coroutine parameters taken by reference are the
  // classic C++20 trap: the frame outlives the call expression, so a ref
  // bound to a temporary (`{}` at the lval::begin() boundary; argument
  // temporaries like `p+segment(..)` are NOT lifetime-extended by range-for
  // before C++23/P2718) dangles on the first resume after suspension.
  // `l` and `e` stay by reference deliberately: they must chain to an owner
  // that outlives the generator — `l` is the store's lattice member; `e` is
  // dedup_search's by-value copy (interior frames nest inside its lifetime).
  // Outermost callers must pass lvalues for `e`.
  // Is every row of leaf `v` (at path p) known to satisfy the predicate? The range form of the predicate
  // must be T over p's ranges (unknown parts are U, so T holds whatever they are), the predicate may
  // only be of the kinds covered_columns() trusts, and no row may be too short to have a column it
  // reads: such a row gives U however the path's ranges look, and the router puts short rows in the
  // lowest child. store.h section 54.
  inline static bool whole_leaf_shortcut = true;   // off: every row is evaluated (for tests and timing)
  // COUNT without reading rows. While a count_sink is set (lval::count_rows), a leaf whose rows all satisfy the predicate (or any leaf,
  // when there is no predicate) adds its number of DIFFERENT rows (block::distinct_rows, which does not read a column) to the sink
  // instead of yielding them one by one; a leaf that cannot say (a row stored twice in its sorted part) is read as before. A leaf
  // reached by a second path is skipped: the lattice is a DAG, and the rows that satisfy the predicate do not depend on the path.
  // need_columns: COUNT(x) counts the rows that HAVE column k, so a leaf is counted whole only when every row has it (block::min_columns,
  // which may be too small, never too large); 0 for COUNT(*).
  struct count_sink { std::size_t n = 0; std::size_t need_columns = 0; std::unordered_set<const void*> visited; };
  inline static count_sink *active_count_sink = nullptr;
  inline static bool count_shortcut = true;        // off: every row is yielded and counted (for tests and timing)
  inline static bool use_leaf_ranges = true;       // off: a leaf is judged by its path alone, not by the values it holds
  // A leaf is a box in the path's coordinates, and the rows may fill less of it. This is the path with each
  // column also limited to the range of the values the leaf's block holds (store.h section 59): a leaf with
  // no lower bound on a column whose smallest value is 0 is, for a predicate, a leaf that starts at 0.
  static path narrowed_by_data(const path &p, const block &b){
    path q = p;
    for( std::size_t c=0; c<b.columns_seen(); ++c ){
      auto r = b.column_range(c);
      if( !r ){ continue; }
      const lex::scalar lo(lex::raw(std::string(r->first))), hi(lex::raw(std::string(r->second)));
      q = q + segment((int)c, interval(boundary_t(lo, infi), boundary_t(hi, supre)));   // closed at both ends
    }
    return q;
  }
  // What the range form of the predicate says over the leaf: F means no row of it can satisfy the predicate,
  // T that the predicate holds whatever the unknown parts are.
  static std::optional<kleen> leaf_verdict(const vertex &v,const path &p,const qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> &e,const qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> &re){
    if( !e.has_value() || !v.is_leaf() ){ return std::nullopt; }
    return re.admits(use_leaf_ranges ? narrowed_by_data(p, v.leaf()) : p);
  }
  static bool covered_leaf(const vertex &v,const std::optional<kleen> &verdict,const qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> &e){
    if( !whole_leaf_shortcut || !verdict || *verdict != kleen::T ){ return false; }
    auto need=e.value().covered_columns();
    return need && v.leaf().min_columns() >= *need;
  }
  static  recursive_generator<qtl::row> search_vertex(const lattice &l,path p,const qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> &e, const qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> &re){
    ++traversal_stats::vertices_visited;
    TRACE(std::cerr << __PRETTY_FUNCTION__ << " " << __LINE__ << '\n';)
      TRACE(std::cerr << "l.m=" << l.m << '\n';)
      TRACE(std::cerr << "*l.m=" << *l.m << '\n';)
      // find, not operator[]: a lookup must not leave a null entry behind (an
    // empty store has no vertex at all, and save() cannot write a null one)
    auto at=(*(l.m)).find(p);
    if( at==(*(l.m)).end() || !at->second ){ co_return; }
    auto v=at->second;
    TRACE(std::cerr << "v=" << v << '\n';)
      TRACE(std::cerr << "*v=" << *v << '\n';)
      TRACE(std::cerr << "!=" << !v << '\n';)
      //    if( !v ){ co_return; };
    if( v->is_leaf() ){
      if( active_count_sink && !active_count_sink->visited.insert(&v->leaf()).second ){ co_return; }   // read or counted by an earlier path
      const auto verdict = leaf_verdict(*v,p,e,re);
      if( verdict && *verdict == kleen::F && use_leaf_ranges ){
        // over the values this leaf holds the predicate cannot be T: no row of it can be returned
        ++traversal_stats::leaves_skipped;
      }else if( covered_leaf(*v,verdict,e) ){
        // every row of this leaf satisfies the predicate: return them without evaluating each.
        // HOOK for COUNT, SUM, AVG, MIN, MAX, VARIANCE (not implemented): an aggregate query comes
        // through here too. It would not yield the rows; it would add v->leaf().summary() to an
        // accumulator with block_summary::combine (the leaf's rows are not read at all), and for a
        // leaf that is not covered, fold the rows that pass the predicate in one at a time. An
        // interior vertex whose whole subtree is covered could carry the combined summary of its
        // children, so that no descent is needed (DESIGN_NOTES.md section 14d).
        if( active_count_sink && count_shortcut && v->leaf().min_columns() >= active_count_sink->need_columns ){
          if( auto d=v->leaf().distinct_rows() ){ active_count_sink->n += *d; ++traversal_stats::leaves_counted; traversal_stats::rows_counted += *d; co_return; }
        }
        // The block is borrowed, not copied: reading writes nothing. Modifying the store while a query is
        // reading it moves the bytes, so the generation is checked after every row handed out.
        const block &blk=v->leaf();
        const auto gen=blk.generation();
        ++traversal_stats::leaves_accepted;
        for( auto it=blk.begin(), last=blk.end(); it!=last; ){
          row r=(*it).expand(); ++traversal_stats::rows_accepted; ++traversal_stats::rows_yielded;
          co_yield r;
          if( blk.generation()!=gen ){ throw std::runtime_error("dtree: the store was modified while a query was reading it"); }
          ++it;
        }
      }else{
        if( active_count_sink && count_shortcut && !e.has_value() && v->leaf().min_columns() >= active_count_sink->need_columns ){       // no predicate: every row of the leaf counts
          if( auto d=v->leaf().distinct_rows() ){ active_count_sink->n += *d; ++traversal_stats::leaves_counted; traversal_stats::rows_counted += *d; co_return; }
        }
        co_yield search_leaf(l,p,e);
      }
    }else{
      TRACE(std::cerr <<  qtl::type_name<decltype(*v)>() << "\n"; )
      TRACE(std::cerr <<  qtl::type_name<decltype(v->divs())>() << "\n"; )
	auto d=choose(v->divs());
	for( auto s:v->divs()[d] ){
	  TRACE(std::cerr <<  qtl::type_name<decltype(s)>() << "\n"; )
          TRACE(std::cerr << s << "\n"; )
	  auto p2 = p+segment(d,s);
	  TRACE(std::cerr << p2 << "\n"; )
	  if( re.admits(p2) == kleen::F ){ ++traversal_stats::vertices_pruned; continue; }
	  co_yield search_vertex(l, p2, e, re);
	}
    }
#if 0
    // Flattened form (avoids nested co_yield) — kept for reference.
    // Required workaround when std20_recursive_generator only supported flat
    // (value-only) generators. Now that the generator uses the correct
    // m_root/m_parentOrLeaf chain (see qtl/std20_recursive_generator.hpp),
    // the idiomatic co_yield nested_gen form above works correctly.
    if( v->is_leaf() ){
      for( auto r : search_leaf(v->log(),e) ) co_yield r;
    }else{
      auto d=choose(v->divs());
      for( auto s:v->divs()[d] ){
        for( auto r : search_vertex(l, p+segment(d,s),e) ) co_yield r;
      }
    }
#endif
    TRACE( std::cerr << __FUNCTION__ << " co_return;\n"; )
    co_return;
  }
  // C2a: `p` and `e` BY VALUE — this is the outermost coroutine entry point
  // (lval::begin() constructs it with a `{}` temporary path); the frame must
  // own its inputs. `l` stays by reference: the store's lattice member
  // outlives every query generator. See search_vertex's comment.
  // `prefix`: only rows that begin with it are in view. The search itself does
  // not look at it, so every row is checked here (by value: coroutine param).
  static recursive_generator<qtl::row> dedup_search(const lattice &l, path p, qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> e, qtl::row prefix){
    // F11 short-term: the lattice is a DAG (see CODEBASE_GUIDE.md), so the
    // same row can be reached via more than one path, making dedup
    // necessary for correctness -- but a std::set<qtl::row> holds a full
    // copy of every distinct row for the whole query, defeating streaming.
    // Store the memcmp-ordered encoded bytes instead (row -> lex_t ->
    // lex::string -> std::string is the existing canonical
    // persistence/comparison encoding used throughout the codebase, e.g.
    // vertex::operator lex::string() at lattice.h:399-401; row::operator
    // lex::string() at row.h:295-299 is the same chain for row): byte
    // equality on the canonical encoding is exactly row equality, and an
    // unordered_set of the encoded strings is cheaper to hash/compare than
    // qtl::row's element-wise operator< (row.h:272-275, used by std::set).
    std::unordered_set<std::string> seen;
    // The rows in view begin with `prefix`, so the traversal is told: each prefix column must equal its
    // value. Without this a prefix handle read every row of the store; with it the index prunes on the
    // prefix and splits on its columns like any other predicate. A row too short for a prefix column
    // is U there, so it is not matched, as the check below also requires.
    for( std::size_t i=0; i<prefix.size(); ++i ){
      auto eq = qtl::expr(qtl::op::column, std::to_string(i)) == qtl::expr(qtl::op::lit, qtl::interval(prefix[i]));
      e = e.has_value() ? qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>>(e.value() && eq)
                        : qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>>(eq);
    }
    const auto re = e.range_form(); // what interior vertices are tested against
    for( auto r : search_vertex(l,p,e,re) ){
      if( r.size() < prefix.size() || !std::equal(prefix.begin(), prefix.end(), r.begin()) ){ continue; }
      std::string encoded = lex::string::_string((lex::string)r); // encoded, so distinct rows stay distinct
      if( seen.insert(encoded).second ) co_yield r;
    }
    TRACE( traversal_stats::print(std::cerr); )
  }
  // Phase2 C2b.2a: search_leaf now takes (lattice&, path, optexpr) instead of
  // (rows, optexpr) -- it looks the vertex up itself via (l, p), matching
  // search_vertex's own lookup pattern. This is prerequisite plumbing for the
  // decoupled split_leaf entry point (C2b.2b), which needs the same (l, p) to
  // mutate the lattice. This step also accumulates upstream-style pass/fail
  // samples (mirrors the non-coroutine engine's lattice::iterator::pass/fail
  // bookkeeping -- store.h ~908 above; upstream:2160-2168's operator++ does
  // the same accumulation) but does NOT call split yet (that's C2b.2b) --
  // NO BEHAVIOR CHANGE in this step.
  // NOTE: `(path(),i)` below -- an EMPTY path, not `p` -- is deliberate and
  // UNCHANGED from before: this is the per-ROW precision check, which must
  // use the row's own point values. Substituting `p` here would replace the
  // row's actual value with the leaf's (coarser) admitted interval and could
  // wrongly admit rows that merely share the leaf's interval but differ in
  // value -- see PHASE2_PLAN.md C2b step 2 notes.
  static recursive_generator<qtl::row> search_leaf(const lattice &l, path p, const qtl::optexpr<qtl::basic_interval<lex::scalar, void>, qtl::intvec<>> &e){
    TRACE(std::cerr << __PRETTY_FUNCTION__ << "(" << p << ") " << __LINE__ << '\n'; )
      auto at = (*(l.m)).find(p);            // a lookup writes nothing
      if( at == (*(l.m)).end() || !at->second || !at->second->is_leaf() ){ co_return; }
      auto v = at->second;
      // Borrowed, not copied (see search_vertex): modifying the store while this is reading moves the bytes.
      const block &blk = v->leaf();
      const auto gen = blk.generation();
      sample<row> pass, fail;
      // A leaf sorted on column 0 (its first sorted_rows() rows) need only be read where a bound on column 0 in the predicate can match: the run of the sorted part between lower(lo) and upper(hi), found by
      // binary search, and the unsorted tail, which is read whole. The rows skipped cannot satisfy the predicate, so they are neither evaluated nor sampled (a leaf then rarely has enough failures to
      // split: a point lookup no longer splits the lattice at every id).
      std::size_t run_lo = 0, run_hi = blk.size(), tail_from = blk.size();
      bool sought = false; std::size_t tail_pref = 0;   // tail rows this lookup prefiltered
      struct col_bound{ int c; std::optional<std::string> lo, hi; };
      std::vector<col_bound> tail_bounds;   // of a sought leaf: the bounds of every column the predicate bounds (necessary for any row that can pass)
      if( qtl::use_leaf_seek && e.has_value() && blk.sorted_rows() > 0 ){
        // The sorted part is ordered by the whole row, so rows that agree on columns 0 to c-1 are sorted on column c: bounds on column 0, then (when column 0 is a POINT) on column 1, and so on,
        // narrow one contiguous run. Column 0 must be a point (a range is read whole: its failures split the leaf at its ends, section 54); a later column may be a point (and the next is tried)
        // or a range (and the narrowing stops there). Rows are sought only when the run is at most leaf_seek_max_run rows (section 66, 66d, 66e).
        std::size_t lo = 0, hi = blk.sorted_rows(); bool narrowed = false, c0_range = false;
        for( int c = 0; c < qtl::leaf_seek_max_columns; ++c ){
          const auto bd = e.value().column_bounds(c);
          if( !bd.lo && !bd.hi ){ break; }
          const bool point = bd.lo && bd.hi && *bd.lo == *bd.hi;
          if( c == 0 && !point ){ if( qtl::leaf_seek_range_fraction == 0 ){ break; } c0_range = true; }
          const std::size_t nlo = bd.lo ? blk.lower_in(c, std::string_view(*bd.lo), lo, hi) : lo;
          const std::size_t nhi = bd.hi ? blk.upper_in(c, std::string_view(*bd.hi), lo, hi) : hi;
          lo = nlo; hi = std::max(nlo, nhi); narrowed = true;
          if( !point ){ break; }
        }
        // A run that matches many rows (a prefix such as one value of column 0 among forty) must still be read whole: its failures are what teach the index to split on that column (section 55).
        // The limit is a judgement, not a measurement.
        // A RANGE on column 0 (a prefix search: col0 >= p and col0 < p+1) is sought when its run is a small part of the leaf: reading the whole leaf costs its size for every search until splits make it small,
        // and the failures that would teach the splits cost more than the run (a 1.76M-row leaf, 67,500 rows returned: 1135 ms as read whole, 80 ms sought; DESIGN_NOTES 74). Small runs of small leaves are still
        // read whole, so they keep teaching the index (sections 54, 55).
        if( narrowed && (c0_range ? (hi - lo) * qtl::leaf_seek_range_fraction <= blk.sorted_rows() : hi - lo <= qtl::leaf_seek_max_run) ){
          run_lo = lo; run_hi = hi; tail_from = blk.sorted_rows(); sought = true;
          if( qtl::use_tail_prefilter && blk.tail_rows() > 0 ){
            for( int c = 0; c < qtl::leaf_seek_max_columns; ++c ){ auto bd = e.value().column_bounds(c); if( bd.lo || bd.hi ){ tail_bounds.push_back({c, std::move(bd.lo), std::move(bd.hi)}); } }
          }
          ++traversal_stats::leaves_sought;
          traversal_stats::leaf_rows_skipped += blk.sorted_rows() - (hi - lo);
          traversal_stats::leaf_tail_rows_read += blk.size() - blk.sorted_rows();
        }
      }
      const std::pair<std::size_t,std::size_t> ranges[2] = { {run_lo, run_hi}, {tail_from, blk.size()} };
      for( int rg = 0; rg < 2; ++rg ){
	const std::size_t from = ranges[rg].first, to = ranges[rg].second;
	if( to <= from ){ continue; }
	auto it = blk.cursor_at(from);
	for( std::size_t idx = from; idx < to; ++idx, ++it ){
	  if( rg == 1 && !tail_bounds.empty() ){          // a tail row whose column lies outside the bounds cannot satisfy the predicate (a row without the column cannot either): no expansion, no evaluation
	    const row_cursor rc = *it; bool maybe = true;
	    for( auto const &b : tail_bounds ){
	      const auto cv = rc.column_view((std::size_t)b.c);
	      if( !cv || (b.lo && *cv < std::string_view(*b.lo)) || (b.hi && std::string_view(*b.hi) < *cv) ){ maybe = false; break; }
	    }
	    if( !maybe ){ ++traversal_stats::tail_prefiltered; ++tail_pref; continue; }
	  }
	  row i = (*it).expand();
	  TRACE(std::cerr << "i = " << i << "\n"; );
	  ++traversal_stats::leaf_rows_evaluated;
	  if( (path(),i).satisfies(e) == kleen::T ){
	    ++traversal_stats::rows_yielded;
	    pass.push_back(i);
	    TRACE( std::cerr<< "co_yield i\n"; )
	    co_yield i;
	    if( blk.generation()!=gen ){ throw std::runtime_error("dtree: the store was modified while a query was reading it"); }
	  }else{
	    if( !(rg == 1 && sought) ){ fail.push_back(i); } // tail failures say nothing about where the sorted part should split
	    TRACE(std::cerr << "fail(" << i << ")" << '\n';)
	  }
	}
      }
      // Phase2 C2b.2b: on leaf exhaustion, teach the store where to split
      // (mirrors upstream operator++'s trigger, upstream:2185-2189) -- fires
      // once per full leaf traversal here (the coroutine iterates a leaf to
      // completion in one call, unlike the old engine's per-++ resumption).
      split_leaf(l, p, e, pass, fail);
      if( tail_merge_rows && split_on_read && tail_pref > tail_merge_rows ){   // the lookup paid for a long tail: merge it, if the leaf is still a leaf (a split has replaced it)
        auto now = (*(l.m)).find(p);
        if( now != (*(l.m)).end() && now->second == v && v->is_leaf() && v->leaf().tail_rows() > 0 ){ v->leaf().merge(); ++traversal_stats::tail_merges; }
      }
    TRACE( std::cerr << __FUNCTION__ << " co_return;\n"; )
      co_return;
  }
}; // end class store
inline store::replay_result store::replay(const std::string &path){
    replay_result r; const bool was = recorder::on(); recorder::on() = false; root.clear();     // every replay starts from an empty store
    std::ifstream in(path); std::string ln; store s; traversal_stats::reset();
    auto row_of = [](const std::string &cols){ row rw; std::size_t i = 0; while( i <= cols.size() && !cols.empty() ){ auto j = cols.find(',', i); if( j == std::string::npos ){ j = cols.size(); } const std::string c = cols.substr(i, j - i); if( c.empty() || c[0] != 'x' ){ return std::optional<row>(); } rw.push_back(lex::scalar(lex::raw(recorder::unhex(std::string_view(c).substr(1))))); i = j + 1; } return std::optional<row>(rw); };
    while( std::getline(in, ln) ){
      const auto t1 = ln.find('\t'); if( t1 == std::string::npos ){ continue; } const auto t2 = ln.find('\t', t1 + 1); if( t2 == std::string::npos ){ continue; }
      const std::string kind = ln.substr(t1 + 1, t2 - t1 - 1), what = ln.substr(t2 + 1);
      if( kind == "Q" ){
        if( what.find("=_") != std::string::npos ){ ++r.unreplayable; continue; }
        std::size_t i = 0; auto e = recorder::decode_node<expr, interval, lex::scalar>(what, i);
        ++r.queries; for( auto rw : s[e] ){ ++r.rows; unsigned long long h = 1469598103934665603ull; for( auto const &c : rw ){ for( unsigned char b : std::string_view(c._this._this) ){ h = (h ^ b) * 1099511628211ull; } } r.checksum += h; }
      }else if( kind == "I" || kind == "D" ){
        auto rw = row_of(what); if( !rw ){ ++r.unreplayable; continue; }
        if( kind == "I" ){ s[std::vector<lex::scalar>{}] = *rw; ++r.inserts; } else { s[std::vector<lex::scalar>(rw->begin(), rw->end())] = nullptr; ++r.deletes; }
      }else{ ++r.unreplayable; }
    }
    r.visited = traversal_stats::vertices_visited; r.evaluated = traversal_stats::leaf_rows_evaluated;
    for( auto &kv : *root.m ){ if( kv.second ){ ++r.vertices; if( kv.second->is_leaf() ){ ++r.leaves; } } }
    recorder::on() = was; return r;
  }
    //using expr=store::expr;
// using optexpr=store::optexpr;
  //

  
}; // end namespace qtl
#ifndef NDEBUG
/// Explicitly instantiate any STL stuff you need in order to debug
#ifdef DTREE_LEGACY_ITERATOR
template class std::vector<qtl::store::lattice::kve::iterator>; // stack
#endif
template class std::vector<lex::scalar>; // row
//__attribute__(used)
#endif

#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1 + defined TEST_H
namespace qtl{
#define BASE_T std::vector<row>
 class model:public BASE_T{
 public:
  using base_t=BASE_T;
#undef BASE_T
  using base_t::base_t;
  static inline base_t base;
  using requirements=path::requirements;
#define BASE_T std::tuple<model::base_t*,requirements>
  class lval:public BASE_T{
     public:
     using base_t=BASE_T;
    #undef BASE_T
     auto& predicate(){ return std::get<1>(*(base_t*)this); }
     auto& base(){ return std::get<0>(*(base_t*)this); }
     auto& cont(){ return std::get<0>(*(base_t*)this); }

     lval(const requirements &p):base_t(&model::base,p){}
     lval(const row  &p):base_t(&model::base,{p,{}}){}
     lval(const expr &p):base_t(&model::base,{(std::vector<lex::scalar>){},p}){}
     auto operator[](const store::optexpr &e){
       auto ret=*this;
       if( e && predicate().expr() ){
         ret.predicate().expr()=/* predicate().expr().value() & */e.value();
       }
     }
     auto operator[](const row &r){
       auto ret=*this;
       ret.predicate().prefix() =  ret.predicate().prefix() + r;
     }
     auto begin(){
       return iterator(this/*,model::base.begin()*/);
     }
     auto end(){
       return iterator(nullptr);
     }
#define BASE_T std::tuple<lval*,model::base_t::iterator>
     class iterator:public BASE_T{
     public:
      using base_t=BASE_T;
       using base_t::base_t;
      #undef BASE_T
       auto& it(){ return std::get<1>(*(base_t*)this); }
       auto it()const{ return  std::get<1>(*(base_t*)this); }
       auto r()const{ return  std::get<0>(*(base_t*)this); }
       auto& r(){ return  std::get<0>(*(base_t*)this); }
       auto end()const{ return model::base.end(); }
       auto operator*()const{
	 return *it();
       }
       bool satisfy(){
         NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
	   if( r()->predicate().expr().has_value() && r()->predicate().expr().value().cachevalue.has_value() ){
	     NOTRACE( std::cerr << r()->predicate().expr().value() << '\n'; );
          }
         while( it() != end()  && !r()->predicate().admits(*it()) ){
           ++it();
         }
	 if( it() != end() ){
	   NOTRACE( std::cerr << *it() << " satisfies\n"; )
	 }else{
      	   NOTRACE( std::cerr << "satisfy:end()\n"; )
	 }
	 return it() != end();
       }
       auto operator++(){
         ++it();
    	 satisfy();
       }
       auto operator!=(nullptr_t n)const{
         TRACE( std::cerr << __PRETTY_FUNCTION__ << ":" << __LINE__ << "\n"; )
	 return it()!=end();
       }
       auto operator!=(const iterator &e)const{
         TRACE( std::cerr << __PRETTY_FUNCTION__ << ":" << __LINE__ << "\n"; )
	 return it()!=e.it();
       }
       auto operator!=(const model::base_t::iterator &e)const{
         TRACE( std::cerr << __PRETTY_FUNCTION__ << ":" << __LINE__ << "\n"; )
	 return it()!=e;
       }
       template<typename T>
       auto operator==(const T& t)const{
	 return !(*this!=t);
       }
       iterator(lval*l):base_t(l,l->cont()->begin()){
	 satisfy();
       }
    }; // end class model::lval::iterator
     void operator=(const row &r){
       cont()->push_back(predicate().prefix()+r);
     }
     void operator=(nullptr_t n){
       for( auto p=cont()->begin(); p != cont()->end(); ){
	 if( predicate().admits(*p) ){
           p=cont()->erase(p);
         }else{
	   ++p;
         }
       }
     }
     lval operator[]( const expr &t ){
       lval ret=*this;
       store::conjoin(ret.predicate().expr(), t);
       return ret;
     }
  }; // end class model::lval
  lval operator[]( const requirements &r ){
    return lval(r);
  }
 }; // end class model
  class test{
  public:
    model m;
    store s;
    class lval{
  public:
      model::lval m;
      store::lval s;
      class iterator{
      public:
        model::lval::iterator m;  
        store::lval::iterator s;  
        std::set<row>srows;
        std::set<row>mrows;
        iterator(const model::lval::iterator &m, store::lval::iterator s):m(m),s(std::move(s)){}
        //iterator(nullptr_t n):m(n),s(n){}
        auto operator*(){ 
	 assert( s!=s.end() );
	 NOTRACE( std::cerr << "*s=" << *s; );
	 assert( m!=m.end() );
         return *m;
        }
        auto operator++(){
	  /*NO*/TRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
	    assert( m!=m.end() );
	    assert( s!=s.end() );
	  NOTRACE( std::cerr << "*m=" << *m << '\n'; )
	  NOTRACE( std::cerr << "*s=" << *s << '\n'; )
	    /**/assert( srows.size()==mrows.size() );
  	  srows.insert(*s); mrows.insert(*m);
	  assert( srows.size()==mrows.size() );
          ++s; ++m; 
 	  NOTRACE( std::cerr << (m.it()!=m.end()) << "," << (s.it()!=s.end()) << "," << std::distance(m.it(),m.end()) << '\n'; ) 
 	  NOTRACE( std::cerr << (m!=m.end()) << "," << (s!=s.end()) << "," << std::distance(m.it(),m.end()) << '\n'; ) 
	  if( m!=m.end() && !(s!=s.end()) ){ WARN( qtl::warn() << "*++m=" << *m << "\n"; ); }
	  if( s!=s.end() && !(m!=m.end()) ){ WARN( qtl::warn() << "*++s=" << *s << "\n"; ); }
          return m;
        } 
        auto operator!=(const iterator&e){
	  /*NO*/TRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
	    NOTRACE( std::cerr << std::distance(m.it(),e.m.it()) << '\n'; )
	    NOTRACE( std::cerr << std::distance(m.it(),m.end()) <<  '\n'; )
	  if( !(m!=e.m && s!=e.s) ){
            if( srows!=mrows ){
	      WARN( qtl::warn() << srows << " != " << mrows << "\n"; );
            }
	    assert( srows==mrows );
            if( !(m!=m.end()) ){
                    if( s!=s.end() ){
		      WARN( qtl::warn() << "m==m.end() but *s=" << *s << "\n"; );
                       assert(!(s!=s.end()));
                      }

               mrows.clear();
            }
	    if( !(s!=s.end()) ){
                 if( m!=m.end() ){
		   WARN( qtl::warn() << "s==s.end() but *m=" << *m << "\n"; );
		   TRACE( std::cerr << "srows = " << srows << "\n" << "mrows = " << mrows << "\n"; )
                       assert(!(m!=m.end()));
                  } 
                  srows.clear();
               }
	  }
	  NOTRACE( std::cerr << (s!=e.s) << ", " << (s!=s.end()) << '\n' );
	  NOTRACE( std::cerr << "=" << (m!=e.m) << '\n' );
          return m!=e.m;
        }
        auto operator!=(nullptr_t){
	  /*NO*/TRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
	  NOTRACE( std::cerr << std::distance(m.it(),m.end()) <<  std::boolalpha << (s.it()!=s.end()) << '\n'; )
	    TRACE( std::cerr << __LINE__ << " " <<  s->m_promise << "\n"; )
	  if( !(m/*.it()*/!=m.end() && s/*.it()*/!=s.end()) ){
	    TRACE( std::cerr << __LINE__ << " " <<  s->m_promise << "\n"; )
            if( srows!=mrows ){
	      TRACE( std::cerr << srows << " != " << mrows << "\n"; )
            }
            if( !(m!=m.end()) ){
	    TRACE( std::cerr << __LINE__ << " " <<  s->m_promise << "\n"; )
                    if( s!=s.end() ){
	    TRACE( std::cerr << __LINE__ << " " <<  s->m_promise << "\n"; )
		      TRACE( std::cerr << "m==m.end() but *s=" << *s << "\n"; )
   		      TRACE( std::cerr << "mrows=" << mrows << "\n"; )
   		      TRACE( std::cerr << "srows=" << srows << "\n"; )
                       assert(!(s!=s.end()));
                      } 
               mrows.clear();
	    }else if( !(s!=s.end()) ){
                 if( m!=m.end() ){
		   /*TRACE*/( std::cerr << "s==s.end() but *m=" << *m << "\n" );
		   /*  TRACE*/( std::cerr << "mrows=" << mrows << "\n" );
   		   /*   TRACE*/( std::cerr << "srows=" << srows << "\n" );
                   /*TRACE*/(std::cerr << "store::root=="<< store::root << '\n');
                       assert(!(m!=m.end()));
                  } 
                  srows.clear();
	    }else{
	      assert( srows==mrows );
            }
	  }
	  NOTRACE( std::cerr << "=" << (m/*.it()*/!=m.end()) << '\n' );
          return m/*.it()*/!=m.end();
	}
      }; // end class test::lval::iterator
      auto begin(){
      TRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
	return iterator(m.begin(),s.begin());
      }
      auto   end(){ return nullptr; }
      template<typename T>
       lval(const T&t):m(t),s(t){}
       auto operator=(const row &r){
	  /*NO*/TRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
	 m=r;
	 s=r;
	 return *this;
       }
       lval operator[](const expr &t){
	 TRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << t << ")" << '\n'; )
	 lval ret=*this;
	 ret.m=ret.m[t];
      	 store::conjoin(ret.s.predicate.expr(), t);
         TRACE( std::cerr << "ret.s.predicate=" << ret.s.predicate << "\n"; )
	 return ret;
       }
    }; // end class test::lval
     template<typename T> 
       lval operator[](T t){ return lval(t); }
     lval operator[](const row &t){ return lval(t); }
     lval operator[](const expr &t){ return lval(t); }
     lval operator[](const path::requirements &t){ return lval(t); }

    inline std::ostream &write(std::ostream &os=std::cout, int indent = 0)const{ 
      os << "{model=" << m.base << ",\nstore=" << s << "\n}"; 
      return os;
    }
    void clear(){
      m.base.clear();
      s.clear();
    }
  }; // end class test
  std::ostream &operator<<(std::ostream &os, const test &o){
    o.write(os);
    return os;
  }

}; // end namespace qtl
qtl::test pl;

std::stringstream fss;

#include "randstream.h"
qtl::randstream rnd(
#ifdef FUZZING
		    fss
#else
		    fss
		    //		    std::cin
#endif
		    );
//qtl::randstream rnd;

lex::string rndletter(const std::string &l/*="etaoinshrdlcumwfgypbvkjxqz "*/){
 TRACE( std::cerr << __PRETTY_FUNCTION__  << '\n'; )      
  lex::string ret;
  ret += l[std::min(rnd(0,l.size()-1),rnd(0,l.size()-1))];
 TRACE( std::cerr << __FUNCTION__ << "=" << ret << '\n'; )      
  return ret;
}

char rndletter(const std::vector<std::tuple<char,double>>&v={
  {'j', 0}, // 1856837400
  {'q', 0.000658531709342035}, // 2645182452
  {'z', 0.00159665182779566}, // 2869381994
  {'x', 0.00261428483608388}, // 8033735169
  {'k', 0.00546346772804997}, // 15871199801
  {'w', 0.0110922257088303}, // 18823068302
  {'b', 0.0177678707297557}, // 19927128290
  {'v', 0.0248350731972909}, // 31403271727
  {'p', 0.0359723166679975}, // 43988161156
  {'y', 0.0515728204907197}, // 53654593742
  {'g', 0.0706015471476535}, // 54403556552
  {'f', 0.0898958952098342}, // 55683243089
  {'m', 0.109644087083343}, // 61046421702
  {'c', 0.131294342745273}, // 80192822158
  {'u', 0.159734913929734}, // 88471612094
  {'d', 0.191111577250123}, // 112406534620
  {'l', 0.230976816599849}, // 127031390303
  {'h', 0.276028795085596}, // 148835849712
  {'s', 0.328813775893403}, // 182348473613
  {'a', 0.393484086834081}, // 199634202053
  {'r', 0.464284821632451}, // 202746627058
  {'t', 0.53618938520912}, // 211685951157
  {'i', 0.611264300901314}, // 215475320731
  {'o', 0.68768312534012}, // 215513933277
  {'n', 0.764115643808311}, // 240780091585
  {'e', 0.849508864176989}, // 424334265762
  {'_', 1}, // 721541698508
 }){
  //TRACE(
  //  std::cerr << __PRETTY_FUNCTION__  << '\n';
  //)
  return std::get<0>(v[ rnd( (std::function<double(int)>) [&v](int i){ return std::get<1>(v[i]); },0,(int)v.size()-1) ]);
}
  static const  std::vector<std::tuple<char,double>>firstletter={
  {'x', 0}, // 197814014
  {'z', 0.000274154653028423}, // 310614372
  {'q', 0.000704641723480882}, // 1618537734
  {'k', 0.00294780762414442}, // 3329551342
  {'j', 0.00756230370785633}, // 3699092905
  {'y', 0.012688955310458}, // 5597531872
  {'v', 0.0204466938910204}, // 6021346133
  {'u', 0.0287918056779773}, // 8756866813
  {'g', 0.0409281338085724}, // 12144016371
  {'n', 0.0577587846165732}, // 16865281870
  {'l', 0.0811327377850096}, // 17849942291
  {'e', 0.105871352792167}, // 20666094536
  {'r', 0.134512933145365}, // 20923663849
  {'d', 0.163511484292535}, // 23443194288
  {'m', 0.196001906310384}, // 28321763080
  {'f', 0.235253640671078}, // 29853272312
  {'h', 0.276627926278868}, // 31166010615
  {'p', 0.3198215638461}, // 32017544261
  {'b', 0.364195360020605}, // 32739156230
  {'c', 0.409569253584481}, // 38719371814
  {'w', 0.463231255231875}, // 40841702982
  {'s', 0.519834640824769}, // 49164447263
  {'i', 0.587972694889644}, // 50371493120
  {'o', 0.657783619503091}, // 56635008916
  {'a', 0.736275283994706}, // 71583139170
  {'t', 0.835483880418196}, // 118705240355
    //  {'*', 1}, // 721541698508
  };
  static const  std::vector<std::tuple<char,double>>aftervowel={
  {'j', 0}, // 702148282
  {'h', 0.000519554901361867}, // 1818119757
  {'q', 0.00186487334082534}, // 2032787446
  {'z', 0.00336903522239805}, // 2428152560
  {'k', 0.00516574767779129}, // 6569807805
  {'x', 0.0100270795838817}, // 7822482438
  {'y', 0.0158153285843685}, // 11337207914
  {'w', 0.0242043001028907}, // 14326768892
  {'b', 0.0348053984596582}, // 15246312147
  {'i', 0.0460869132147805}, // 20061499829
  {'g', 0.060931428016039}, // 22589847566
  {'p', 0.077646794733881}, // 23221457180
  {'v', 0.0948295212375595}, // 26182493335
  {'e', 0.114203267625326}, // 27090173912
  {'u', 0.134248652618128}, // 29278739085
  {'o', 0.155913467283739}, // 31946059253
  {'a', 0.17955196657169}, // 33020986674
  {'f', 0.203985858833612}, // 46064930414
  {'m', 0.238071622469343}, // 46832599605
  {'c', 0.272725423229188}, // 55767848946
  {'d', 0.313990865303292}, // 59732713813
  {'l', 0.358190110717368}, // 77839834065
  {'t', 0.415787726985074}, // 109117254393
  {'s', 0.496529082901449}, // 115130853334
  {'r', 0.581720203753118}, // 148247229494
  {' ', 0.691415800354927}, // 190766841729
  {'n', 0.832573800991643}, // 226266786604
    //  {'*', 1}, // 1351441936472
  };
  static const  std::vector<std::tuple<char,double>>afterconsonant={
  {'x', 0}, // 211252731
  {'z', 9.64728913117558e-05}, // 441229434
  {'q', 0.000297969359680866}, // 612395006
  {'j', 0.000577632096224139}, // 1154689118
  {'w', 0.00110494455865891}, // 4496299410
  {'b', 0.0031582718800749}, // 4680816143
  {'v', 0.00529586255109894}, // 5220778392
  {'k', 0.00768003805496109}, // 9301391996
  {'f', 0.011927709433364}, // 9618312675
  {'m', 0.0163201091382358}, // 14213822097
  {'n', 0.0228111424507874}, // 14513304981
  {'p', 0.0294389407631623}, // 20766703976
  {'c', 0.0389224819514656}, // 24424973212
  {'g', 0.0500766467985644}, // 31813708986
  {'y', 0.0646050293416057}, // 42317385828
  {'l', 0.083930131290618}, // 49191556238
  {'d', 0.106394464111029}, // 52673820807
  {'r', 0.130449044450104}, // 54499397564
  {'u', 0.155337311848399}, // 59192873009
  {'s', 0.182368951047552}, // 67217620279
  {'t', 0.213065255633602}, // 102568696764
  {'h', 0.259905354164218}, // 147017729955
  {'a', 0.327044015121221}, // 166613215379
  {'o', 0.403131356299122}, // 183567874024
  {'i', 0.486961389999597}, // 195413820902
  {'e', 0.576201118240997}, // 397244091850
  {' ', 0.757610778205498}, // 530774856779
    //  {'*', 1}, // 2189762617535
  };

lex::string rndstring(int w=2){
  // TRACE(
  std::cerr << __FUNCTION__  << "(" << w << ")" << '\n';
  //)      
  lex::string ret;
  char c=' ';
 constexpr double l=4;
  double p=exp(-l);
  double s=p;
  //  double u=rnd(0,262143)/262144.0;
  int i=1;
  while( rnd(0.9/i) && !rnd.eof() ){
    ++i;
    std::cerr << "rnd(" << 0.9/i << ")\n"; 
  }
  while( ret.size()<i || (c==' '&&rnd(1.0/ret.size())) ){
  //while( ret.empty()|| s<u ){
  //    s += (p *= l/++i);
    switch( c ){
    case ' ':{
      c=rndletter( firstletter );
    };break;
    case 'a':case 'e':case'i':case'o':case'u':{
      c=rndletter( aftervowel );
    };break;
    default:{
      c=rndletter( afterconsonant );
    };break;
    }
    if( c==' ' && --w<0  ){ break; }
    ret += c;
  }
  //TRACE(
  //  std::cerr << __FUNCTION__ << "=" << ret << '\n';
  //)      
  return ret;
}

qtl::row rndrow(){
  // TRACE(
  //   std::cerr << __PRETTY_FUNCTION__  << '\n';
  //   )      
  qtl::row ret;
  for( auto i=rnd(0,3)+rnd(0,2); i>0; --i ){
    ret.push_back(rndstring(ret.size()));
    //TRACE(
    //  std::cerr << __FUNCTION__ << "=" << ret  << '\n';
    //)      
  }
#if 0
  if( ret.size() > 1  && ret[0].size()>1  ){
    std::string s=ret[0];
   TRACE( std::cerr << "s=" << s  << '\n'; )      
    auto p=std::find(s.begin(),s.end(),' ');
    if( p==s.end() ){ --p; }
     s.erase(p,s.end());
     TRACE( std::cerr << "s=" << s  << '\n'; )      
      ret[0]=s;
     TRACE( std::cerr << "ret=" << ret  << '\n'; )      
  }
#endif
 TRACE( std::cerr << __FUNCTION__ << "=" << ret << '\n'; )      
  return ret;
}
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *Data, size_t Size) {
  int seed=0;
  std::cerr << __FUNCTION__ << '(';
 std::cerr << (void*)Data << "," << Size << ")\n";
 if( Size==0 ){
   return 0;
 }
  if( Size > 4 ){
    seed = *(int *)Data;
    Data +=4;
    Size -=4;
  }
    std::cerr << "seed=" << seed << "\n";
    rnd.seed(seed);
    std::cerr << "Size=" << Size << "\n";

  //  std::mt19937 gen(seed);

  std::cerr <<  "pl.m.base.size()=" <<  pl.m.base.size() << "\n";
  pl.clear();
  std::cerr <<  "pl.m.base.size()=" <<  pl.m.base.size() << "\n";
  std::string s((char *)Data,Size);
  std::cerr << "s.size()=" << s.size() << "\n";
  std::cerr << "s.front()=" << (int)s.front() << "\n";

  //  std::cerr << "fss.eof()=" << fss.eof() << "\n";
  //  std::cerr << "fss.fail()=" << fss.fail() << "\n";
  //  std::cerr << "fss.bad()=" << fss.bad() << "\n";
  //  std::cerr << "fss.tellg()=" << fss.tellg() << "\n";
  //  std::cerr << "fss.eof()=" << fss.eof() << "\n";
  //  std::cerr << "fss.fail()=" << fss.fail() << "\n";
  //  std::cerr << "fss.bad()=" << fss.bad() << "\n";
  fss.str(s);
  //  std::cerr << "fss.eof()=" << fss.eof() << "\n";
  //  std::cerr << "fss.fail()=" << fss.fail() << "\n";
  //  std::cerr << "fss.bad()=" << fss.bad() << "\n";
  //  std::cerr << "fss.clear()" << "\n";
  fss.clear();
  std::cerr << "fss.eof()=" << fss.eof() << "\n";
  std::cerr << "fss.fail()=" << fss.fail() << "\n";
  std::cerr << "fss.bad()=" << fss.bad() << "\n";

  std::cerr << "fss.tellg()=" << fss.tellg() << "\n";
  std::cerr << "fss.peek()=" << (int)fss.peek() << "\n";

pid_t pid = getpid();
  std::string tempname="p." + std::to_string(getpid())+".tmp";
int bs=0;
  

using namespace lex::literals;
#if 0
//    TRACE( std::cout << std::boolalpha << (std::is_same_v<lex::string,lex::interval<lex::string>>) << "\n"; )
{
    auto t=lex::tuple{"AA\0BB"_s,"YY\0ZZ"_s};
    TRACE( std::cout << decltype(t)::depth << "\n"; )
    TRACE( std::cout << "lt:" << qtl::visible(t._this) << "\n" );
    decltype(t)::std_t st=t;
    auto [t0,t1]=st;
    TRACE( std::cout << qtl::visible(t0._this)<< "," << qtl::visible(t1._this) << "\n" );
    auto lv=lex::vector{"c\0d"_s,"c\0d"_s};
    TRACE( std::cout << decltype(lv)::depth << "\n"; )
    TRACE( std::cout << "lv:" << qtl::visible(lv._this) << "\n" );
    auto sv=(decltype(lv)::std_t)lv;
    TRACE( std::cout << sv << "\n" );

    auto b0 = --"c\0d"_s;
    TRACE( std::cout << b0 << "\n" );
    TRACE( std::cout << "b0.value()._this:"<< qtl::visible(b0.value()._this) << "\n" );
    decltype(b0)::lex_t l0=b0;
    TRACE( std::cout << "l0._this" << qtl::visible(l0._this) << "\n" );
 
   auto b1 = "c\0d"_s++;
    TRACE( std::cout << b1 << "\n" );
    TRACE( std::cout << "b1.value()._this:"<<qtl::visible(b1.value()._this) << "\n" );
    decltype(b0)::lex_t l1=b1;
    TRACE( std::cout << "l1._this" << qtl::visible(l1._this) << "\n" );
}


{    
    auto cd_ef = ("cd"_s <= x::x <= "ef"_s);
    TRACE( std::cout << "cd_ef=" << cd_ef << '\n'; )
     lex::interval li=cd_ef;
    TRACE( std::cout << "lex::interval="<<qtl::visible(li._this) << '\n'; )
      qtl::interval qi=li;
    TRACE( std::cout << "qtl::interval="<<(qtl::interval)li << '\n'; )
    NOTRACE( std::cout << qtl::type_name<decltype(cd_ef)>() << '\n'; )
 }
#endif

  std::set<qtl::row> uniq;
  
  std::vector<std::string>ops={"<","<=","=",">=",">","!="};
  const std::deque<long>pos0={0,0,0};
  std::deque<long>pos={0,0,0};
  pos=pos0;
  while( !fss.eof() ){
    auto r=rndrow();
    //TRACE(  std::cerr << " pl.m.base.size()=" <<  pl.m.base.size() << "\n"; )
    TRACE( std::cerr << "r=" << r << '\n'; )
      if( r.size()>1 && !uniq.count(r) ){
	//std::cerr << __LINE__ << "\n";
	  int n=1+(rnd(0,rnd(0,std::max(r.size(),(size_t)2)-2)));
          auto k=qtl::row(r.begin(),r.begin()+n);
          auto v=qtl::row(r.begin()+n,r.end());
          std::cerr << '[' << k <<  "]=" <<  v << '\n';
	  pl[k]=v;      
	  uniq.insert(r);
    }else if( pl.m.base.size() ){
	//	std::cerr << __LINE__ << "\n";
	int o=rnd(0,ops.size()+1);
	int m=rnd(0,pl.m.base.size()-1);
        r=pl.m.base[m];
        TRACE( std::cerr << "m[" << m << "]==" << r << '\n'; )
	if( o>ops.size() ){
	    TRACE( std::cerr << '[' << r <<  "]=nullptr" << '\n'; )
	     //pl[r]=nullptr;      
	    //if( rnd(0,log(pl.m.base.size())) > r.size() ){
	    // int n=rnd(0,r.size()-1); 
	    //  NOTRACE( std::cerr << '[' << "col."<<n << "=" << r[n] <<  "]=nullptr" << '\n'; )
	    //}
	}else if( o==ops.size() ){
	  //std::cerr << __LINE__ << "\n";
	    int n=rnd(1,r.size()-1); 
	    while( ((r[n]=rndstring(n)), uniq.count(r)) ){}
	    //n=1+(rnd(0,rnd(0,std::max(r.size(),(size_t)2)-2)));
          auto k=qtl::row(r.begin(),r.begin()+n);
          auto v=qtl::row(r.begin()+n,r.end());
          std::cerr << '[' << k <<  "]=" <<  v << '\n';
	  pl[k]=v;      
	  uniq.insert(r);
	}else{
	  //std::cerr << __LINE__ << "\n";
    	    int n=rnd(0,r.size()-1); 
            auto k=qtl::row(r.begin(),r.begin()+(n>1?rnd(0,n-1):0));
	    //int o=rnd(0,ops.size()-1);
	    auto op=ops[o];

    	    std::cerr << "pl[" << k << "][ " << "col."<<n << op << r[n] <<  " ]" << '\n';

	    std::ostringstream s;
            s<<n;
	    qtl::expr col=qtl::expr(qtl::op::column,s.str());
	    qtl::expr val=qtl::expr(qtl::op::lit,qtl::interval(r[n]));

	    NOTRACE( std::cerr << col.stringify() << op << val.stringify() << "\n"; )
	      qtl::op cmp=std::vector<qtl::op>{qtl::op::less,qtl::op::less_equal,qtl::op::equal_to,qtl::op::greater_equal,qtl::op::greater,qtl::op::not_equal_to}[o];

	    qtl::expr e(cmp,{col,val});
	    NOTRACE( std::cerr << e.stringify() << "\n"; )
	    NOTRACE( pl.write(); )
	    for( auto r:pl[k][ e ] ){
		std::cerr << r << "\n";
            }
	}
    }
    TRACE( std::cerr << "m.size()=" << pl.m.base.size() << '\n'; )
      if( pl.m.base.size()==10 ){
	;TRACE( std::cerr << "debughook\n"; );
      }
      NOTRACE(  pl.s.write(); )
	if( bs!=pl.m.base.size() && rnd(1.0/sqrt(1.0+pl.m.base.size())) ){
	  bs=pl.m.base.size();
	qtl::store::root.save(tempname);
	qtl::store::root.get(tempname);
      }
      //std::cerr << __LINE__ << '\n';
      //   std::cerr << pos.size() << '\n';
    pos.pop_front();
    //std::cerr << __LINE__ << '\n';
    pos.push_back(rnd.tellg());
    std::cerr << pos.back() << '\n';
    static auto p2=[](long n){ return n & -n; };
    static auto m2=[](long n){ return p2(n)-1; };
    static auto next_power_2=[](long n){
      n -= 1;
      n |= n>>1;
      n |= n>>2;
      n |= n>>4;
      n |= n>>8;
      return n+1;
    };
    //std::cerr << __LINE__ << '\n';
    long m=m2(pos[0])|m2(pos[1])|3;
    //std::cerr << __LINE__ << '\n';
    long s=next_power_2(pos.back()&m)+(pos.back()&~m);
    //std::cerr << __LINE__ << '\n';
    TRACE( qtl::cerr << pos << "->" << s << "=" << std::oct << s << std::dec << '\n'; )

    TRACE( qtl::cerr << m2(pos[0]) << "|" << m2(pos[1]) << "|3 = " << m << '\n'; )
    TRACE( qtl::cerr << "np2(" << (pos.back()&m) << ")+" << (pos.back()&~m) << "\n"; )
    // std::cerr << s << '\n';
    rnd.seekg(s);
    pos.back()=s;
    std::cerr << s<< "," << rnd.tellg() << '\n';
  }
//  TRACE( pl.s.write(); )
//  qtl::store::root.save("s.");

TRACE( std::cerr << pl.m.base.size() << " root:" << qtl::store::root << "\n"; );
  return 0;  // Non-zero return values are reserved for future use.
}


#ifndef FUZZING
// Which sections of this test run (DESIGN_NOTES 70). DTREE_SECTIONS=45i,55 runs only those; unset runs every section, as before; DTREE_LIST_SECTIONS=1 prints the id of each section in order and runs none.
static bool dtree_section(const char *id){
  if( std::getenv("DTREE_LIST_SECTIONS") ){ std::cout << id << "\n"; return false; }
  const char *e = std::getenv("DTREE_SECTIONS"); if( !e || !*e ){ return true; }
  const std::string want = std::string(",") + e + ",", have = std::string(",") + id + ",";
  return want.find(have) != std::string::npos;
}
int main( int argc, char *argv[] ){ 
std::ifstream in;
 std::streambuf *cinbuf;
if( argc==2 && std::strcmp(argv[1],"dict")==0 ){
  std::cout << "\"@\"\n\"?\"\n";
   exit(0);
   for( auto i='@'; i<='_'; ++i ){ std::cout << '"' <<  i << '"'<< '\n'; }
   exit(0);
 }else if(  argc==2 && std::strcmp(argv[1],"fuzz")==0 ){
  for( auto i='@'; i<='_'; ++i ){ std::cout << i;  }
   std::cout << '\n';
   exit(0);
 }
if( argc==2 ){
  if(std::ifstream is{argv[1], std::ios::binary | std::ios::ate}) {
        auto size = is.tellg();
        std::string str(size, '\0'); // construct string to stream size
        is.seekg(0);
        if( is.read(&str[0], size) ){
	  LLVMFuzzerTestOneInput((uint8_t *)&str[0],size);
	  exit(0);
        }
    }
}

using namespace lex::literals;
#if 0
    auto cd_ef = ("cd"_s < x::x < "ef"_s);
    TRACE( std::cout << "cd_ef=" << cd_ef << '\n'; )
     lex::interval li=cd_ef;
    TRACE( std::cout << "lex::interval="<<qtl::visible(li._this) << '\n'; )
      qtl::interval qi=li;
    TRACE( std::cout << "qtl::interval="<<(qtl::interval)li << '\n'; )
    NOTRACE( std::cout << qtl::type_name<decltype(cd_ef)>() << '\n'; )
//exit(1);
     qtl::store::path p{{"ab"_s},{cd_ef},(1 <= x::x < 2)};
      TRACE( std::cout << qtl::type_name<decltype(p)>() << '\n'; )
    TRACE( std::cout << "p=" << p << '\n'; )
    qtl::store::path::lex_t lp=p;
    TRACE( std::cout << lp << '\n'; )
    qtl::store::path p2=lp;
    TRACE( std::cout << "p2=" << lp << '\n'; )
    assert(!qtl::store::path::lexicographical_less()(p2,p));
    assert(!qtl::store::path::lexicographical_less()(p,p2));
    //    exit(1);
  }
#endif
  std::set<qtl::row> uniq;  
#if 0
  pl[{ "12"_s, "34"_s }] = { "56"_s, "78"_s };
  uniq.insert({"12"_s, "34"_s,"56"_s, "78"_s});
  std::cerr << &pl << "\n";
  pl[{ "12"_s }] = { "56"_s, "78"_s, "12"_s };
  uniq.insert({"12"_s, "56"_s, "78"_s, "12"_s});
  std::cerr << &pl << "\n";
  pl[{ "12"_s, "34"_s, "56"_s }] = {{ "xyz"_s }};
  uniq.insert({"12"_s, "56"_s, "78"_s, "xyz"_s});
  pl[{ "foo"_s }]                = {{ "bar"_s }};
  uniq.insert({"foo"_s,"bar"_s});
  std::cerr << "save:" << qtl::store::root << "\n";
  qtl::store::root.save();
  qtl::store::root.get();
  std::cerr << "get:" << qtl::store::root << "\n";
  qtl::store::root.save("s2");
#else
  {
    static std::vector<qtl::row> data={
      {"A0"_s,"a1"_s,"12"_s},
      {"A0"_s,"a1"_s,"22"_s},
      {"A0"_s,"a1"_s,"32"_s},
      {"A0"_s,"a1"_s,"42"_s},

      {"A0"_s,"b1"_s,"12"_s},
      {"A0"_s,"b1"_s,"22"_s},
      {"A0"_s,"b1"_s,"32"_s},

      {"B0"_s,"a1"_s,"12"_s},
      {"B0"_s,"a1"_s,"22"_s},
      {"B0"_s,"a1"_s,"32"_s},

      {"B0"_s,"b1"_s,"12"_s},
      {"B0"_s,"b1"_s,"22"_s},
      {"B0"_s,"b1"_s,"32"_s},
      {"B0"_s,"b1"_s,"42"_s},

    };
    for( auto d:data ){
      pl[qtl::row()]=d;
    }
    static std::vector<qtl::expr>queries={
      (qtl::expr(qtl::op::column,std::string("1")) < qtl::expr(qtl::op::lit,qtl::interval("b"_s))),
      (qtl::expr(qtl::op::column,std::string("0")) <= qtl::expr(qtl::op::lit,qtl::interval("A0"_s))),
      (qtl::expr(qtl::op::column,std::string("1")) <  qtl::expr(qtl::op::lit,qtl::interval("b"_s))),
      qtl::expr(qtl::op::lit,qtl::kleen::T),
    };
    for( auto q:queries ){
      TRACE( std::cerr << "root:" << qtl::store::root << "\n"; );
      std::cerr <<  q.stringify() << "\n"; 
      for( auto r: pl[q] ){
	std::cerr << r << "\n";	
      }
     TRACE( qtl::store::dumpconfluence(); )
    }

    // §36d Defaults. Every switch and tuning constant that the library ships with, asserted, so that a change
    // is a decision made here and in DESIGN_NOTES, not a leftover from an experiment. Several planted faults
    // (interval_guard_off, tail_prefilter_off) were caught only by one randomized run; this catches them at once.
    // Touches no store state.
    if( dtree_section("36d") )
    {
      int bad=0;
      auto expect=[&](const char *name, bool ok){ if( !ok ){ std::cerr << "default changed: " << name << "\n"; ++bad; } };
      expect( "use_function_ranges",           qtl::use_function_ranges );
      expect( "use_arithmetic_ranges",         qtl::use_arithmetic_ranges );
      expect( "use_sampled_split_candidates",  qtl::use_sampled_split_candidates );
      expect( "use_leaf_seek",                 qtl::use_leaf_seek );
      expect( "use_tail_prefilter",            qtl::use_tail_prefilter );
      expect( "store::tail_merge_rows==4096",  qtl::store::tail_merge_rows==4096 );
      expect( "use_canonical_range_guard",     qtl::use_canonical_range_guard );
      expect( "store::use_leaf_ranges",        qtl::store::use_leaf_ranges );
      expect( "store::split_on_read",          qtl::store::split_on_read );
      expect( "block::auto_merge",             qtl::block::auto_merge );
      expect( "leaf_seek_max_columns==8",      qtl::leaf_seek_max_columns==8 );
      expect( "leaf_seek_max_run==256",        qtl::leaf_seek_max_run==256 );
      expect( "leaf_seek_range_fraction==16",  qtl::leaf_seek_range_fraction==16 );
      expect( "block::merge_fraction==16",     qtl::block::merge_fraction==16 );
      expect( "block::merge_min_tail==64",     qtl::block::merge_min_tail==64 );
      if( bad ){ std::cerr << bad << " default(s) differ from DESIGN_NOTES\n"; exit(1); }
      std::cerr << "§36d: " << 13 << " defaults as documented\n";
    }

    // §36e Hints of an affine predicate, no store. `a*col + b <op> k` cuts at x0 = (k-b)/a; the boundary lies just above x0 for > and <=
    // when a > 0, and the other way when a < 0 (the operator flips). Expected values are worked out by hand below, not by the formula in
    // tree.h: for 2x+1 > 995 the passes are x > 497, so the cut is above 497; for -2x > 10 they are x < -5, so the cut is below -5.
    // Second guard for the planted fault affine_hint_flip (was caught only by §45f). Touches no store state.
    if( dtree_section("36e") )
    {
      int bad=0;
      using qtl::op;
      auto c0 = qtl::expr(op::column, std::string("0"));
      auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      auto lin = [&](double a, double b){ return bin(op::plus, bin(op::multiplies, c0, lit(a)), lit(b)); };
      auto cuts = [](const auto &h, double v, qtl::sign s){ auto it = h.find(0); return it != h.end() && it->second.count(qtl::boundary_t(lex::scalar{lex::number(v)}, s)) == 1; };
      struct one{ op o; double a, b, k; double x0; bool above; const char *what; };
      const one table[] = {
        { op::greater,       2,  1, 995,  497, true, "2x+1 > 995: x > 497" },
        { op::less_equal,    2,  1, 995,  497, true, "2x+1 <= 995: x <= 497" },
        { op::greater_equal, 2,  1, 995,  497, false, "2x+1 >= 995: x >= 497" },
        { op::less,          2,  1, 995,  497, false, "2x+1 < 995: x < 497" },
        { op::greater,      -2,  0,  10,   -5, false, "-2x > 10: x < -5" },
        { op::less_equal,   -2,  0,  10,   -5, false, "-2x <= 10: x >= -5, cut at -5 from below" },
        { op::greater_equal,-2,  0,  10,   -5, true, "-2x >= 10: x <= -5" },
        { op::less,         -2,  0,  10,   -5, true, "-2x < 10: x > -5" },
        { op::greater,      -4,  8,   0,    2, false, "-4x+8 > 0: x < 2" },
        { op::less,         -4,  8,   0,    2, true, "-4x+8 < 0: x > 2" },
      };
      for( const auto &t : table ){
        auto h = bin(t.o, lin(t.a,t.b), lit(t.k)).hints();
        if( !cuts(h, t.x0, t.above ? qtl::sign(1) : qtl::sign(-1)) ){ ++bad; std::cerr << "§36e FAIL hint of " << t.what << "\n"; }
        // and not the other side: one cut at x0, not two
        if( cuts(h, t.x0, t.above ? qtl::sign(-1) : qtl::sign(1)) ){ ++bad; std::cerr << "§36e FAIL hint of " << t.what << " also cuts the other side\n"; }
      }
      { auto h = bin(op::equal_to, lin(-2,0), lit(10)).hints(); if( !cuts(h,-5,qtl::infi) || !cuts(h,-5,qtl::supre) ){ ++bad; std::cerr << "§36e FAIL hint of -2x = 10 (both sides)\n"; } }
      if( bad ){ std::cerr << bad << " hint failure(s)\n"; exit(1); }
      std::cerr << "§36e: " << (sizeof table/sizeof *table) << " affine hints as worked out by hand\n";
    }

    // §36f A handle with a PREFIX returns only the rows under it, when the store holds rows under other prefixes too. The model (the oracle of every other
    // section) filters by prefix in requirements::admits (path.h); a mutant that skipped that comparison (random mutant rand9_6, `r != p.end()` to `==`)
    // survived every section, because none read a prefix handle over a store with several prefixes. Counted explicitly, and through qtl::test, which
    // compares the model with the store row by row (the mutant aborts there). Rows: (A,0..5) and (B,0..5).
    if( dtree_section("36f") )
    {
      // pl.clear() clears the MODEL as well as the store. The model is static state that the preamble of main fills before any section runs; store::root.clear() leaves it,
      // and a read of every row through qtl::test then aborts with the model holding rows the store never had (found by chasing that abort, 2026-12-30: DESIGN_NOTES 70).
      qtl::test pl; pl.clear();
      for( int i=0;i<6;++i ){ pl[qtl::row()] = qtl::row{lex::scalar(std::string("A")), lex::scalar(i)}; pl[qtl::row()] = qtl::row{lex::scalar(std::string("B")), lex::scalar(i)}; }
      int bad=0;
      for( auto const &c : std::vector<std::pair<std::string,long>>{{"A",6},{"B",6},{"C",0}} ){
        long n=0;
        for( auto r : pl[qtl::row{lex::scalar(c.first)}] ){ (void)r; ++n; }
        if( n != c.second ){ ++bad; std::cerr << "§36f FAIL prefix '" << c.first << "': " << n << " rows, expected " << c.second << "\n"; }
      }
      { long n=0; auto h = pl[qtl::expr(qtl::op::lit,qtl::kleen::T)]; for( auto r : h ){ (void)r; ++n; }               // no prefix: every row
        if( n != 12 ){ ++bad; std::cerr << "§36f FAIL every row: " << n << " rows, expected 12\n"; } }
      if( bad ){ std::cerr << bad << " prefix handle failure(s)\n"; exit(1); }
      std::cerr << "§36f: prefix handles return only their rows (A 6, B 6, C 0; every row 12)\n";
    }

    // §36g The lattice's invariants (store::check): quiet on a lattice grown by inserts and by reads that split it, and it names the damage on one that is damaged (one row in
    // the wrong leaf; a null vertex). The soak (tools/soak/soak.cpp) calls check() after every operation. Uses the store alone: no model.
    if( dtree_section("36g") )
    {
      using qtl::op;
      qtl::store::root.clear(); qtl::store st; std::mt19937_64 g(5); int bad = 0;
      auto leaves = [&]{ long n = 0; for( auto &kv : *qtl::store::root.m ){ if( kv.second && kv.second->is_leaf() ){ ++n; } } return n; };
      auto healthy = [&](const char *after){ const std::string c = qtl::store::check(); if( !c.empty() ){ ++bad; std::cerr << "§36g FAIL check() after " << after << ": " << c << "\n"; } };
      healthy("nothing");
      auto col0 = qtl::expr(op::column, std::string("0"));
      auto lit = [](long v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(lex::scalar((int)v)))); };
      for( int i = 0; i < 3000; ++i ){ st[qtl::row()] = qtl::row{lex::scalar((int)(g() % 1000)), lex::scalar((int)(g() % 50))}; if( i % 500 == 0 ){ healthy("inserts"); } }
      healthy("3000 inserts");
      for( int q = 0; q < 60; ++q ){                                                   // reads split the lattice (store::split_on_read)
        const long a = g() % 900;
        long n = 0; for( auto r : st[qtl::expr(op::logical_and, {qtl::expr(op::greater_equal, {col0, lit(a)}), qtl::expr(op::less, {col0, lit(a + 40)})})] ){ (void)r; ++n; }
        if( q % 10 == 0 ){ healthy("a split-on-read query"); }
      }
      healthy("60 range queries");
      if( leaves() < 3 ){ ++bad; std::cerr << "§36g FAIL the lattice has only " << leaves() << " leaf: nothing was split, so the routing check saw nothing\n"; }
      // damage 1: a row put into a leaf it does not route to
      {
        qtl::block *victim = nullptr; qtl::path vpath;
        for( auto &kv : *qtl::store::root.m ){ if( kv.second && kv.second->is_leaf() && !(kv.first.size() == 0) && kv.second->leaf().size() > 0 ){ victim = &kv.second->leaf(); vpath = kv.first; break; } }
        if( !victim ){ ++bad; std::cerr << "§36g FAIL no split leaf to damage\n"; }
        else{
          // a row that routes somewhere else: column 0 far outside this leaf's range (the leaf's own rows' smallest value, minus and plus a lot)
          const int far = (int)(g() % 2) ? 100000 : -100000; const qtl::row stray{lex::scalar(far), lex::scalar(0)}; victim->insert(stray);
          const std::string c = qtl::store::check();
          if( c.rfind("store 3: ", 0) != 0 ){ ++bad; std::cerr << "§36g FAIL a misrouted row: got \"" << c << "\", wanted a 'store 3' report\n"; }
          else{ std::cerr << "§36g the misrouted row is reported (store 3)\n"; }
          victim->erase(stray); healthy("the stray row removed again");
        }
      }
      // damage 2: a null vertex
      { qtl::path np; np = np + qtl::segment(0, qtl::interval(lex::scalar(123456), lex::scalar(123457))); (*qtl::store::root.m)[np] = nullptr;
        const std::string c = qtl::store::check(); if( c.rfind("store 1: a null vertex", 0) != 0 ){ ++bad; std::cerr << "§36g FAIL a null vertex: got \"" << c << "\", wanted 'store 1: a null vertex'\n"; } else { std::cerr << "§36g the null vertex is reported (store 1)\n"; }
        qtl::store::root.m->erase(np); healthy("the null vertex removed again"); }
      if( bad ){ std::cerr << bad << " lattice invariant failure(s)\n"; exit(1); }
      std::cerr << "§36g: the lattice's invariants hold after inserts and splits (" << leaves() << " leaves), and damage is named\n";
      qtl::store::root.clear();
    }

    // §36h merge-on-read and compact(): a leaf with a long unsorted tail is merged by the lookups that pay for it (store::tail_merge_rows), and by compact(); answers do not change (DESIGN_NOTES 72)
    // A lattice of 6000 rows whose leaves keep a tail; lookups that seek and prefilter it. With the switch off (0), with a read-only store (split_on_read false) the tails stay (controls: a merge that
    // happens anyway is a write a reader must not make); with it on (threshold 8) the tails of the leaves that were looked up go, the answers match the model throughout, the lattice passes check(),
    // and tail_merges counts the merges. compact() then leaves no tail anywhere, returns the number of leaves it merged, and the second call merges none.
    if( dtree_section("36h") )
    {
      using qtl::op;
      const int N = 6000; int bad = 0;
      auto c0 = qtl::expr(op::column, std::string("0")), c1 = qtl::expr(op::column, std::string("1"));
      auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      std::vector<qtl::row> rows;
      for( int i=0; i<N; ++i ){ rows.push_back(qtl::row{lex::scalar(lex::number((double)(i%60))), lex::scalar(lex::number((double)(i/60))), lex::scalar(lex::number((double)i))}); }
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv; for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e).admits(qtl::intvec<lex::scalar>(ivv));
      };
      auto want_of = [&](const qtl::expr &e){ std::set<qtl::row> w; for( auto const &r : rows ){ if( adm(e, r) == qtl::kleen::T ){ w.insert(r); } } return w; };
      auto eq = [&](const qtl::expr &c, double v){ return bin(op::equal_to, c, lit(v)); };
      std::vector<qtl::expr> qs;
      for( int k=0; k<150; ++k ){ qs.push_back(bin(op::logical_and, eq(c0, (k*7)%60), eq(c1, (k*13)%100))); }
      auto tails = [&]{ std::size_t t = 0; for( auto &kv : *qtl::store::root.m ){ if( kv.second && kv.second->is_leaf() ){ t += kv.second->leaf().tail_rows(); } } return t; };
      auto leaves_with_tail = [&]{ std::size_t t = 0; for( auto &kv : *qtl::store::root.m ){ if( kv.second && kv.second->is_leaf() && kv.second->leaf().tail_rows() > 0 ){ ++t; } } return t; };
      auto run = [&](qtl::test &pl, const char *what){ int wrong = 0; for( auto const &q : qs ){ std::set<qtl::row> got; for( auto r : pl.s[q] ){ got.insert(r); } if( got != want_of(q) ){ ++wrong; } }
        if( wrong ){ ++bad; std::cerr << "§36h FAIL " << what << ": " << wrong << " of " << qs.size() << " lookups differ from the model\n"; } };
      const auto saved = qtl::store::tail_merge_rows; const bool saved_split = qtl::store::split_on_read;
      struct setting{ const char *name; std::size_t rows; bool split; bool merges; } settings[] = { {"threshold 0 (off)", 0, true, false}, {"read-only store", 8, false, false}, {"threshold 8", 8, true, true} };
      for( auto const &st : settings ){
        qtl::store::root.clear(); qtl::test pl; pl.clear();
        for( auto const &r : rows ){ pl[qtl::row()] = r; }
        const std::size_t t0 = tails(), lt0 = leaves_with_tail();
        if( t0 < 64 ){ ++bad; std::cerr << "§36h FAIL the lattice needs an unsorted tail (has " << t0 << " rows)\n"; }
        qtl::store::tail_merge_rows = st.rows; qtl::store::split_on_read = st.split;
        qtl::traversal_stats::reset(); run(pl, st.name);
        const auto merged = qtl::traversal_stats::tail_merges;
        qtl::store::split_on_read = saved_split;
        const std::string c = qtl::store::check(); if( !c.empty() ){ ++bad; std::cerr << "§36h FAIL check() after " << st.name << ": " << c << "\n"; }
        if( st.merges ){ if( merged == 0 || tails() >= t0 ){ ++bad; std::cerr << "§36h FAIL " << st.name << ": " << merged << " merges, tail rows " << t0 << " -> " << tails() << " (wanted fewer)\n"; } }
        else if( merged != 0 || tails() != t0 ){ ++bad; std::cerr << "§36h FAIL " << st.name << ": " << merged << " merges, tail rows " << t0 << " -> " << tails() << " (wanted none)\n"; }
        std::cerr << "§36h " << st.name << ": " << lt0 << " leaves with a tail (" << t0 << " tail rows) -> " << tails() << " tail rows, " << merged << " merges\n";
      }
      // the default threshold (4096) is far above these tails: nothing is merged by reads
      qtl::store::tail_merge_rows = saved; qtl::store::root.clear();
      { qtl::test pl; pl.clear(); for( auto const &r : rows ){ pl[qtl::row()] = r; }
        const std::size_t t0 = tails(); qtl::traversal_stats::reset(); run(pl, "default threshold"); if( qtl::traversal_stats::tail_merges != 0 || tails() != t0 ){ ++bad; std::cerr << "§36h FAIL the default threshold merged a short tail\n"; } }
      // random inserts between point lookups with a threshold of 1 (a merge at nearly every lookup that meets a tail): every lookup equals the model, the lattice passes check(), and merges did happen
      {
        qtl::store::tail_merge_rows = 1; qtl::store::root.clear(); qtl::test pl; pl.clear();
        std::mt19937_64 g(36); std::vector<qtl::row> have; int wrong = 0; unsigned long merges = 0;
        auto mk = [&](long i){ return qtl::row{lex::scalar(lex::number((double)(i%97))), lex::scalar(lex::number((double)(i/97))), lex::scalar(lex::number((double)i))}; };
        for( long i = 0; i < 4000; ++i ){ have.push_back(mk(i)); pl[qtl::row()] = have.back(); }
        for( int step = 0; step < 600; ++step ){
          if( g() % 3 == 0 ){ const long i = 4000 + (long)(g() % 100000); have.push_back(mk(i)); pl[qtl::row()] = have.back(); }
          const long k = (long)(g() % 4000);
          auto q = bin(op::logical_and, eq(c0, (double)(k%97)), eq(c1, (double)(k/97)));
          std::set<qtl::row> got, want; for( auto r : pl.s[q] ){ got.insert(r); }
          for( auto const &r : have ){ if( r[0] == lex::scalar(lex::number((double)(k%97))) && r[1] == lex::scalar(lex::number((double)(k/97))) ){ want.insert(r); } }
          if( got != want ){ ++wrong; }
          merges = qtl::traversal_stats::tail_merges;
          if( step % 100 == 0 ){ const std::string c = qtl::store::check(); if( !c.empty() ){ ++bad; std::cerr << "§36h FAIL check() in the random run: " << c << "\n"; } }
        }
        if( wrong ){ ++bad; std::cerr << "§36h FAIL random inserts and lookups: " << wrong << " of 600 lookups differ from the model\n"; }
        if( merges == 0 ){ ++bad; std::cerr << "§36h FAIL the random run merged no leaf on read\n"; }
        std::cerr << "§36h random inserts and lookups, threshold 1: 600 lookups equal the model, " << merges << " leaves merged on read\n";
        qtl::store::tail_merge_rows = saved;
      }
      // compact()
      qtl::store::root.clear();
      { qtl::test pl; pl.clear(); for( auto const &r : rows ){ pl[qtl::row()] = r; }
        { const auto rf = qtl::leaf_seek_range_fraction; qtl::leaf_seek_range_fraction = 0;          // ranges on column 0 are read whole here: their failures split the lattice (a seek would leave it one leaf)
        for( int q = 0; q < 40; ++q ){ std::size_t n = 0; for( auto r : pl.s[bin(op::logical_and, bin(op::greater_equal, c0, lit((double)q)), bin(op::less, c0, lit((double)q + 1.5)))] ){ (void)r; ++n; } }   // reads split the lattice
          qtl::leaf_seek_range_fraction = rf; }
        for( int i = N; i < N + 1500; ++i ){ rows.push_back(qtl::row{lex::scalar(lex::number((double)(i%60))), lex::scalar(lex::number((double)(i/60))), lex::scalar(lex::number((double)i))}); pl[qtl::row()] = rows.back(); }   // and new rows leave a tail in several leaves
        const std::size_t lt = leaves_with_tail();
        if( lt < 3 ){ ++bad; std::cerr << "§36h FAIL compact() needs several leaves with a tail (has " << lt << ")\n"; } qtl::traversal_stats::reset();
        const std::size_t n = qtl::store::compact();
        if( n != lt || n == 0 || tails() != 0 || qtl::traversal_stats::tail_merges != n ){ ++bad; std::cerr << "§36h FAIL compact(): returned " << n << " for " << lt << " leaves with a tail; tail rows left " << tails() << "\n"; }
        if( qtl::store::compact() != 0 ){ ++bad; std::cerr << "§36h FAIL a second compact() merged something\n"; }
        const std::string c = qtl::store::check(); if( !c.empty() ){ ++bad; std::cerr << "§36h FAIL check() after compact(): " << c << "\n"; }
        run(pl, "after compact()");
        std::cerr << "§36h compact(): " << n << " leaves merged, no tail left, second call 0\n"; }
      qtl::store::tail_merge_rows = saved; qtl::store::split_on_read = saved_split; { qtl::test done; done.clear(); }   // clear() empties the static model rows too; a later section sees them otherwise
      if( bad ){ std::cerr << bad << " tail-merge failure(s)\n"; exit(1); }
      std::cerr << "§36h PASSED\n";
    }

    // §37 JOIN validation: store T1×T2 cross product, query with column(0)==column(2)
    // T1 = {("A","1"),("B","2"),("C","3")}, T2 = {("A","x"),("B","y"),("C","z")}
    // Expected: 3 matching rows where T1.key == T2.key
    if( dtree_section("37") )
    {
      qtl::test jpl;
      std::vector<qtl::row> t1 = {{"A"_s,"1"_s}, {"B"_s,"2"_s}, {"C"_s,"3"_s}};
      std::vector<qtl::row> t2 = {{"A"_s,"x"_s}, {"B"_s,"y"_s}, {"C"_s,"z"_s}};

      for(auto& r1 : t1)
        for(auto& r2 : t2)
          jpl[qtl::row()] = r1 + r2;  // store [t1_key, t1_val, t2_key, t2_val]

      // column(0)==column(2): T1.key == T2.key
      auto join_key_eq =
        qtl::expr(qtl::op::column, std::string("0")) ==
        qtl::expr(qtl::op::column, std::string("2"));

      std::cerr << "\n§37 JOIN test: " << join_key_eq.stringify() << "\n";
      std::set<qtl::row> result;
      for(auto r : jpl[join_key_eq]){
        std::cerr << "  " << r << "\n";
        result.insert(r);
      }

      std::set<qtl::row> expected = {
        {"A"_s,"1"_s,"A"_s,"x"_s},
        {"B"_s,"2"_s,"B"_s,"y"_s},
        {"C"_s,"3"_s,"C"_s,"z"_s},
      };
      assert(result == expected);
      std::cerr << "§37 JOIN test PASSED (" << result.size() << " rows)\n";
    }

    // §38 SEARCH/MATCH: regex operators using re_interval NFA engine
    if( dtree_section("38") )
    {
      qtl::test rpl;
      rpl[qtl::row()] = qtl::row{"apple"_s};
      rpl[qtl::row()] = qtl::row{"banana"_s};
      rpl[qtl::row()] = qtl::row{"apricot"_s};
      rpl[qtl::row()] = qtl::row{"cherry"_s};

      // SEARCH: column(0) SEARCH "an" — unanchored, finds "banana"
      auto search_expr = qtl::expr(qtl::op::search, {
        qtl::expr(qtl::op::column, std::string("0")),
        qtl::expr(qtl::op::lit, std::string("an"))
      });
      std::cerr << "\n§38 SEARCH test: " << search_expr.stringify() << "\n";
      std::set<qtl::row> search_result;
      for(auto r : rpl[search_expr]){
        std::cerr << "  " << r << "\n";
        search_result.insert(r);
      }
      std::set<qtl::row> search_expected = {qtl::row{"banana"_s}};
      assert(search_result == search_expected);
      std::cerr << "§38 SEARCH test PASSED (" << search_result.size() << " rows)\n";

      // MATCH: column(0) MATCH "a.*" — full-string, finds "apple" and "apricot"
      auto match_expr = qtl::expr(qtl::op::match, {
        qtl::expr(qtl::op::column, std::string("0")),
        qtl::expr(qtl::op::lit, std::string("a.*"))
      });
      std::cerr << "§38 MATCH test: " << match_expr.stringify() << "\n";
      std::set<qtl::row> match_result;
      for(auto r : rpl[match_expr]){
        std::cerr << "  " << r << "\n";
        match_result.insert(r);
      }
      std::set<qtl::row> match_expected = {qtl::row{"apple"_s}, qtl::row{"apricot"_s}};
      assert(match_result == match_expected);
      std::cerr << "§38 MATCH test PASSED (" << match_result.size() << " rows)\n";
    }

    // §38b F3 regression: Xfunc results must not freeze across evaluations
    // of the same expr node. The bug (tree.h:264 eval() guard narrowed to
    // `if(!cachevalue)`, combined with Xfunc unconditionally writing
    // t.cachevalue) meant a function-of-a-column's first computed result
    // was silently reused for every later evaluation, regardless of the
    // actual argument — e.g. NUMERIC_TO_STRING(column) would return row 0's
    // string for every subsequent row. Exercise the *same* expr node (same
    // mutable cachevalue slot) with two different "row" column vectors,
    // mirroring how a single predicate instance is reused across rows
    // during store traversal.
    if( dtree_section("38b") )
    {
      auto fexpr = qtl::expr(qtl::operation(qtl::op::function, std::string("NUMERIC_TO_STRING")),
                              { qtl::expr(qtl::op::column, std::string("0")) });
      std::vector<qtl::interval> row1{ qtl::interval(1) };
      std::vector<qtl::interval> row2{ qtl::interval(2) };
      auto r1 = fexpr.eval({}, qtl::intvec<lex::scalar>(row1));
      auto r2 = fexpr.eval({}, qtl::intvec<lex::scalar>(row2));
      std::stringstream s1, s2;
      s1 << r1; s2 << r2;
      std::cerr << "\n§38b F3 test: NUMERIC_TO_STRING(col0) row1=" << s1.str()
                << " row2=" << s2.str() << "\n";
      assert( s1.str().find('1') != std::string::npos );
      assert( s2.str().find('2') != std::string::npos );  // fails if frozen at row1's value
      assert( s1.str() != s2.str() );
      std::cerr << "§38b F3 test PASSED\n";
    }

    // §39 F2 regression: MATCH interval pruning vs linear-scan oracle.
    // Xmatch (tree.h) drops the ±ε boundary encoding when passing vertex
    // interval bounds to nfa_intersects_interval, which treats hi as
    // exclusive — a subtree whose inclusive upper bound is exactly a matching
    // string gets pruned and its rows silently vanish from results.
    // Oracle: nfa_match over every inserted key (same predicate Xmatch applies
    // to point values), so store results must equal the linear scan exactly.
    // (Fixed by F2: Xmatch now passes ±ε openness flags to
    // nfa_intersects_interval; the assert below is unconditional.)
    if( dtree_section("39") )
    {
      int f2_failures = 0;

      // (a) Eval-level: exercise the Xmatch interval branch directly through
      // the traversal contract, optexpr::admits(per-column intervals).
      // As of 2026-07 no end-to-end query reaches this branch (traversal only
      // ever presents point operands — verified by instrumentation), so this
      // is the only test that pins its semantics before pruning is wired in.
      {
        auto match_expr = qtl::expr(qtl::op::match, {
          qtl::expr(qtl::op::column, std::string("0")),
          qtl::expr(qtl::op::lit, std::string("abc"))
        });
        struct icase { qtl::interval iv; qtl::kleen forbid; const char *why; };
        const icase cases[] = {
          // inclusive hi == the only matching string: F here silently drops rows
          { "aa"_s <= x::x <= "abc"_s, qtl::kleen::F, "hi inclusive, hi matches" },
          // matching string strictly inside: must never be F
          { "ab"_s <= x::x <= "abd"_s, qtl::kleen::F, "match interior" },
          // inclusive lo == the only matching string
          { "abc"_s <= x::x <= "abz"_s, qtl::kleen::F, "lo inclusive, lo matches" },
          // exclusive hi == the only matching string: T/U would be a
          // wrong-direction fix (must stay prunable); F expected, forbid T
          { "aa"_s <= x::x < "abc"_s, qtl::kleen::T, "hi exclusive, hi matches" },
        };
        for( const auto &c : cases ){
          std::vector<qtl::interval> ivv{c.iv};
          qtl::kleen k = qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(match_expr)
                      .admits(qtl::intvec<lex::scalar>(ivv));
          std::cerr << "§39a MATCH 'abc' admits " << c.iv << " = " << k << "\n";
          if( k == c.forbid ){
            ++f2_failures;
            std::cerr << "§39a FAIL (" << c.why << "): got " << k << "\n";
          }
        }
      }

      // (b) End-to-end model comparison: qtl::test cross-checks store against
      // the linear-scan model internally; on top of that, verify against an
      // independent nfa_match oracle. The backing store is shared across the
      // qtl::test instances above, so check both directions relative to our
      // keys instead of set equality: no key row may go missing (the F2
      // pruning failure mode), and every returned row must actually match
      // (point-semantics check).
      qtl::test bpl;
      std::vector<std::string> keys;
      for(char a='a';a<='e';++a){
        keys.push_back(std::string{a});
        for(char b='a';b<='e';++b){
          keys.push_back(std::string{a,b});
          for(char c='a';c<='e';++c){
            keys.push_back(std::string{a,b,c});
          }
        }
      }
      for( const auto &k : keys ){
        bpl[qtl::row()] = qtl::row{lex::string(k)};
      }

      for( std::string pat : {"abc", "eee", "ab.", ".*c", "b.*", "c*"} ){
        auto match_expr = qtl::expr(qtl::op::match, {
          qtl::expr(qtl::op::column, std::string("0")),
          qtl::expr(qtl::op::lit, pat)
        });
        std::set<qtl::row> got;
        for( auto r : bpl[match_expr] ){ got.insert(r); }
        auto n = qtl::regex_to_nfa(pat);
        for( const auto &k : keys ){        // no matching key row may be missing
          if( qtl::nfa_match(n, k) && !got.count(qtl::row{lex::string(k)}) ){
            ++f2_failures;
            std::cerr << "§39b MATCH '" << pat << "' missing: " << k << "\n";
          }
        }
        for( const auto &r : got ){         // every returned row must match
          if( r.size()==1 && !qtl::nfa_match(n, (std::string)r[0]) ){
            ++f2_failures;
            std::cerr << "§39b MATCH '" << pat << "' spurious: " << r << "\n";
          }
        }
      }

      if( f2_failures ){
        std::cerr << "§39 F2 regression: " << f2_failures << " failure(s)\n";
      }else{
        std::cerr << "§39 F2 regression test PASSED\n";
      }
      assert(f2_failures == 0);
    }

    // §40 F1 regression: exceptions thrown inside a recursive_generator body
    // must propagate to the consumer (previously unhandled_exception called
    // std::terminate). Covers: root throw mid-stream, nested-child throw,
    // child throwing before its first yield (sync completion), and a root
    // throwing before any yield (rethrow from begin()).
    if( dtree_section("40") )
    {
      struct f1_err {};
      { // direct: root yields once then throws; rethrown from operator++
        auto direct = []() -> recursive_generator<int> {
          co_yield 1;
          throw f1_err{};
        };
        bool caught = false; int got = 0;
        try { for( auto v : direct() ){ got = v; } }
        catch( const f1_err& ){ caught = true; }
        assert(caught && got == 1);
      }
      { // nested: child throws after yielding through the parent chain
        auto child  = []() -> recursive_generator<int> { co_yield 2; throw f1_err{}; };
        auto parent = [&]() -> recursive_generator<int> {
          co_yield 10;
          auto g = child();
          co_yield g;
          co_yield 99; // must never be reached
        };
        bool caught = false; int sum = 0;
        try { for( auto v : parent() ){ sum += v; } }
        catch( const f1_err& ){ caught = true; }
        assert(caught && sum == 12);
      }
      { // child throws before its first yield: rethrows at the co_yield in parent
        auto child0  = []() -> recursive_generator<int> { throw f1_err{}; co_return; };
        auto parent0 = [&]() -> recursive_generator<int> {
          co_yield 1;
          auto g = child0();
          co_yield g;
          co_yield 99;
        };
        bool caught = false; int sum = 0;
        try { for( auto v : parent0() ){ sum += v; } }
        catch( const f1_err& ){ caught = true; }
        assert(caught && sum == 1);
      }
      { // root throws before any yield: rethrown from begin()
        auto immediate = []() -> recursive_generator<int> { throw f1_err{}; co_return; };
        bool caught = false;
        try { for( auto v : immediate() ){ (void)v; } }
        catch( const f1_err& ){ caught = true; }
        assert(caught);
      }
      std::cerr << "§40 F1 exception propagation test PASSED\n";
    }

    // §41 F13: chained C++ comparisons on expr rewrite into conjunctions:
    // `lo < col < hi` builds lo<col && col<hi (with plain values on either
    // side), not less(less(lo,col),hi). Pinned by decision 2026-07-03.
    // Also covers the Xlogical fix: logical_and/or evaluate in the kleen
    // domain (T&&T was previously U, so conjunctions matched nothing).
    // Queries go through cpl.s (store) with an admits()-oracle: the backing
    // store is shared across qtl::test instances, so the model/store
    // comparison wrapper would report the other blocks' rows as divergence.
    if( dtree_section("41") )
    {
      qtl::test cpl;
      for( std::string k : {"a","b","c","d","e"} ){
        cpl[qtl::row()] = qtl::row{lex::string(k)};
      }
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv;
        for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e)
                 .admits(qtl::intvec<lex::scalar>(ivv));
      };
      auto col = qtl::expr(qtl::op::column, std::string("0"));
      auto band = "a"_s < col < "e"_s;   // value operands on both sides
      std::cerr << "§41 chained cmp: " << band.stringify() << "\n";
      assert(band.stringify().find("&&") != std::string::npos);
      // eval-level truth (kleen-domain conjunction)
      assert(adm(band, qtl::row{"b"_s}) == qtl::kleen::T);
      assert(adm(band, qtl::row{"a"_s}) == qtl::kleen::F);
      assert(adm(band, qtl::row{"e"_s}) == qtl::kleen::F);
      // store-level: exact agreement with the per-row oracle over ALL rows
      std::set<qtl::row> want, got;
      for( auto r : cpl.s[std::vector<lex::scalar>{}] ){
        if( adm(band, r) == qtl::kleen::T ){ want.insert(r); }
      }
      for( auto r : cpl.s[band] ){ got.insert(r); }
      if( got != want ){
        for( const auto &r : want ){ if( !got.count(r) ){ std::cerr << "§41 store missing: " << r << "\n"; } }
        for( const auto &r : got ){ if( !want.count(r) ){ std::cerr << "§41 store extra: " << r << "\n"; } }
      }
      assert(got == want);
      for( std::string k : {"b","c","d"} ){
        assert(got.count(qtl::row{lex::string(k)}));
      }
      assert(!got.count(qtl::row{"a"_s}) && !got.count(qtl::row{"e"_s}));
      std::cerr << "§41 F13 chained comparison test PASSED (" << got.size() << " rows)\n";
    }

    // §42 A1: WARN runtime sink (out.h). Two checks:
    // (a) the suite's own happy-path queries never trigger a WARN(...) call
    //     -- WARN sites (tree.h Xfunc fallthrough, store.h dedup_search's
    //     model/store divergence checks) fire only on genuine invariant
    //     violations, so a normal §37-style insert+query round trip should
    //     leave warn_count unchanged. Route warn_stream to nullptr (via
    //     qtl::warn()'s null-streambuf fallback) for the duration so a
    //     false-positive warning wouldn't spam stderr, and confirm the
    //     count.
    // (b) the WARN macro/sink mechanism itself: swap in an ostringstream
    //     and invoke WARN(...) directly -- both the counter and the
    //     stream-redirection must work, independent of any store logic.
    if( dtree_section("42") )
    {
      unsigned long before = qtl::warn_count;
      qtl::warn_stream = nullptr;
      {
        // qtl::test instances share one backing store within a process run
        // (see SONNET_FIX_INSTRUCTIONS.md / CODEBASE_GUIDE.md), so a
        // prefix-less query here would also pick up rows inserted by
        // earlier §-blocks; query cpl.s directly with the specific rows
        // just inserted instead of asserting an exact result count.
        qtl::test wpl;
        wpl[qtl::row()] = qtl::row{"warnsink_x"_s};
        wpl[qtl::row()] = qtl::row{"warnsink_y"_s};
        std::set<qtl::row> seen;
        for( auto r : wpl.s[qtl::row{"warnsink_x"_s}] ){ seen.insert(r); }
        for( auto r : wpl.s[qtl::row{"warnsink_y"_s}] ){ seen.insert(r); }
        assert(seen.count(qtl::row{"warnsink_x"_s}));
        assert(seen.count(qtl::row{"warnsink_y"_s}));
      }
      qtl::warn_stream = &std::cerr;
      assert(qtl::warn_count == before);
      std::cerr << "§42a WARN silent-stream suite-path test PASSED (0 warnings)\n";

      std::ostringstream oss;
      qtl::warn_stream = &oss;
      unsigned long before2 = qtl::warn_count;
      WARN( qtl::warn() << "x"; );
      qtl::warn_stream = &std::cerr;
      assert(qtl::warn_count == before2 + 1);
      assert(oss.str() == "x");
      std::cerr << "§42b WARN macro unit test PASSED\n";
    }

    // §43 B1: `constant_subtree`-gated memo (tree.h operation::eval()) vs.
    // the old F3 guard, which only ever memoized a *nullary* functab call
    // (`!v.empty()` always bypassed the cache for any function with
    // arguments, constant or not). COUNT_CALLS (tree.h functab, pure=true)
    // increments qtl::count_calls_counter on every real invocation; wrap it
    // around a constant literal-only subexpression vs. a column-dependent
    // one and evaluate the *same* expr node repeatedly (mirroring §38b's
    // "same mutable slot reused across rows" pattern).
    if( dtree_section("43") )
    {
      // COUNT_CALLS(1+1): the arg subtree is lit+lit -- no column, no
      // unresolved name -- so the whole function-call node is a
      // constant_subtree and should memoize: N repeated eval() calls on the
      // same node must invoke the underlying lambda exactly once. Under the
      // pre-B1 F3 guard this would NOT have memoized (v is non-empty: the
      // function has one argument), so this specifically exercises the new
      // structural rule, not just the old nullary case.
      auto one_plus_one = qtl::expr(qtl::op::plus,
        { qtl::expr(qtl::operation(qtl::op::lit,qtl::interval(1))),
          qtl::expr(qtl::operation(qtl::op::lit,qtl::interval(1))) });
      auto const_fexpr = qtl::expr(qtl::operation(qtl::op::function, std::string("COUNT_CALLS")),
                                    { one_plus_one });
      unsigned long before_const = qtl::count_calls_counter;
      for( int i=0;i<3;++i ){
        std::vector<qtl::interval> cols{ qtl::interval(i) }; // unused by this expr; varies to mimic per-row calls
        const_fexpr.eval({}, qtl::intvec<lex::scalar>(cols));
      }
      unsigned long const_calls = qtl::count_calls_counter - before_const;
      std::cerr << "§43 constant subexpr COUNT_CALLS(1+1): " << const_calls
                << " call(s) across 3 evaluations\n";
      assert( const_calls == 1 );

      // COUNT_CALLS(column(0)): the arg is a column reference -- not
      // constant -- so the function-call node is NOT a constant_subtree and
      // must evaluate fresh every time (F3's original concern: a per-row
      // function must not freeze).
      auto row_fexpr = qtl::expr(qtl::operation(qtl::op::function, std::string("COUNT_CALLS")),
                                  { qtl::expr(qtl::op::column, std::string("0")) });
      unsigned long before_row = qtl::count_calls_counter;
      for( int i=0;i<3;++i ){
        std::vector<qtl::interval> cols{ qtl::interval(i) };
        row_fexpr.eval({}, qtl::intvec<lex::scalar>(cols));
      }
      unsigned long row_calls = qtl::count_calls_counter - before_row;
      std::cerr << "§43 per-row COUNT_CALLS(column(0)): " << row_calls
                << " call(s) across 3 evaluations\n";
      assert( row_calls == 3 );

      std::cerr << "§43 B1 constant_subtree memo test PASSED\n";
    }

    // §44 C2b.2b: adaptive split trigger + interior pruning, end-to-end, on
    // a fresh 1,110-key single-column store (10 letters a..j x {1,2,3}
    // chars = 10+100+1000 -- the same dataset PHASE2_PLAN.md's C1
    // investigation used). A first selective query (col < "e") exhausts the
    // (initially single, flat) leaf and crosses split_leaf's fail threshold
    // (>2 -- store.h ~1294/~1517 above), committing a real interior vertex;
    // a second, identical query then actually walks that interior vertex and
    // prunes the non-matching child. Query dpl.s directly (not through the
    // qtl::test model-comparison wrapper -- the backing store is shared
    // across qtl::test instances in this binary (root[] is a single static
    // map -- see PHASE2_PLAN.md C2b step 2 risk note), so both the wrapper
    // AND a naive "want == got" oracle over just our own 1,110 keys would
    // wrongly flag earlier §-blocks' rows that also happen to satisfy
    // col0 < "e" (e.g. "apple", "A0", ...) as spurious. Oracle instead
    // mirrors §39b's tolerant, direction-split style: (1) none of *our*
    // known-matching keys may be missing from the result (unambiguous by
    // direct string comparison); (2) every row actually returned must
    // itself genuinely satisfy the predicate (checked via the same
    // admits()-based per-row oracle §41 uses) -- true regardless of which
    // §-block a row came from.
    if( dtree_section("44") )
    {
      qtl::test dpl;
      std::vector<std::string> keys44;
      for(char a='a';a<='j';++a){
        keys44.push_back(std::string{a});
        for(char b='a';b<='j';++b){
          keys44.push_back(std::string{a,b});
          for(char c='a';c<='j';++c){
            keys44.push_back(std::string{a,b,c});
          }
        }
      }
      assert(keys44.size() == 1110);
      for( const auto &k : keys44 ){
        dpl[qtl::row()] = qtl::row{lex::string(k)};
      }
      auto pred44 = qtl::expr(qtl::op::less, {
        qtl::expr(qtl::op::column, std::string("0")),
        qtl::expr(qtl::op::lit, std::string("e"))
      });
      auto adm44 = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv;
        for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e)
                 .admits(qtl::intvec<lex::scalar>(ivv));
      };
      int f44_failures = 0;
      auto check44 = [&](const std::set<qtl::row> &got, const char *pass){
        for( const auto &k : keys44 ){        // no matching key of OURS may be missing
          if( k < "e" && !got.count(qtl::row{lex::string(k)}) ){
            ++f44_failures;
            std::cerr << "§44 store missing (" << pass << "): " << k << "\n";
          }
        }
        for( const auto &r : got ){            // every returned row must genuinely match
          if( adm44(pred44, r) != qtl::kleen::T ){
            ++f44_failures;
            std::cerr << "§44 store spurious (" << pass << "): " << r << "\n";
          }
        }
      };

      qtl::traversal_stats::reset();
      std::set<qtl::row> got44a;
      for( auto r : dpl.s[pred44] ){ got44a.insert(r); } // triggers split_leaf on leaf exhaustion
      std::cerr << "§44 traversal_stats (pass 1, pre-split): ";
      qtl::traversal_stats::print(std::cerr);
      check44(got44a, "pass 1");

      qtl::traversal_stats::reset();
      std::set<qtl::row> got44b;
      for( auto r : dpl.s[pred44] ){ got44b.insert(r); } // now walks the split structure
      std::cerr << "§44 traversal_stats (pass 2, post-split): ";
      qtl::traversal_stats::print(std::cerr);
      check44(got44b, "pass 2");

      assert(f44_failures == 0);
      assert(qtl::traversal_stats::vertices_visited > 1);
      assert(qtl::traversal_stats::vertices_pruned > 0);
      std::cerr << "§44 C2b adaptive split trigger test PASSED (" << got44b.size() << " rows)\n";
    }

    // §45 C2c: interior-vertex pruning is exact. Oracle: the engine's own
    // per-row verdict over EVERY row in the (shared) store; a pruned query
    // must return exactly those rows. Covers operators that must not prune
    // (arithmetic, functions: interval evaluation of them rejected ranges
    // holding matching rows) as well as those that may.
    if( dtree_section("45") )
    {
      using qtl::op;
      qtl::test epl;
      const std::vector<double> nums45{-100,-10,-2,-1,-0.5,0,0.5,1,2,3,10,11,100};
      for( auto d : nums45 ){
        epl[qtl::row()] = qtl::row{lex::string(qtl::interval(d).l().value().raw())};
        for( std::string t : {"a","b","c","d","x"} ){ // two-column rows
          epl[qtl::row()] = qtl::row{lex::string(qtl::interval(d).l().value().raw()), lex::string(t)};
        }
      }
      auto col = [](const char *i){ return qtl::expr(op::column, std::string(i)); };
      auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      auto un  = [](op o, const qtl::expr &a){ return qtl::expr(o, {a}); };
      auto fn  = [](const char *n, const qtl::expr &a){
        return qtl::expr(qtl::operation(op::function, std::string(n)), {a});
      };
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv;
        for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e)
                 .admits(qtl::intvec<lex::scalar>(ivv));
      };
      const auto c0 = col("0");
      const auto lt = bin(op::less, c0, lit(1.0));
      const auto m  = bin(op::match, c0, lit(std::string("a.*")));
      const std::vector<qtl::expr> preds{
        lt, bin(op::greater, c0, lit(1.0)), bin(op::less_equal, c0, lit(0.0)),
        bin(op::greater_equal, c0, lit(0.0)), bin(op::equal_to, c0, lit(2.0)),
        bin(op::not_equal_to, c0, lit(2.0)), m, bin(op::match, c0, lit(std::string("b|ca"))),
        bin(op::logical_and, lt, bin(op::greater, c0, lit(-2.0))),
        bin(op::logical_or, lt, bin(op::greater, c0, lit(10.0))),
        un(op::complement, lt), un(op::complement, m),
        un(op::complement, bin(op::less, col("1"), lit(std::string("c")))),
        bin(op::less, c0, col("1")),
        bin(op::less, col("1"), lit(std::string("c"))),
        // unknown (standing in for an opaque part) under each transparent op
        un(op::complement, bin(op::search, c0, lit(std::string("a")))),
        un(op::complement, bin(op::less, bin(op::minus, lit(1.0), c0), lit(0.0))),
        bin(op::logical_or, bin(op::search, c0, lit(std::string("a"))), lt),
        bin(op::logical_and, bin(op::search, c0, lit(std::string("a"))), lt),
        // opaque: must not prune through any of these
        un(op::logical_not, lt), bin(op::search, c0, lit(std::string("a"))),
        bin(op::less, bin(op::plus, c0, lit(1.0)), lit(2.0)),
        bin(op::less, bin(op::minus, lit(1.0), c0), lit(0.0)),
        bin(op::less, bin(op::multiplies, c0, lit(-2.0)), lit(1.0)),
        bin(op::greater, fn("ABS", c0), lit(2.0)),
        bin(op::equal_to, fn("NUMERIC_TO_STRING", c0), lit(std::string("-100"))),
        // floor/ceil/trunc/round never decrease, so a range is answered by rounding its ends
        bin(op::equal_to, fn("FLOOR", c0), lit(0.0)), bin(op::less, fn("CEIL", c0), lit(1.0)),
        bin(op::greater, fn("TRUNC", c0), lit(-1.0)), bin(op::equal_to, fn("ROUND", c0), lit(2.0)),
        bin(op::equal_to, fn("ROUND", c0), lit(0.0)), bin(op::equal_to, fn("CEIL", c0), lit(-0.0)),
        bin(op::logical_and, bin(op::greater_equal, fn("FLOOR", c0), lit(-1.0)), bin(op::less_equal, fn("ROUND", c0), lit(1.0))),
      };
      // every operator OP_TABLE lets speak for a range must appear above
      std::set<op> used;
      std::function<void(const qtl::tree<qtl::operation<>>&)> walk =
        [&](const qtl::tree<qtl::operation<>> &t){
          used.insert(t.o);
          for( auto const &b:t.branches ){ walk(b); }
        };
      for( auto const &e:preds ){ walk(e); }
#define X(n,a,o_,f,p,c) \
      if( qtl::capability(op::n)!=qtl::range_capability::opaque && !used.count(op::n) ){ \
        std::cerr << "§45 no predicate exercises op::" #n "\n"; assert(false); \
      }
      OP_TABLE
#undef X
      int f45_failures = 0;
      std::vector<unsigned long> pruned45(preds.size()), want45(preds.size());
      for( int pass=0; pass<2; ++pass ){ // pass 2 sees pass 1's splits
        for( std::size_t n=0; n<preds.size(); ++n ){
          const auto &e = preds[n];
          std::set<qtl::row> want, got;
          for( auto r : epl.s[std::vector<lex::scalar>{}] ){
            if( adm(e, r) == qtl::kleen::T ){ want.insert(r); }
          }
          qtl::traversal_stats::reset();
          for( auto r : epl.s[e] ){ got.insert(r); }
          pruned45[n] += qtl::traversal_stats::vertices_pruned;
          want45[n] = want.size();
          if( got != want ){
            ++f45_failures;
            std::cerr << "§45 FAIL pass " << pass << " " << e.stringify()
                      << ": want " << want.size() << " rows, got " << got.size() << "\n";
          }
        }
      }
      for( std::size_t n=0; n<preds.size(); ++n ){
        std::cerr << "§45 rows=" << want45[n] << " pruned=" << pruned45[n]
                  << "  " << preds[n].stringify() << "\n";
      }
      assert(f45_failures == 0);
      // Exactness alone would be met by never pruning. So each predicate made
      // only of pruning and transparent operators must also prune, except two
      // that cannot: != and NOT MATCH (MATCH never says T over a range).
      for( std::size_t n=0; n<preds.size(); ++n ){
        used.clear();
        walk(preds[n]);
        bool opaque=false;
        for( auto o : used ){
          opaque = opaque || (o!=op::column && o!=op::lit &&
                              qtl::capability(o)==qtl::range_capability::opaque);
        }
        const bool cannot = used.count(op::not_equal_to) ||
          (used.count(op::complement) && used.count(op::match));
        if( !opaque && !cannot ){ assert(pruned45[n] > 0); }
      }
      // MATCH's interval branch is reached end to end. The boundaries it
      // prunes against come from earlier comparison queries: MATCH itself
      // contributes no split hints.
      qtl::traversal_stats::reset();
      for( auto r : epl.s[bin(op::match, c0, lit(std::string("aaa")))] ){ (void)r; }
      std::cerr << "§45 MATCH traversal_stats: ";
      qtl::traversal_stats::print(std::cerr);
      assert(qtl::traversal_stats::vertices_pruned > 0);
      std::cerr << "§45 C2c exact pruning test PASSED (" << preds.size() << " predicates)\n";
    }

    // §45b a function of a column may be answered over a leaf's range (FLOOR, CEIL, TRUNC, ROUND say so in functab:
    // range_exact). The column here holds numbers AND strings and arbitrary bytes, which share the byte space; a
    // leaf's range then spans both, and the answer over it must still hold every number's row. Compared with the
    // answer from evaluating each row; a control (a range answer one end too narrow) makes this fail.
    if( dtree_section("45b") )
    {
      using qtl::op;
      qtl::test epl;
      std::vector<std::string> junk{"a","abc","x","zz","~","","\x01x","\x81","\x82\x01","\xff","\xfe\xfe","\x03\xad\xfe\xfe\xfc\xff","\x7f"};
      std::mt19937_64 g(21);
      for( int i=0; i<60; ++i ){ std::string t(1+g()%5,'\0'); for( char &c : t ){ c=(char)(1+g()%255); } junk.push_back(t); }
      std::vector<double> nums;
      for( int k=-80; k<=80; ++k ){ nums.push_back(k/8.0); }
      for( double d : {-1e6,-123456.5,123456.5,1e6,1e30,-1e30,1e-30,-1e-30} ){ nums.push_back(d); }
      for( double d : nums ){ epl[qtl::row()] = qtl::row{lex::string(qtl::interval(d).l().value().raw())}; }
      for( auto const &t : junk ){ epl[qtl::row()] = qtl::row{lex::string(t)}; epl[qtl::row()] = qtl::row{lex::string(t), lex::string(std::string("c"))}; }
      auto c0 = qtl::expr(op::column, std::string("0"));
      auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      auto fn  = [](const char *n, const qtl::expr &a){ return qtl::expr(qtl::operation(op::function, std::string(n)), {a}); };
      std::vector<qtl::expr> preds;
      for( const char *f : {"FLOOR","CEIL","TRUNC","ROUND","ABS"} ){
        for( double d : {0.0,1.0,2.0,-1.0,5.0,1e6} ){
          preds.push_back(bin(op::equal_to, fn(f,c0), lit(d)));
          preds.push_back(bin(op::less, fn(f,c0), lit(d)));
          preds.push_back(bin(op::greater_equal, fn(f,c0), lit(d)));
        }
      }
      // the <cmath> functions that are monotone over their whole domain answer a range too (DESIGN_NOTES 76b): widened one unit in the 15th digit. The same comparisons, against a row-by-row evaluation;
      // thresholds at exact answers (SQRT(4) = 2, LN(1) = 0, EXP(0) = 1, ASIN(1) = 1.5707963267949 ...) are where a range end that was one digit too narrow would drop a row.
      const size_t first_cmath = preds.size();
      for( const char *f : {"SQRT","CBRT","EXP","EXPM1","LN","LOG10","LOG2","ASIN","ACOS","ATAN","SINH","TANH","TAN"} ){
        for( double d : {0.0,1.0,2.0,-1.0,0.5,5.0,1.5707963267949,3.0} ){
          preds.push_back(bin(op::equal_to, fn(f,c0), lit(d)));
          preds.push_back(bin(op::less, fn(f,c0), lit(d)));
          preds.push_back(bin(op::greater_equal, fn(f,c0), lit(d)));
        }
      }
      const size_t n_cmath = preds.size() - first_cmath;
      preds.push_back(bin(op::logical_and, bin(op::greater, fn("FLOOR",c0), lit(-3.0)), bin(op::less, fn("CEIL",c0), lit(4.0))));
      preds.push_back(bin(op::logical_or, bin(op::equal_to, fn("ROUND",c0), lit(0.0)), bin(op::equal_to, fn("TRUNC",c0), lit(2.0))));
      preds.push_back(bin(op::less, fn("SQRT",fn("ABS",c0)), lit(2.0)));             // a cmath call of a range_exact call
      preds.push_back(bin(op::less, fn("FLOOR",fn("CEIL",c0)), lit(1.0)));          // a call of a call
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv;
        for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e).admits(qtl::intvec<lex::scalar>(ivv));
      };
      int f45b = 0; unsigned long pruned = 0, wanted = 0, pruned_cmath = 0, wanted_cmath = 0;
      for( int pass=0; pass<3; ++pass ){
        for( size_t pi=0; pi<preds.size(); ++pi ){
          auto const &e = preds[pi]; const bool is_cmath = pi>=first_cmath && pi<first_cmath+n_cmath;
          std::set<qtl::row> want, got;
          for( auto r : epl.s[std::vector<lex::scalar>{}] ){ if( adm(e, r) == qtl::kleen::T ){ want.insert(r); } }
          qtl::traversal_stats::reset();
          for( auto r : epl.s[e] ){ got.insert(r); }
          pruned += qtl::traversal_stats::vertices_pruned; wanted += want.size();
          if( is_cmath ){ pruned_cmath += qtl::traversal_stats::vertices_pruned; wanted_cmath += want.size(); }
          if( got != want ){ ++f45b; std::cerr << "§45b FAIL pass " << pass << " " << e.stringify() << ": want " << want.size() << " rows, got " << got.size() << "\n"; }
        }
      }
      assert(f45b == 0);
      assert(wanted > 0);   // the predicates select something
      assert(pruned > 0);   // and the range answer is used
      assert(wanted_cmath > 0 && pruned_cmath > 0);   // also for the cmath functions: they select rows, and leaves are skipped (before 76b none was)
      std::cerr << "§45b rounding functions over mixed numbers and strings PASSED (" << preds.size() << " predicates, " << wanted << " rows wanted, " << pruned << " vertices pruned; of these the " << n_cmath << " cmath predicates: " << wanted_cmath << " rows, " << pruned_cmath << " vertices pruned)\n";
    }

    // §45c PACK and UNPACK are not range_exact: a comparison of a call over columns is U over a leaf's ranges, so no leaf is skipped
    // because of it, and the answer must be the rows that satisfy it row by row. A STORED pack (a string scalar in column 0)
    // compared with a constant pack is an ordinary scalar comparison, and does prune. Mixed numbers and strings, packs of one to
    // three components, rows of different widths. (Control, done by hand: mark PACK range_exact and answer a range with the pack of
    // the range's lower ends; this test then fails. See DESIGN_NOTES §52.)
    if( dtree_section("45c") )
    {
      using qtl::op;
      qtl::test epl;
      auto pack = [](std::vector<lex::scalar> parts){ lex::vector<lex::scalar> v(parts); return lex::scalar(std::string(v.view_())); };
      std::mt19937_64 g(33);
      std::vector<lex::scalar> pool;
      for( int k=-3; k<=6; ++k ){ pool.push_back(lex::scalar(k)); }
      for( double d : {0.5,-2.5,1e6,-1e6} ){ pool.push_back(lex::scalar(lex::number(d))); }
      for( const char *t : {"","a","ab","b","zz","\x01","\x7e","\xff"} ){ pool.push_back(lex::scalar(std::string(t))); }
      auto pick = [&]{ return pool[g()%pool.size()]; };
      for( int k=0; k<500; ++k ){
        const int shape = g()%6;
        if( shape<3 ){ qtl::row r; for( int j=0;j<=shape;++j ){ r.push_back(pick()); } epl[qtl::row()] = r; }                            // 1..3 plain columns
        else{ std::vector<lex::scalar> parts; for( int j=0, n=1+g()%3; j<n; ++j ){ parts.push_back(pick()); } epl[qtl::row()] = qtl::row{pack(parts), pick()}; }   // a stored pack, then a column
      }
      for( int a=-3; a<=6; ++a ){ for( int b=-3; b<=6; ++b ){ epl[qtl::row()] = qtl::row{lex::scalar(a), lex::scalar(b)}; epl[qtl::row()] = qtl::row{pack({lex::scalar(a),lex::scalar(b)}), lex::scalar(0)}; } }
      auto col = [](const char *i){ return qtl::expr(op::column, std::string(i)); };
      auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto litp = [&](std::vector<lex::scalar> parts){ return qtl::expr(qtl::operation(op::lit, qtl::interval(pack(parts)))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      auto call = [](const char *n, std::vector<qtl::expr> a){ return qtl::expr(qtl::operation(op::function, std::string(n)), a); };
      std::vector<qtl::expr> preds, stored_preds;
      for( int a : {-3,0,2,6} ){ for( int b : {-3,1,5} ){
        auto k = call("PACK",{lit(a),lit(b)});
        for( op o : {op::less, op::equal_to, op::greater, op::less_equal, op::greater_equal, op::not_equal_to} ){
          preds.push_back(bin(o, call("PACK",{col("0"),col("1")}), k));
          preds.push_back(bin(o, call("PACK",{col("1"),col("0")}), k));
          stored_preds.push_back(bin(o, col("0"), litp({lex::scalar(a),lex::scalar(b)})));
        }
      } }
      for( int k=-3; k<=6; k+=3 ){
        preds.push_back(bin(op::equal_to, call("UNPACK",{call("PACK",{col("0"),col("1")}), lit(2)}), lit(k)));
        preds.push_back(bin(op::equal_to, call("UNPACK",{col("0"), lit(1)}), lit(k)));                                  // a stored pack, first component
        preds.push_back(bin(op::greater, call("UNPACK",{col("0"), lit(2)}), lit(k)));
      }
      preds.push_back(bin(op::logical_and, bin(op::greater, call("PACK",{col("0"),col("1")}), call("PACK",{lit(0),lit(0)})), bin(op::less, col("0"), lit(4))));
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv;
        for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e).admits(qtl::intvec<lex::scalar>(ivv));
      };
      int f45c = 0; unsigned long pruned_stored = 0, wanted = 0, wanted_stored = 0;
      for( int pass=0; pass<3; ++pass ){
        for( int which=0; which<2; ++which ){
          for( auto const &e : (which ? stored_preds : preds) ){
            std::set<qtl::row> want, got;
            for( auto r : epl.s[std::vector<lex::scalar>{}] ){ if( adm(e, r) == qtl::kleen::T ){ want.insert(r); } }
            qtl::traversal_stats::reset();
            for( auto r : epl.s[e] ){ got.insert(r); }
            if( which ){ pruned_stored += qtl::traversal_stats::vertices_pruned; wanted_stored += want.size(); }else{ wanted += want.size(); }
            if( got != want ){ ++f45c; std::cerr << "§45c FAIL pass " << pass << " " << e.stringify() << ": want " << want.size() << " rows, got " << got.size() << "\n"; }
          }
        }
      }
      assert(f45c == 0);
      assert(wanted > 0 && wanted_stored > 0);   // the predicates select something
      assert(pruned_stored > 0);                 // a stored pack against a constant pack prunes like any scalar
      std::cerr << "§45c PACK/UNPACK over columns and stored packs PASSED (" << preds.size() << "+" << stored_preds.size() << " predicates, " << wanted << "+" << wanted_stored << " rows wanted, " << pruned_stored << " vertices pruned by the stored-pack comparisons)\n";
    }

    // §45d COUNT without reading rows: lval::count_rows() is the number of DIFFERENT rows a loop over the handle would visit, whether or
    // not a leaf is counted whole (count_sink, block::distinct_rows). Rows are stored twice and three times (insert does not refuse a row
    // that is there), rows have one to three columns, the store is split by the queries between passes, a handle with a prefix is counted
    // too. Compared with counting the loop's rows (shortcut off) and with a model. Non-vacuous: leaves are counted whole, and not read.
    if( dtree_section("45d") )
    for( int dup=0; dup<2; ++dup ){      // dup 0: every row stored once; 1: rows stored two and three times
      using qtl::op;
      qtl::store::root.clear();      // this section's counts must not depend on the rows of the sections before it (the store is one static map): with the rows of 45c in view no leaf could be counted whole
      qtl::test epl;
      std::mt19937_64 g(45);
      std::vector<qtl::row> distinct;
      std::set<qtl::row> drawn;
      for( int k=0; k<700; ++k ){
        qtl::row r; const int w=1+g()%3; for( int j=0;j<w;++j ){ r.push_back(lex::scalar((int)(g()%31))); }
        // dup 0 means every row stored ONCE: a random draw that repeats an earlier row is skipped (2026-12-30; before, equal rows were stored again, a leaf holding a row twice cannot say how many different
        // rows it has, and whether ANY leaf was counted whole below depended on how the sections before this one had split the store: run alone, none was)
        if( !dup && !drawn.insert(r).second ){ continue; }
        for( int c=dup ? 1+g()%3 : 1; c>0; --c ){ epl[qtl::row()] = r; }                      // 1 to 3 copies when dup
        distinct.push_back(r);
      }
      auto col = [](const char *i){ return qtl::expr(op::column, std::string(i)); };
      auto lit = [](int v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      std::vector<qtl::expr> preds;
      for( int k : {-1,0,5,15,25,30,31} ){
        preds.push_back(bin(op::greater_equal, col("0"), lit(k)));
        preds.push_back(bin(op::equal_to, col("0"), lit(k)));
        preds.push_back(bin(op::less, col("1"), lit(k)));
        preds.push_back(bin(op::logical_and, bin(op::less, col("0"), lit(k+10)), bin(op::not_equal_to, col("1"), lit(5))));
        preds.push_back(bin(op::logical_or, bin(op::equal_to, col("0"), lit(k)), bin(op::greater, col("2"), lit(20))));
      }
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv;
        for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e).admits(qtl::intvec<lex::scalar>(ivv));
      };
      std::set<qtl::row> all; for( auto r : epl.s[std::vector<lex::scalar>{}] ){ all.insert(r); }
      int f45d = 0; unsigned long checks = 0;
      unsigned long counted_whole = 0, rows_counted = 0, rows_read = 0;
      unsigned long last_counted = 0, last_read = 0;      // of the latest check: rows counted whole, rows read one by one
      auto check = [&](const char *what, qtl::store::lval h, std::size_t want){
        ++checks;
        qtl::store::count_shortcut = false;  std::size_t by_rows = 0; for( auto r : h ){ (void)r; ++by_rows; }
        qtl::store::count_shortcut = true;
        qtl::traversal_stats::reset();
        const std::size_t got = h.count_rows();
        counted_whole += qtl::traversal_stats::leaves_counted; rows_counted += qtl::traversal_stats::rows_counted; rows_read += qtl::traversal_stats::rows_yielded;
        last_counted = qtl::traversal_stats::rows_counted; last_read = qtl::traversal_stats::rows_yielded;
        if( got != by_rows || got != want ){ ++f45d; std::cerr << "§45d FAIL " << what << ": count_rows " << got << ", by rows " << by_rows << ", model " << want << "\n"; }
      };
      for( int pass=0; pass<4; ++pass ){
        check("no predicate", epl.s[std::vector<lex::scalar>{}], all.size());
        for( auto const &e : preds ){
          std::size_t want = 0; for( auto const &r : all ){ if( adm(e, r) == qtl::kleen::T ){ ++want; } }
          check(e.stringify().c_str(), epl.s[e], want);
        }
        for( int v : {0,3,17,30} ){
          std::size_t want = 0; for( auto const &r : all ){ if( r.size() && r[0] == lex::scalar(v) ){ ++want; } }
          check("prefix handle", epl.s[std::vector<lex::scalar>{lex::scalar(v)}], want);
        }
        // COUNT(x) counts the rows that have the column: count_rows(need) with need = 1, 2, 3 against counting the loop's rows with at least that many
        // columns (shortcut off) and against the model; rows here have one to three columns, so leaves with short rows must be read, not counted whole
        for( std::size_t need : {1,2,3} ){
          for( auto const &e : preds ){
            std::size_t want = 0; for( auto const &r : all ){ if( r.size() >= need && adm(e, r) == qtl::kleen::T ){ ++want; } }
            qtl::store::count_shortcut = false; std::size_t by_rows = 0; for( auto r : epl.s[e] ){ if( r.size() >= need ){ ++by_rows; } }
            qtl::store::count_shortcut = true; qtl::traversal_stats::reset();
            const std::size_t got = epl.s[e].count_rows(need); ++checks; counted_whole += qtl::traversal_stats::leaves_counted;
            if( got != by_rows || got != want ){ ++f45d; std::cerr << "§45d FAIL need " << need << " " << e.stringify() << ": count_rows " << got << ", by rows " << by_rows << ", model " << want << "\n"; }
          }
          std::size_t want = 0; for( auto const &r : all ){ if( r.size() >= need ){ ++want; } }
          qtl::store::count_shortcut = true; qtl::traversal_stats::reset();
          const std::size_t got = epl.s[std::vector<lex::scalar>{}].count_rows(need); ++checks; counted_whole += qtl::traversal_stats::leaves_counted;
          if( got != want ){ ++f45d; std::cerr << "§45d FAIL need " << need << " no predicate: count_rows " << got << ", model " << want << "\n"; }
        }
        if( !dup && pass>0 ){     // two counts that may leave leaves unread: no predicate, and one that most rows satisfy
          // (the store is shared with the sections before this one, whose rows are in view too: strings, packs, rows stored twice)
          check("no predicate", epl.s[std::vector<lex::scalar>{}], all.size());
          if( last_counted == 0 ){ ++f45d; std::cerr << "§45d FAIL no predicate: no leaf was counted whole\n"; }
          { auto e = bin(op::greater_equal, col("0"), lit(-1)); std::size_t want = 0; for( auto const &r : all ){ if( adm(e, r) == qtl::kleen::T ){ ++want; } }
            check("col0 >= -1", epl.s[e], want);
            if( last_counted == 0 ){ ++f45d; std::cerr << "§45d FAIL col0 >= -1: no leaf was counted whole\n"; } }
        }
      }
      assert(f45d == 0);
      if( !dup ){ assert(counted_whole > 0); }        // leaves were counted without being read; with copies a merged leaf says "unknown" and is read: only the counts must be right
      std::cerr << "§45d COUNT by leaf PASSED, " << (dup ? "rows stored up to three times" : "rows stored once") << " (" << checks << " counts; " << counted_whole << " leaves counted whole holding " << rows_counted << " rows, " << rows_read << " rows read)\n";
    }

    // §45e parts (the boundaries of a split) converts to its serialised form. The conversion called itself until 2026-12-27
    // (-Winfinite-recursion pointed at it): `ret = *this` converted back through the same operator and the stack ran out.
    if( dtree_section("45e") )
    {
      qtl::parts p;
      for( int v : {3,1,2,2} ){ p.insert(qtl::boundary_t(lex::scalar(v), qtl::infi)); p.insert(qtl::boundary_t(lex::scalar(v), qtl::supre)); }
      qtl::parts::lex_t l = p;
      std::size_t n = 0; for( auto it = l.begin(); it != l.end(); ++it ){ ++n; }
      assert(n == p.size() && n == 6);
      lex::string whole = p;                               // the other conversion goes through the first
      assert(!std::string(lex::string::_string(whole)).empty());
      std::cerr << "§45e parts converts to its serialised form PASSED (" << n << " boundaries)\n";
    }

    // §46 a handle's prefix restricts it: queries (and so SQL FROM, and SQL
    // DELETE, which deletes what a query returns) must not see other prefixes.
    // Also checks insert and delete after adaptive splits.
    if( dtree_section("46") )
    {
      qtl::store s46;
      auto row = [](std::initializer_list<std::string> v){
        qtl::row r; for( auto const &x:v ){ r.push_back(lex::scalar(x)); } return r;
      };
      auto pre = [&](std::initializer_list<std::string> v){
        std::vector<lex::scalar> p; for( auto const &x:v ){ p.push_back(lex::scalar(x)); } return p;
      };
      const std::vector<lex::scalar> all;
      int f46 = 0;
      auto expect = [&](const char *what, qtl::store::lval h, const std::set<qtl::row> &want){
        std::set<qtl::row> got;
        for( auto r : h ){ got.insert(r); }
        if( got != want ){
          ++f46;
          std::cerr << "§46 FAIL " << what << ": want " << want.size() << " rows, got " << got.size() << "\n";
        }
      };
      std::set<qtl::row> a, b;
      for( char c='a'; c<='m'; ++c ){
        for( char d='a'; d<='e'; ++d ){
          a.insert(row({"t46a", std::string{c,d}}));
          b.insert(row({"t46b", std::string{c,d}}));
        }
      }
      for( auto const &r:a ){ s46[all] = r; }
      for( auto const &r:b ){ s46[all] = r; }
      s46[all] = row({"t46"}); // shorter than any two-element prefix
      auto col1 = qtl::expr(qtl::op::column, std::string("1"));
      auto low = col1 < std::string("c");
      auto below = [](const std::set<qtl::row> &v){
        std::set<qtl::row> w;
        for( auto const &r:v ){ if( r[1] < lex::scalar(std::string("c")) ){ w.insert(r); } }
        return w;
      };
      for( int pass=0; pass<2; ++pass ){ // pass 2 sees pass 1's splits
        expect("prefix", s46[pre({"t46a"})], a);
        expect("other prefix", s46[pre({"t46b"})], b);
        expect("prefix + filter", s46[pre({"t46a"})][low], below(a));
        expect("unused prefix", s46[pre({"t46-none"})], {});
        expect("unused prefix + filter", s46[pre({"t46-none"})][low], {});
        expect("two-element prefix", s46[pre({"t46a","bb"})], {row({"t46a","bb"})});
      }
      // the checks around here are only "after split" if the index has split
      qtl::traversal_stats::reset();
      expect("split index", s46[pre({"t46a"})][low], below(a));
      assert(qtl::traversal_stats::vertices_visited > 1);
      // insert after splitting, through a prefix handle
      s46[pre({"t46a"})] = row({"a0"});
      s46[pre({"t46a"})] = row({"z0"});
      a.insert(row({"t46a","a0"}));
      a.insert(row({"t46a","z0"}));
      expect("insert after split", s46[pre({"t46a"})], a);
      expect("insert after split + filter", s46[pre({"t46a"})][low], below(a));
      // delete what a filtered query returns, as SQL DELETE does
      std::vector<qtl::row> doomed;
      for( auto r : s46[pre({"t46a"})][low] ){ doomed.push_back(r); }
      for( auto const &r:doomed ){
        s46[std::vector<lex::scalar>(r.begin(), r.end())] = nullptr;
        a.erase(r);
      }
      expect("after delete: a", s46[pre({"t46a"})], a);
      expect("after delete: b untouched", s46[pre({"t46b"})], b);
      expect("after delete: a filtered", s46[pre({"t46a"})][low], {});
      assert(f46 == 0);
      std::cerr << "§46 prefix restriction test PASSED (" << a.size() << " + " << b.size() << " rows)\n";
    }

    // §47 a second filter narrows the first
    if( dtree_section("47") )
    {
      qtl::store s47;
      const std::vector<lex::scalar> t{lex::scalar(std::string("t47"))};
      for( std::string k : {"a","b","c","d"} ){ s47[t] = qtl::row{lex::scalar(k)}; }
      auto col1 = qtl::expr(qtl::op::column, std::string("1"));
      std::set<qtl::row> got;
      for( auto r : s47[t][col1 > std::string("a")][col1 < std::string("d")] ){ got.insert(r); }
      assert(got.size() == 2);
      std::cerr << "§47 filter composition test PASSED\n";
    }

    // §45f (placed before §48, which clears the store itself: this block leaves a few thousand rows in view, and §45c and §45d, which evaluate every row in view, take minutes with them)
    // §45f + - * over columns and constants are answered over a leaf's range by interval arithmetic (use_arithmetic_ranges; until 2026-12-29 they were opaque, so
    // `col*2+1 > 995` pruned nothing though `col > 497` did). SPECIFICATION: arithmetic is defined on PLAIN numbers (lex::is_plain_number: the bytes the encoder writes for the value). On any other bytes (a string, junk, or bytes the double conversion misreads) the result is
    // unspecified: such a row may or may not match a predicate that does arithmetic on it, and a search is free to treat it either way (the decoder reads any bytes as some
    // number, and not a monotone one: `a`+0 is `b`, `abc`+0 is `aad`). What IS guaranteed is the answer for every row whose value is a plain number, whatever else the leaf
    // holds; for that, range arithmetic answers "universal" when an end of the range is not plain (interval.h, use_canonical_range_guard), since byte order is numeric order only
    // among plain numbers. Three phases, each with the switch on and off against the model that evaluates every row: (0) numbers only, exact; (1) numbers with strings and junk bytes
    // in the same column, compared on the canonical rows only; (2) the same with the guard OFF, a control that must disagree somewhere (it did: rows were lost and rows were added).
    // The hint for an affine comparison is checked directly (the cut is at (k - b)/a and flips when a < 0).
    if( dtree_section("45f") )
    {
      using qtl::op;
      std::vector<std::string> junk{"a","abc","x","zz","~","","\x01x","\x81","\x82\x01","\xff","\xfe\xfe","\x03\xad\xfe\xfe\xfc\xff","\x7f", std::string("a\0b",3), std::string("\0",1), std::string("\x82\0",2)};   // the last three hold a NUL byte: negating them used to assert
      { std::mt19937_64 gj(46); for( int i=0; i<60; ++i ){ std::string t(1+gj()%5,'\0'); for( char &c : t ){ c=(char)(1+gj()%255); } junk.push_back(t); } }
      unsigned long wanted = 0, eval_on = 0, eval_off = 0, pruned_on = 0, pruned_off = 0; int control_failures = 0;
      for( int phase=0; phase<3; ++phase ){
        qtl::store::root.clear();                      // the earlier sections' strings and junk bytes would be evaluated too (the number decoder reports "overflow" for each)
        qtl::test epl;
        std::mt19937_64 g(45);
        std::vector<double> nums;
        for( int k=-120; k<=120; ++k ){ nums.push_back(k/8.0); }                                  // the grid: exact ties with the constants below
        for( int i=0; i<2000; ++i ){ nums.push_back(((double)(g()%60000)-30000)/1000.0); }          // enough rows to split, between the grid points
        for( double d : {-1e6,-123456.5,123456.5,1e6,1e30,-1e30,1e-30,-1e-30,0.0} ){ nums.push_back(d); }
        long id = 0;
        for( double d : nums ){ epl[qtl::row()] = qtl::row{lex::string(qtl::interval(d).l().value().raw()), lex::scalar(lex::number((double)id++))}; }
        if( phase>0 ){ for( auto const &t : junk ){ epl[qtl::row()] = qtl::row{lex::string(t), lex::scalar(lex::number((double)id++))}; } }
        auto c0 = qtl::expr(op::column, std::string("0"));
        auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
        auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
        auto fn  = [](const char *n, const qtl::expr &a){ return qtl::expr(qtl::operation(op::function, std::string(n)), {a}); };
        auto lin = [&](double a, double b){ return bin(op::plus, bin(op::multiplies, c0, lit(a)), lit(b)); };       // col*a + b
        std::vector<qtl::expr> preds;
        for( double d : {0.0,1.0,-1.0,5.0,995.0,1e6,-3.5,1e30,12.5,-12.5} ){
          preds.push_back(bin(op::greater, lin(2.0,1.0), lit(d)));                 // the motivating form: col*2+1 > 995
          preds.push_back(bin(op::less_equal, lin(-2.0,0.0), lit(d)));             // a negative coefficient flips the cut
          preds.push_back(bin(op::less, bin(op::plus, c0, lit(d)), lit(0.5)));      // col + d < 0.5
          preds.push_back(bin(op::greater_equal, bin(op::minus, lit(d), c0), lit(2.0)));   // d - col >= 2
          preds.push_back(bin(op::equal_to, bin(op::multiplies, bin(op::plus, c0, lit(1.0)), lit(3.0)), lit(d)));   // (col+1)*3 = d
          preds.push_back(bin(op::less, bin(op::multiplies, c0, c0), lit(d)));      // col*col < d: not affine, still a sound superset
        }
        preds.push_back(bin(op::logical_and, bin(op::greater, lin(2.0,1.0), lit(-5.0)), bin(op::less, lin(3.0,-1.0), lit(8.0))));
        preds.push_back(bin(op::logical_or, bin(op::less, lin(2.0,1.0), lit(-5.0)), bin(op::greater, lin(2.0,1.0), lit(5.0))));
        preds.push_back(bin(op::less, bin(op::plus, fn("FLOOR", c0), lit(1.0)), lit(3.0)));                          // arithmetic of a range-exact call
        auto adm = [](const qtl::expr &e, const qtl::row &r){
          std::vector<qtl::interval> ivv;
          for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
          return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e).admits(qtl::intvec<lex::scalar>(ivv));
        };
        auto canonical_row = [](const qtl::row &r){ return lex::is_plain_number((lex::number)(*r.begin())); };
        qtl::use_canonical_range_guard = phase!=2;
        std::stringstream captured; std::streambuf *cerr_was = phase>0 ? std::cerr.rdbuf(captured.rdbuf()) : nullptr;   // the number decoder reports "overflow" for every junk value it meets
        int f45f = 0;
        for( bool on : {true, false} ){
          if( phase==2 && !on ){ continue; }
          qtl::use_arithmetic_ranges = on;
          for( int pass=0; pass<3; ++pass ){
            for( auto const &e : preds ){
              std::set<qtl::row> want, got;
              for( auto r : epl.s[std::vector<lex::scalar>{}] ){ if( canonical_row(r) && adm(e, r) == qtl::kleen::T ){ want.insert(r); } }
              qtl::traversal_stats::reset();
              for( auto r : epl.s[e] ){ if( canonical_row(r) ){ got.insert(r); } }
              if( phase==0 ){ (on ? pruned_on : pruned_off) += qtl::traversal_stats::vertices_pruned; (on ? eval_on : eval_off) += qtl::traversal_stats::leaf_rows_evaluated; if( on ){ wanted += want.size(); } }
              // The specification: every plain row that row evaluation says is true is returned (nothing lost), and a plain row returned without being true there is a tiny number that 15-digit arithmetic absorbs
              // (2e-30 + 1 is 1 in row evaluation, so "> 1" is false, while the range form keeps the epsilon and the store rightly returns it: the exact answer is true). Until non-number neighbours were
              // tamed (DESIGN_NOTES 77) the guard answered the universal range for every leaf with a non-plain end and the rows were evaluated one by one, which hid this.
              bool spec_ok = true; for( auto const &r : want ){ if( !got.count(r) ){ spec_ok = false; } }
              for( auto const &r : got ){ if( !want.count(r) ){ const double dv = std::fabs((double)(lex::number)(*r.begin())); if( !(dv != 0 && dv < 1e-12) ){ spec_ok = false; } } }
              if( !spec_ok ){ ++f45f; if( phase<2 ){ std::cerr << "§45f FAIL phase " << phase << " switch " << on << " pass " << pass << " " << e.stringify() << ": want " << want.size() << " canonical rows, got " << got.size() << "\n";  if( phase<2 && pass==1 ){ int shown=0; for( auto const &r : got ){ if( !want.count(r) && shown++<4 ){ const lex::number n=(lex::number)(*r.begin()); std::cerr << "§45f   EXTRA row: " << (double)n << "\n"; } } shown=0; for( auto const &r : want ){ if( !got.count(r) && shown++<4 ){ const lex::number n=(lex::number)(*r.begin()); std::cerr << "§45f   LOST row: " << (double)n << "\n"; } } } } }
            }
          }
        }
        qtl::use_arithmetic_ranges = true; qtl::use_canonical_range_guard = true;                // the defaults (tree.h, interval.h)
        if( cerr_was ){ std::cerr.rdbuf(cerr_was); std::string ln; unsigned long noise = 0; while( std::getline(captured, ln) ){ if( ln=="overflow" || ln.rfind("overflow ",0)==0 || ln.rfind("underflow",0)==0 ){ ++noise; } else{ std::cerr << ln << "\n"; } } std::cerr << "§45f phase " << phase << ": " << noise << " decoder overflow/underflow reports on junk values (not shown)\n"; }
        if( phase==2 ){ control_failures = f45f; } else{ assert(f45f == 0); }
      }
      { // negation keeps an end's canonical status in both directions, so the guard in operator+ also covers operator-
        std::vector<std::string> xs = junk; for( double d : {-1e6,-5.5,-1.0,0.0,0.5,1.0,2.0,1e6,1e30,-1e30,1e-30} ){ xs.push_back(std::string(std::string_view(qtl::interval(d).l().value().raw()._this))); }
        std::mt19937_64 gn(9); for( int i=0; i<2000; ++i ){ std::string q(1+gn()%5,'\0'); for( char &c : q ){ c=(char)(1+gn()%255); } xs.push_back(q); }
        int fn_ = 0, seen = 0;
        for( auto const &x : xs ){
          const qtl::interval nx = -qtl::interval(lex::scalar(lex::string(x)));
          if( nx.is_null() || !nx.is_point() ){ continue; }
          ++seen; if( lex::is_plain_number(lex::number(lex::string(x))) != lex::is_plain_number((lex::number)nx.l().value()) ){ ++fn_; }
        }
        assert(seen > 1000 && fn_ == 0);
      }
      // the hint: col*2+1 > 995 cuts at 497 (above it); col*-2 > 10 is col < -5 (below -5); col + 3 = 7 cuts both sides of 4
      {
        int fh = 0;
        auto c0 = qtl::expr(op::column, std::string("0"));
        auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
        auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
        auto lin = [&](double a, double b){ return bin(op::plus, bin(op::multiplies, c0, lit(a)), lit(b)); };
        auto has = [](const auto &h, double v, qtl::sign s){ auto it = h.find(0); return it != h.end() && it->second.count(qtl::boundary_t(lex::scalar{lex::number(v)}, s)) == 1; };
        { auto h = bin(op::greater, lin(2.0,1.0), lit(995.0)).hints(); if( !has(h, 497.0, qtl::supre) ){ ++fh; std::cerr << "§45f FAIL hint of col*2+1 > 995\n"; } }
        { auto h = bin(op::greater, lin(-2.0,0.0), lit(10.0)).hints(); if( !has(h, -5.0, qtl::infi) ){ ++fh; std::cerr << "§45f FAIL hint of col*-2 > 10 (the operator flips)\n"; } }
        { auto h = bin(op::equal_to, bin(op::plus, c0, lit(3.0)), lit(7.0)).hints(); if( !has(h, 4.0, qtl::infi) || !has(h, 4.0, qtl::supre) ){ ++fh; std::cerr << "§45f FAIL hint of col + 3 = 7\n"; } }
        assert(fh == 0);
      }
      std::cerr << "§45f measured (numbers only): " << wanted << " rows wanted; vertices pruned off " << pruned_off << " on " << pruned_on << "; leaf rows evaluated off " << eval_off << " on " << eval_on << "; control (guard off, mixed column): " << control_failures << " disagreements\n";
      assert(wanted > 0);                 // the predicates select something
      assert(eval_on < eval_off);         // and the range answer is used: fewer rows are evaluated with the switch on (vertices pruned is not the measure: one rejection higher up replaces several)
      assert(control_failures > 0);       // the comparison can see the failure the guard prevents
      std::cerr << "§45f arithmetic over ranges PASSED (numbers: exact; numbers with strings and junk: exact on the canonical rows; without the guard: " << control_failures << " disagreements)\n";
    }

    // §45g a predicate over TWO columns with no `column <op> constant` in it (price*qty > 40000) gives hints() nothing, so the store never split on either column and a search
    // read every row each time, although the range form (45f) can reject a leaf once it holds only small prices. use_sampled_split_candidates: with no hinted split, cut a column the
    // predicate reads at the nearest value the sampled passing rows reach (store.h for_each_split_candidate). A split anywhere is correct, so answers must not change; what must change
    // is that rows evaluated fall. Each switch state runs on its own fresh store (numbers only). Controls: a predicate whose passes lie at BOTH ends of the column (it has no pure-fail end of its
    // own, but it shares the store with the others, whose splits it benefits from, so only its ANSWERS are judged); a predicate whose passes are scattered (price*qty = 4000: only the tails
    // can be trimmed, so a partial gain). The sixth pass is the one measured: the lattice is refined by each search of a leaf, so the first passes read almost everything.
    if( dtree_section("45g") )
    {
      using qtl::op;
      std::mt19937_64 g(47);
      std::vector<std::pair<double,double>> data;
      for( int i=0; i<3000; ++i ){ data.push_back({(double)(1+g()%500), (double)(1+g()%100)}); }
      auto c0 = qtl::expr(op::column, std::string("0")), c1 = qtl::expr(op::column, std::string("1"));
      auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      std::vector<std::pair<std::string,qtl::expr>> preds;
      auto add = [&](const char *name, const qtl::expr &e){ preds.push_back({name, e}); };
      add("price*qty > 40000",     bin(op::greater, bin(op::multiplies, c0, c1), lit(40000.0)));
      add("price+qty > 560",       bin(op::greater, bin(op::plus, c0, c1), lit(560.0)));
      add("price-qty > 400",       bin(op::greater, bin(op::minus, c0, c1), lit(400.0)));
      add("price*qty < 400",       bin(op::less, bin(op::multiplies, c0, c1), lit(400.0)));
      add("two forms and-ed",      bin(op::logical_and, bin(op::greater, bin(op::multiplies, c0, c1), lit(30000.0)), bin(op::less, bin(op::plus, c0, c1), lit(570.0))));
      add("price*qty = 4000 (scattered)", bin(op::equal_to, bin(op::multiplies, c0, c1), lit(4000.0)));
      auto d250 = bin(op::minus, c0, lit(250.0));
      add("(price-250)^2 > 40000 (both ends: control)", bin(op::greater, bin(op::multiplies, d250, d250), lit(40000.0)));
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv; for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e).admits(qtl::intvec<lex::scalar>(ivv));
      };
      std::vector<qtl::row> rows;
      for( std::size_t i=0; i<data.size(); ++i ){ rows.push_back(qtl::row{lex::string(qtl::interval(data[i].first).l().value().raw()), lex::string(qtl::interval(data[i].second).l().value().raw()), lex::scalar(lex::number((double)i))}); }
      std::vector<std::set<qtl::row>> want(preds.size());
      for( std::size_t k=0; k<preds.size(); ++k ){ for( auto const &r : rows ){ if( adm(preds[k].second, r) == qtl::kleen::T ){ want[k].insert(r); } } }
      int f45g = 0; std::vector<unsigned long> last_eval[2]; unsigned long verts[2] = {0, 0};
      for( int on=0; on<2; ++on ){
        qtl::store::root.clear();
        qtl::test epl;
        for( auto const &r : rows ){ epl[qtl::row()] = r; }
        qtl::use_sampled_split_candidates = on!=0;
        last_eval[on].assign(preds.size(), 0);
        for( int pass=0; pass<6; ++pass ){
          for( std::size_t k=0; k<preds.size(); ++k ){
            std::set<qtl::row> got;
            qtl::traversal_stats::reset();
            for( auto r : epl.s[preds[k].second] ){ got.insert(r); }
            if( pass==5 ){ last_eval[on][k] = qtl::traversal_stats::leaf_rows_evaluated; verts[on] += qtl::traversal_stats::vertices_visited; }
            if( got != want[k] ){ ++f45g; std::cerr << "§45g FAIL switch " << on << " pass " << pass << " " << preds[k].first << ": want " << want[k].size() << " rows, got " << got.size() << "\n"; }
          }
        }
      }
      qtl::use_sampled_split_candidates = true;
      unsigned long mono_off = 0, mono_on = 0;
      for( std::size_t k=0; k<5; ++k ){ mono_off += last_eval[0][k]; mono_on += last_eval[1][k]; }
      std::cerr << "§45g sampled split candidates: rows evaluated in the sixth pass, off -> on:";
      for( std::size_t k=0; k<preds.size(); ++k ){ std::cerr << " [" << preds[k].first << "] " << last_eval[0][k] << " -> " << last_eval[1][k]; }
      std::cerr << "; vertices visited (all seven) " << verts[0] << " -> " << verts[1] << "\n";
      assert(f45g == 0);
      assert(mono_on * 4 < mono_off);          // the five monotone predicates read a quarter or less of the rows
      assert(last_eval[1][6] <= last_eval[0][6]);   // the control (it shares the others' splits) reads no more rows
      // control (random mutant rand10_5, `pass.empty() || !range_prunes()` turned into `&&`): a predicate the range form cannot use (not(...) is opaque) that rows DO pass must not make a sampled split; the
      // lattice stays one leaf through repeated searches, and the answers stay right
      {
        auto un_not = qtl::expr(op::logical_not, {bin(op::less, c0, lit(100.0))});
        std::set<qtl::row> w; for( auto const &r : rows ){ if( adm(un_not, r) == qtl::kleen::T ){ w.insert(r); } }
        qtl::store::root.clear(); qtl::test npl; for( auto const &r : rows ){ npl[qtl::row()] = r; }
        int bad = 0; for( int pass=0; pass<4; ++pass ){ std::set<qtl::row> got; for( auto r : npl.s[un_not] ){ got.insert(r); } if( got != w || w.empty() ){ ++bad; } }
        const std::size_t vs = qtl::store::root.m->size();
        std::cerr << "§45g opaque predicate with passing rows: " << w.size() << " rows, lattice of " << vs << " vertex(es) after 4 searches\n";
        assert( bad == 0 && vs == 1 );
        npl.clear();
      }
      qtl::store::root.clear();
      std::cerr << "§45g sampled split candidates PASSED\n";
    }

    // §45h a leaf sorted on column 0 is searched by binary search where the predicate bounds column 0 (use_leaf_seek). Before, every point lookup read the whole leaf and split it at the id;
    // looking up ids in ascending (or descending) order built a chain one vertex deep per lookup, and a later lookup walked all of it. Answers must not change (point, range, OR, != and a
    // predicate with no bound on column 0, against a model, on a merged store and on one with an unsorted tail); what changes is rows read and vertices made. Control: the same lookups with
    // the switch off must make far more vertices and read more rows (a test the switch cannot fail would prove nothing).
    if( dtree_section("45h") )
    {
      using qtl::op;
      std::mt19937_64 g(53);
      const int N = 6000;
      auto c0 = qtl::expr(op::column, std::string("0"));
      auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      std::vector<qtl::row> rows;
      for( int i=0; i<N; ++i ){ rows.push_back(qtl::row{lex::scalar(lex::number((double)i)), lex::scalar(lex::number((double)(i*7%1013)))}); }
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv; for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e).admits(qtl::intvec<lex::scalar>(ivv));
      };
      auto want_of = [&](const qtl::expr &e){ std::set<qtl::row> w; for( auto const &r : rows ){ if( adm(e, r) == qtl::kleen::T ){ w.insert(r); } } return w; };
      std::vector<std::pair<std::string,qtl::expr>> forms;
      auto eq = [&](double v){ return bin(op::equal_to, c0, lit(v)); };
      forms.push_back({"id = 17", eq(17.0)});
      forms.push_back({"id = 5999", eq(5999.0)});
      forms.push_back({"id = 6000 (absent)", eq(6000.0)});
      forms.push_back({"id = -1 (absent)", eq(-1.0)});
      forms.push_back({"id >= 100 and id < 130", bin(op::logical_and, bin(op::greater_equal, c0, lit(100.0)), bin(op::less, c0, lit(130.0)))});
      forms.push_back({"id = 3 or id = 4000", bin(op::logical_or, eq(3.0), eq(4000.0))});
      forms.push_back({"id != 17", bin(op::not_equal_to, c0, lit(17.0))});
      forms.push_back({"id = 17 or col1 = 5 (no bound on id)", bin(op::logical_or, eq(17.0), bin(op::equal_to, qtl::expr(op::column, std::string("1")), lit(5.0)))});
      forms.push_back({"id = 17 and col1 = 119", bin(op::logical_and, eq(17.0), bin(op::equal_to, qtl::expr(op::column, std::string("1")), lit(119.0)))});
      int f45h = 0; unsigned long verts[2][3] = {{0,0,0},{0,0,0}}, evals[2][3] = {{0,0,0},{0,0,0}}, sought_on = 0;
      for( int merged=0; merged<2; ++merged ){
        for( int on=0; on<2; ++on ){
          qtl::use_leaf_seek = on!=0;
          qtl::store::root.clear();
          qtl::test epl;
          for( auto const &r : rows ){ epl[qtl::row()] = r; }
          if( merged ){ for( auto &kv : *qtl::store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } } }
          for( std::size_t k=0; k<forms.size(); ++k ){   // the forms first, on the unsplit leaf
            const auto want = want_of(forms[k].second);
            std::set<qtl::row> got; for( auto r : epl.s[forms[k].second] ){ got.insert(r); }
            if( got != want ){ ++f45h; std::cerr << "§45h FAIL merged " << merged << " seek " << on << " " << forms[k].first << ": want " << want.size() << " rows, got " << got.size() << "\n"; }
          }
          for( int order=0; order<3; ++order ){          // ascending, descending, random point lookups
            std::vector<int> ids; for( int k=0; k<300; ++k ){ ids.push_back(10 + k*19); }
            if( order==1 ){ std::reverse(ids.begin(), ids.end()); } else if( order==2 ){ std::shuffle(ids.begin(), ids.end(), g); }
            qtl::traversal_stats::reset();
            for( int id : ids ){
              std::set<qtl::row> got; for( auto r : epl.s[eq((double)id)] ){ got.insert(r); }
              if( got != std::set<qtl::row>{rows[id]} ){ ++f45h; std::cerr << "§45h FAIL merged " << merged << " seek " << on << " lookup of " << id << "\n"; }
            }
            if( merged ){ verts[on][order] += qtl::traversal_stats::vertices_visited; evals[on][order] += qtl::traversal_stats::leaf_rows_evaluated; if( on ){ sought_on += qtl::traversal_stats::leaves_sought; } }
          }
          for( std::size_t k=0; k<forms.size(); ++k ){   // and again on the lattice the lookups made
            const auto want = want_of(forms[k].second);
            std::set<qtl::row> got; for( auto r : epl.s[forms[k].second] ){ got.insert(r); }
            if( got != want ){ ++f45h; std::cerr << "§45h FAIL (after lookups) merged " << merged << " seek " << on << " " << forms[k].first << ": want " << want.size() << " rows, got " << got.size() << "\n"; }
          }
        }
      }
      qtl::use_leaf_seek = true;
      std::cerr << "§45h leaf seek (merged store, 300 point lookups: ascending, descending, random): vertices visited off " << verts[0][0] << "/" << verts[0][1] << "/" << verts[0][2]
                << " on " << verts[1][0] << "/" << verts[1][1] << "/" << verts[1][2] << "; rows evaluated off " << evals[0][0] << "/" << evals[0][1] << "/" << evals[0][2]
                << " on " << evals[1][0] << "/" << evals[1][1] << "/" << evals[1][2] << "; leaves sought " << sought_on << "\n";
      assert(f45h == 0);
      assert(sought_on > 0);
      for( int order=0; order<3; ++order ){ assert(verts[1][order] * 4 < verts[0][order] && evals[1][order] * 4 < evals[0][order]); }  // the control must be far worse
      qtl::store::root.clear();
      std::cerr << "§45h leaf seek PASSED\n";
    }

    // §45i a lookup on SEVERAL columns (col0 = x AND col1 = y, or col0 = x AND col1 in a range) is found by binary search too: the sorted part is ordered by the whole row, so the rows that agree on
    // column 0 are sorted on column 1, and so on (use_leaf_seek, store.h search_leaf; before, only column 0 was sought, and 200 rows share each value of column 0 here, over the limit, so the
    // whole leaf was read and split at every pair). Answers against a model for points, ranges, ORs that do and do not share column 0, three columns, a bound on column 1 alone, `!=`;
    // on a merged store and one with an unsorted tail. Control: the same lookups with the switch off must visit at least four times the vertices and evaluate four times the rows.
    if( dtree_section("45i") )
    {
      using qtl::op;
      std::mt19937_64 g(59);
      const int N = 6000;
      auto c0 = qtl::expr(op::column, std::string("0")), c1 = qtl::expr(op::column, std::string("1")), c2 = qtl::expr(op::column, std::string("2"));
      auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      std::vector<qtl::row> rows;   // col0 takes 30 values (200 rows each); col1 = (i/30)/2, so each pair (col0, col1) holds two rows; col2 = i
      for( int i=0; i<N; ++i ){ rows.push_back(qtl::row{lex::scalar(lex::number((double)(i%30))), lex::scalar(lex::number((double)((i/30)/2))), lex::scalar(lex::number((double)i))}); }
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv; for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e).admits(qtl::intvec<lex::scalar>(ivv));
      };
      auto want_of = [&](const qtl::expr &e){ std::set<qtl::row> w; for( auto const &r : rows ){ if( adm(e, r) == qtl::kleen::T ){ w.insert(r); } } return w; };
      auto eq = [&](const qtl::expr &c, double v){ return bin(op::equal_to, c, lit(v)); };
      auto AND = [&](const qtl::expr &a, const qtl::expr &b){ return bin(op::logical_and, a, b); };
      auto OR = [&](const qtl::expr &a, const qtl::expr &b){ return bin(op::logical_or, a, b); };
      std::vector<std::pair<std::string,qtl::expr>> forms;
      forms.push_back({"c0=7 and c1=40", AND(eq(c0,7), eq(c1,40))});
      forms.push_back({"c0=7 and c1=1000 (absent)", AND(eq(c0,7), eq(c1,1000))});
      forms.push_back({"c0=99 (absent) and c1=3", AND(eq(c0,99), eq(c1,3))});
      forms.push_back({"c0=7 and c1>=10 and c1<12", AND(eq(c0,7), AND(bin(op::greater_equal, c1, lit(10.0)), bin(op::less, c1, lit(12.0))))});
      forms.push_back({"c0=7 and c1>95", AND(eq(c0,7), bin(op::greater, c1, lit(95.0)))});
      forms.push_back({"c0=7 and c1<2", AND(eq(c0,7), bin(op::less, c1, lit(2.0)))});
      forms.push_back({"(c0=7 and c1=40) or (c0=7 and c1=41)", OR(AND(eq(c0,7), eq(c1,40)), AND(eq(c0,7), eq(c1,41)))});
      forms.push_back({"(c0=7 and c1=40) or (c0=8 and c1=41)", OR(AND(eq(c0,7), eq(c1,40)), AND(eq(c0,8), eq(c1,41)))});
      forms.push_back({"c0=7 (200 rows)", eq(c0,7)});
      forms.push_back({"c1=40 alone", eq(c1,40)});
      forms.push_back({"c0=7 and c1!=40", AND(eq(c0,7), bin(op::not_equal_to, c1, lit(40.0)))});
      forms.push_back({"c0=7 and c1=40 and c2=1237", AND(eq(c0,7), AND(eq(c1,40), eq(c2,1237.0)))});
      forms.push_back({"c0=7 and c2=1237 (no bound on c1)", AND(eq(c0,7), eq(c2,1237.0))});
      forms.push_back({"c0=7 and c1=40 and c2>1000", AND(eq(c0,7), AND(eq(c1,40), bin(op::greater, c2, lit(1000.0))))});
      int f45i = 0; unsigned long verts[2][3] = {{0,0,0},{0,0,0}}, evals[2][3] = {{0,0,0},{0,0,0}}, sought_on = 0;
      for( int merged=0; merged<2; ++merged ){
        for( int on=0; on<2; ++on ){
          qtl::use_leaf_seek = on!=0;
          qtl::store::root.clear();
          qtl::test epl;
          for( auto const &r : rows ){ epl[qtl::row()] = r; }
          if( merged ){ for( auto &kv : *qtl::store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } } }
          auto check_forms = [&](const char *when){
            for( std::size_t k=0; k<forms.size(); ++k ){
              const auto want = want_of(forms[k].second);
              std::set<qtl::row> got; for( auto r : epl.s[forms[k].second] ){ got.insert(r); }
              if( got != want ){ ++f45i; std::cerr << "§45i FAIL (" << when << ") merged " << merged << " seek " << on << " " << forms[k].first << ": want " << want.size() << " rows, got " << got.size() << "\n"; }
            }
          };
          for( int order=0; order<3; ++order ){          // ascending, descending, random pair lookups, on the unsplit leaf (the wide forms below would split it first)
            std::vector<std::pair<int,int>> ps; for( int k=0; k<300; ++k ){ ps.push_back({(k*7)%30, (k*13)%100}); }
            if( order==0 ){ std::sort(ps.begin(), ps.end()); } else if( order==1 ){ std::sort(ps.rbegin(), ps.rend()); } else{ std::shuffle(ps.begin(), ps.end(), g); }
            qtl::traversal_stats::reset();
            for( auto [x, y] : ps ){
              const auto e = AND(eq(c0,x), eq(c1,y)); const auto want = want_of(e);
              std::set<qtl::row> got; for( auto r : epl.s[e] ){ got.insert(r); }
              if( got != want ){ ++f45i; std::cerr << "§45i FAIL merged " << merged << " seek " << on << " lookup of (" << x << "," << y << "): want " << want.size() << ", got " << got.size() << "\n"; }
            }
            if( merged ){ verts[on][order] += qtl::traversal_stats::vertices_visited; evals[on][order] += qtl::traversal_stats::leaf_rows_evaluated; if( on ){ sought_on += qtl::traversal_stats::leaves_sought; } }
          }
          check_forms("after the lookups");
        }
      }
      qtl::use_leaf_seek = true;
      std::cerr << "§45i composite seek (merged store, 300 pair lookups: ascending, descending, random): vertices visited off " << verts[0][0] << "/" << verts[0][1] << "/" << verts[0][2]
                << " on " << verts[1][0] << "/" << verts[1][1] << "/" << verts[1][2] << "; rows evaluated off " << evals[0][0] << "/" << evals[0][1] << "/" << evals[0][2]
                << " on " << evals[1][0] << "/" << evals[1][1] << "/" << evals[1][2] << "; leaves sought " << sought_on << "\n";
      assert(f45i == 0);
      assert(sought_on > 0);
      // the pathological orders (ascending and descending, which build a chain without the seek) must be far worse with the switch off; random order, which learns quickly on 6,000 rows, visits no more vertices with it on
      for( int order=0; order<2; ++order ){ assert(verts[1][order] * 3 < verts[0][order] && evals[1][order] * 4 < evals[0][order]); }
      assert(verts[1][2] <= verts[0][2]);       // (rows evaluated is not comparable here: once the lattice has learned, whole leaves are accepted without evaluating a row, so the switch-off run can evaluate fewer rows than there are matches)
      qtl::store::root.clear();
      std::cerr << "§45i composite seek PASSED\n";
    }

    // §45j the unsorted tail of a sought leaf: a row whose column bytes lie outside the bounds the predicate puts on that column is rejected before it is expanded or evaluated
    // (use_tail_prefilter; before, every lookup evaluated every tail row, about 0.5 us each, which was then as costly as the lookup). Answers against a model, tail present, prefilter on and
    // off, for id lookups, pair lookups, ranges on the second column and an OR (the hull of bounds); control: with the switch off the rows evaluated must be far higher.
    if( dtree_section("45j") )
    {
      using qtl::op;
      const int N = 6000;
      auto c0 = qtl::expr(op::column, std::string("0")), c1 = qtl::expr(op::column, std::string("1"));
      auto lit = [](const auto &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      std::vector<qtl::row> rows;
      for( int i=0; i<N; ++i ){ rows.push_back(qtl::row{lex::scalar(lex::number((double)(i%60))), lex::scalar(lex::number((double)(i/60))), lex::scalar(lex::number((double)i))}); }
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv; for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e).admits(qtl::intvec<lex::scalar>(ivv));
      };
      auto want_of = [&](const qtl::expr &e){ std::set<qtl::row> w; for( auto const &r : rows ){ if( adm(e, r) == qtl::kleen::T ){ w.insert(r); } } return w; };
      auto eq = [&](const qtl::expr &c, double v){ return bin(op::equal_to, c, lit(v)); };
      auto AND = [&](const qtl::expr &a, const qtl::expr &b){ return bin(op::logical_and, a, b); };
      auto OR = [&](const qtl::expr &a, const qtl::expr &b){ return bin(op::logical_or, a, b); };
      std::vector<qtl::expr> qs;
      for( int k=0; k<150; ++k ){ qs.push_back(AND(eq(c0, (k*7)%60), eq(c1, (k*13)%100))); }                              // pairs (about 1 row each)
      for( int k=0; k<30; ++k ){ qs.push_back(AND(eq(c0, k), AND(bin(op::greater_equal, c1, lit((double)(k%50))), bin(op::less, c1, lit((double)(k%50+2)))))); }   // a range on column 1
      for( int k=0; k<30; ++k ){ qs.push_back(OR(AND(eq(c0, k), eq(c1, 3)), AND(eq(c0, k), eq(c1, 40)))); }               // the hull of two points on column 1
      int f45j = 0; unsigned long evals[2] = {0, 0}, skipped = 0;
      for( int on=0; on<2; ++on ){
        qtl::use_tail_prefilter = on!=0;
        qtl::store::root.clear();
        qtl::test epl;
        for( auto const &r : rows ){ epl[qtl::row()] = r; }
        std::size_t tail = 0; for( auto &kv : *qtl::store::root.m ){ if( kv.second && kv.second->is_leaf() ){ tail += kv.second->leaf().tail_rows(); } }
        if( tail < 64 ){ ++f45j; std::cerr << "§45j FAIL the test needs an unsorted tail (has " << tail << " rows)\n"; }
        qtl::traversal_stats::reset();
        for( auto const &q : qs ){
          const auto want = want_of(q);
          std::set<qtl::row> got; for( auto r : epl.s[q] ){ got.insert(r); }
          if( got != want ){ ++f45j; std::cerr << "§45j FAIL prefilter " << on << ": want " << want.size() << " rows, got " << got.size() << "\n"; }
        }
        evals[on] = qtl::traversal_stats::leaf_rows_evaluated; if( on ){ skipped = qtl::traversal_stats::tail_prefiltered; }
      }
      qtl::use_tail_prefilter = true;
      std::cerr << "§45j tail prefilter (" << qs.size() << " lookups, tail present): rows evaluated off " << evals[0] << " on " << evals[1] << "; tail rows rejected by their bytes " << skipped << "\n";
      assert(f45j == 0);
      assert(skipped > 0);
      assert(evals[1] * 10 < evals[0]);
      qtl::store::root.clear();
      std::cerr << "§45j tail prefilter PASSED\n";
    }

    // §48 any byte sequence: stored, queried, split on, saved and loaded
    if( dtree_section("48") )
    {
      using std::string;
      qtl::store s48;
      qtl::store::root.clear();
      const std::vector<lex::scalar> all;
      const std::vector<string> vals{"", string(1,'\0'), string(2,'\0'), string("a\0b",3), string("a\0\x80",3), string("\0\xfe",2),
        string(70,'\0'), "\xff\xff\xff\xfd", "\xff\xff\xff\xff", "b", "a", string("a\0",2), string("\0\xff",2), "\x80"};
      std::set<std::vector<string>> want;
      for( auto const &a : vals ){
        s48[all] = qtl::row{lex::scalar(a)};
        want.insert({a});
        for( auto const &b : vals ){
          s48[all] = qtl::row{lex::scalar(a), lex::scalar(b)};
          want.insert({a,b});
        }
      }
      // rows that differ only in where a NUL-led pair sits must stay distinct:
      // one value "a NUL X b" against the two values "a", "b"
      for( const char *x : {"|","}","~","\x7f"} ){
        const string one = string("a\0",2)+x+"b";
        s48[all] = qtl::row{lex::scalar(one)};
        want.insert({one});
      }
      auto rows = [&](qtl::store::lval h){
        std::set<std::vector<string>> got;
        for( auto r : h ){ std::vector<string> v; for( auto const &c : r ){ v.push_back((string)c); } got.insert(v); }
        return got;
      };
      int f48 = 0;
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++f48; std::cerr << "§48 FAIL " << what << "\n"; } };
      expect("stored rows read back", rows(s48[all])==want);
      // a filter whose constant is itself awkward, so index boundaries are too
      const string bound("a\0\x80",3);
      auto pred = qtl::expr(qtl::op::less, {qtl::expr(qtl::op::column, string("0")), qtl::expr(qtl::op::lit, bound)});
      std::set<std::vector<string>> below;
      for( auto const &r : want ){ if( r[0]<bound ){ below.insert(r); } }
      for( int pass=0; pass<3; ++pass ){ expect("filtered query", rows(s48[pred])==below); }
      auto search = qtl::expr(qtl::op::search, {qtl::expr(qtl::op::column, string("0")), qtl::expr(qtl::op::lit, string("b"))});
      expect("SEARCH past a NUL", rows(s48[all][search]).count({string("a\0b",3)}));
      const char *file = "store48.tmp";
      s48.save(file);
      qtl::store::root.clear();
      s48.get(file);
      std::remove(file);
      expect("rows survive save and load", rows(s48[all])==want);
      expect("filtered query after load", rows(s48[pred])==below);
      qtl::store::root.clear();
      assert(f48 == 0);
      std::cerr << "§48 byte sequence test PASSED (" << want.size() << " rows)\n";
    }

    // §49 a front end that keeps rows a set looks each row up (equality on every
    // column) before inserting it. Those lookups split the index on single values,
    // and later range queries must still find every row. Reported by another user
    // of the library: wrong answers, then a stack overflow. Compared with a plain
    // scan; a column a row lacks makes a predicate unknown, which never matches.
    if( dtree_section("49") )
    {
      using Key = std::string;
      using Row = std::vector<Key>;
      auto num = [](double d){ // an order-preserving key: 0x20, then the double's bits
        uint64_t b; std::memcpy(&b, &d, 8);
        b = (b>>63) ? ~b : (b | (1ULL<<63));
        Key k = "\x20";
        for( int i=7; i>=0; --i ){ k += (char)((b>>(8*i))&0xff); }
        while( k.size()>1 && k.back()=='\0' ){ k.pop_back(); }
        return k;
      };
      auto txt = [](const std::string &t){ return "\x40"+t; };
      struct Q { qtl::expr e; std::function<int(const Row&)> f; }; // f: 0 false, 1 unknown, 2 true
      auto col = [](int i){ return qtl::expr(qtl::op::column, std::to_string(i)); };
      auto cmp = [&](int c, int op, const Key &k){
        qtl::expr e = op==0 ? col(c)<k : op==1 ? col(c)<=k : op==2 ? col(c)>k : op==3 ? col(c)>=k : op==4 ? col(c)==k : col(c)!=k;
        return Q{e, [=](const Row &r){
          if( (int)r.size()<=c ){ return 1; }
          const Key &v = r[c];
          return (int)(op==0 ? v<k : op==1 ? v<=k : op==2 ? v>k : op==3 ? v>=k : op==4 ? v==k : v!=k) * 2;
        }};
      };
      auto AND = [](Q a, Q b){ return Q{qtl::expr(qtl::op::logical_and,{a.e,b.e}), [=](const Row &r){ return std::min(a.f(r),b.f(r)); }}; };
      auto OR  = [](Q a, Q b){ return Q{qtl::expr(qtl::op::logical_or,{a.e,b.e}),  [=](const Row &r){ return std::max(a.f(r),b.f(r)); }}; };
      auto NOT = [](Q a){ return Q{qtl::expr(qtl::op::complement,{a.e}), [=](const Row &r){ return 2-a.f(r); }}; };
      auto between = [&](int c, const Key &lo, const Key &hi){ return AND(cmp(c,3,lo), cmp(c,0,hi)); };

      const std::vector<lex::scalar> all;
      int f49 = 0;
      auto asrow = [](const Row &r){ qtl::row x; for( auto const &k : r ){ x.push_back(lex::scalar(k)); } return x; };
      auto asvec = [](const qtl::row &r){ Row x; for( auto const &c : r ){ x.push_back((Key)c); } return x; };
      // insert like a set, looking the row up first
      auto insert = [&](qtl::store &st, std::set<Row> &truth, const Row &r){
        qtl::expr look = col(0)==r[0];
        for( size_t i=1; i<r.size(); ++i ){ look = qtl::expr(qtl::op::logical_and,{look, col(i)==r[i]}); }
        bool have = false;
        for( auto x : st[all][look] ){ have = have || asvec(x)==r; }
        if( !have ){ st[all] = asrow(r); truth.insert(r); }
      };
      auto check = [&](qtl::store &st, const std::set<Row> &truth, const Q &q, const char *what){
        std::set<Row> got, want;
        for( auto x : st[all][q.e] ){ got.insert(asvec(x)); }
        for( auto const &r : truth ){ if( q.f(r)==2 ){ want.insert(r); } }
        if( got!=want ){ ++f49; std::cerr << "§49 FAIL " << what << ": " << got.size() << " rows, expected " << want.size() << "\n"; }
      };
      const Key NUL = "";
      { // the three reported cases, in order
        qtl::store::root.clear(); qtl::store st; std::set<Row> truth;
        for( Row r : std::vector<Row>{{num(-1),txt("ab"),num(0)},{txt("ab"),txt("ab")},{NUL,txt("c")},{txt(""),txt("ab"),num(1.5)},{txt("")},{txt(""),num(-1),txt("")},{txt(""),num(-1)}} ){ insert(st,truth,r); }
        check(st,truth,between(1,"\x20",num(1)),"case 1");
        qtl::store::root.clear(); truth.clear();
        for( Row r : std::vector<Row>{{num(-1),num(0.5),txt("ab")},{num(1.5),num(0.5)},{txt(""),NUL,txt("c")},{txt("ab"),txt("")},{num(-1),txt(""),num(-1)},{num(-1)},{NUL,NUL,num(-1)},{num(-1),txt("")},{num(-1),NUL,num(-1)}} ){ insert(st,truth,r); }
        check(st,truth,OR(OR(between(2,"\x20",num(1)),between(2,"\x20",num(2))),between(2,num(2),"\x21")),"case 2");
        qtl::store::root.clear(); truth.clear();
        for( Row r : std::vector<Row>{{num(-1),num(0),txt("")},{txt(""),txt(""),txt("")},{num(1),txt("ab"),txt("")},{txt("ab")},{num(-1)},{num(-1),num(2.5)},{NUL,num(1.5)},{num(-1),num(-1),txt("ab")},{num(-1),num(-1)}} ){ insert(st,truth,r); }
        check(st,truth,AND(OR(OR(between(1,"\x20",num(1)),cmp(1,2,num(1))),between(1,"\x40",txt("ab"))),between(2,"\x40",txt("ab"))),"case 3, query 1");
        insert(st,truth,{num(-1),num(-1),num(1.5)});
        check(st,truth,AND(OR(cmp(1,1,num(1)),cmp(1,3,num(0))),OR(cmp(1,0,num(1.5)),cmp(1,2,num(1.5)))),"case 3, query 2");
        check(st,truth,between(0,"\x20",num(0)),"case 3, query 3");
        qtl::store::root.clear();
      }
      { // random tables and queries, as the reporter did
        std::mt19937 g(2026);
        const std::vector<Key> pool{NUL,num(-1),num(0),num(0.5),num(1),num(1.5),num(2),num(2.5),txt(""),txt("a"),txt("ab"),txt("b"),txt("c")};
        auto atom = [&](){ const auto a = g()%3; const auto b = g()%6; const auto &c = pool[g()%pool.size()]; return cmp(a, b, c); };   // draws in a fixed order (argument order is the compiler's choice)
        std::function<Q(int)> any = [&](int d){
          if( d==0 || g()%3==0 ){ return atom(); }
          switch( g()%3 ){
          case 0: return AND(any(d-1),any(d-1));
          case 1: return OR(any(d-1),any(d-1));
          default: return NOT(any(d-1));
          }
        };
        for( int trial=0; trial<80 && f49<5; ++trial ){
          qtl::store::root.clear(); qtl::store st; std::set<Row> truth;
          const int rows = 5 + g()%80;
          for( int n=0; n<rows; ++n ){
            Row r(1+g()%3); for( auto &k : r ){ k = pool[g()%pool.size()]; }
            insert(st,truth,r);
          }
          for( int q=0; q<6; ++q ){ check(st,truth,any(3),("random trial "+std::to_string(trial)).c_str()); }
        }
        qtl::store::root.clear();
      }
      assert(f49 == 0);
      std::cerr << "§49 lookup-then-insert test PASSED\n";
    }

    // §50 arithmetic over a RANGE is sound, including a range that runs to infinity. A leaf's
    // range is a box of intervals; the engine rejects the leaf when the predicate evaluates to F
    // over it. Before this test, (-inf,3)+0 was read as [0,3) and [3,+inf)+0 wrapped round to
    // x<0 || x>=3, so such a leaf could be rejected (or accepted whole) wrongly. For every box,
    // every integer point inside must agree with the verdict: F means no point satisfies the
    // predicate, T means every point does. Boxes: bounded, (-inf,b), [a,+inf), everything.
    if( dtree_section("50") )
    {
      using namespace qtl;
      using bt = interval::b_t;
      auto c0 = expr(op::column, std::string("0")), c1 = expr(op::column, std::string("1"));
      auto lit = [](int v){ return expr(op::lit, interval(lex::scalar(v))); };
      struct Case { const char *name; expr e; std::function<bool(long,long)> f; bool two; };
      std::vector<Case> cases{
        {"col < 3",         c0 < lit(3),                         [](long x,long){ return x<3; }, false},
        {"col+0 < 3",       (c0 + lit(0)) < lit(3),              [](long x,long){ return x<3; }, false},
        {"col+1 < 3",       (c0 + lit(1)) < lit(3),              [](long x,long){ return x+1<3; }, false},
        {"col-1 < 2",       (c0 - lit(1)) < lit(2),              [](long x,long){ return x-1<2; }, false},
        {"col*-2 < 3",      (c0 * lit(-2)) < lit(3),             [](long x,long){ return x*-2<3; }, false},
        {"col*col < 10",    (c0 * c0) < lit(10),                 [](long x,long){ return x*x<10; }, false},
        {"1-col < 0",       (lit(1) - c0) < lit(0),              [](long x,long){ return 1-x<0; }, false},
        {"col*1000 < 3000", (c0 * lit(1000)) < lit(3000),        [](long x,long){ return x*1000<3000; }, false},
        {"col1+col0*1000 < 3000", (c1 + c0 * lit(1000)) < lit(3000), [](long x,long y){ return y+x*1000<3000; }, true},
      };
      auto make = [&](int kind, int a, int b)->interval{
        return kind==0 ? interval(lex::scalar(a),lex::scalar(b))
             : kind==1 ? interval({}, bt(lex::scalar(b),infi))
             : kind==2 ? interval(bt(lex::scalar(a),infi), {})
             : interval();
      };
      int f50 = 0; long verdicts = 0, decided = 0;
      for( auto &k : cases ){
        optexpr<interval,intvec<lex::scalar>> oe(k.e);
        // x ranges over -8..9 for one column; the two-column case uses x in 0..6 and y in 0..4500 in steps of 500
        const int xlo = k.two ? 0 : -8, xhi = k.two ? 7 : 9;
        for( int kx=0; kx<4; ++kx ) for( int a=xlo; a<=xhi; ++a ) for( int b=a+1; b<=xhi+1; ++b ){
          if( (kx==3 && (a!=xlo || b!=a+1)) || (kx==1 && a!=xlo) || (kx==2 && b!=a+1) ){ continue; }
          for( int ky=0; ky<(k.two?4:1); ++ky ) for( int c=0; c<=(k.two?4000:0); c+=500 ) for( int d=c+500; d<=(k.two?4500:500); d+=500 ){
            if( k.two && ((ky==3 && (c!=0 || d!=500)) || (ky==1 && c!=0) || (ky==2 && d!=c+500)) ){ continue; }
            std::vector<interval> iv{ make(kx,a,b) };
            if( k.two ){ iv.push_back(make(ky,c,d)); }
            auto verdict = oe.admits(intvec<lex::scalar>(iv));
            // the integers inside, over a window that reaches past the failing cases
            long x0 = (kx==0||kx==2) ? a : -60, x1 = (kx==0||kx==1) ? b : 60;
            long y0 = !k.two ? 0 : (ky==0||ky==2) ? c : -2000, y1 = !k.two ? 1 : (ky==0||ky==1) ? d : 8000;
            bool yes=false, no=false;
            for( long x=x0;x<x1;++x ) for( long y=y0;y<y1;y+=(k.two?50:1) ){ (k.f(x,y)?yes:no)=true; }
            ++verdicts;
            if( verdict==kleen::F ){ ++decided; if( yes ){ ++f50; if( f50<=5 ) std::cerr << "§50 FAIL " << k.name << " said F, kinds " << kx << "," << ky << " a=" << a << " b=" << b << " c=" << c << " d=" << d << "\n"; } }
            if( verdict==kleen::T ){ ++decided; if( no ){ ++f50; if( f50<=5 ) std::cerr << "§50 FAIL " << k.name << " said T, kinds " << kx << "," << ky << " a=" << a << " b=" << b << " c=" << c << " d=" << d << "\n"; } }
          }
        }
      }
      std::cerr << "§50 arithmetic over ranges: " << verdicts << " boxes, " << decided << " decided (F or T), " << f50 << " wrong\n";
      assert(f50 == 0);
      assert(decided > 100); // the test would pass trivially if every verdict were unknown
      std::cerr << "§50 arithmetic soundness test PASSED\n";
    }

    // §51 arithmetic with the point at infinity (spec 5.2, rules stated by the owner 2026-12-22):
    // inf+inf, inf-inf, inf*0 and inf/inf are the universal range; inf with anything else is
    // inf; x/inf is 0; x/0 is inf unless x contains 0, then universal.
    if( dtree_section("51") )
    {
      using namespace qtl;
      using bt = interval::b_t;
      const interval inf = interval::infinity(), all = interval();
      auto num = [](int v){ return interval(lex::scalar(v)); };
      auto rng = [](int a, int b){ return interval(lex::scalar(a), lex::scalar(b)); };
      auto is_inf  = [&](const interval &i){ return i.is_inf_point() && !i.is_universal(); };
      auto is_all  = [&](const interval &i){ return i.is_universal() && !i.is_inf_point(); };
      auto is_zero = [&](const interval &i){ return i.is_zero_point(); };
      int f51 = 0;
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++f51; std::cerr << "§51 FAIL " << what << "\n"; } };
      expect("inf is not universal", is_inf(inf) && is_all(all) && !is_inf(all) && !is_all(inf));
      expect("inf+inf", is_all(inf+inf));
      expect("inf-inf", is_all(inf-inf));
      expect("inf+3",   is_inf(inf+num(3)));   expect("3+inf", is_inf(num(3)+inf));
      expect("inf-3",   is_inf(inf-num(3)));   expect("3-inf", is_inf(num(3)-inf));
      expect("inf+range", is_inf(inf+rng(1,5)));
      expect("inf+universal", is_all(inf+all));
      expect("inf*0",   is_all(inf*num(0)));   expect("0*inf", is_all(num(0)*inf));
      expect("inf*3",   is_inf(inf*num(3)));   expect("3*inf", is_inf(num(3)*inf));
      expect("inf*-3",  is_inf(inf*num(-3)));
      expect("inf*inf", is_inf(inf*inf));
      expect("inf*range without 0", is_inf(inf*rng(1,5)));
      expect("inf*range with 0",    is_all(inf*rng(-1,5)));
      expect("inf/inf", is_all(inf/inf));
      expect("inf/3",   is_inf(inf/num(3)));
      expect("3/inf",   is_zero(num(3)/inf));  expect("0/inf", is_zero(num(0)/inf));
      expect("universal/inf", is_all(all/inf));
      expect("1/0",     is_inf(num(1)/num(0)));
      expect("-1/0",    is_inf(num(-1)/num(0)));
      expect("(1..2)/0", is_inf(rng(1,2)/num(0)));
      expect("0/0",     is_all(num(0)/num(0)));
      expect("(-1..1)/0", is_all(rng(-1,1)/num(0)));
      expect("(1/0)+1", is_inf((num(1)/num(0))+num(1)));
      expect("1/(1/0)", is_zero(num(1)/(num(1)/num(0))));
      expect("-inf is inf", is_inf(-inf));
      // finite arithmetic is unchanged
      expect("2+3", (num(2)+num(3)).is_point(lex::scalar(5)));
      expect("2*3", (num(2)*num(3)).is_point(lex::scalar(6)));
      expect("6/3", (num(6)/num(3)).is_point(lex::scalar(2)));
      assert(f51 == 0);
      std::cerr << "§51 arithmetic with the point at infinity PASSED\n";
    }

    // §52 a split whose boundary lies outside the leaf's own range on that column is not a
    // split: the lower child's path equals the parent's, root[p] is overwritten by an interior
    // vertex that lists itself as a child, and the next search recurses until the stack ends.
    // Found by Chris's randomized test (2026-12-22): nine rows, then a query combining
    // col0 < 1 OR col0 > 1 with col0 > 1.5 crashed. Rows hold order-preserving byte keys (null is
    // the empty string, text is "\x40"+text, a number is "\x20" and the double's bytes with the sign
    // bit flipped, trailing zeros dropped). Each case is compared with a plain scan, Kleene logic.
    if( dtree_section("52") )
    {
      using namespace qtl;
      auto kn = [](double d){ uint64_t u; std::memcpy(&u,&d,8); u ^= 0x8000000000000000ULL; std::string k(1,'\x20');
        for( int b=7;b>=0;--b ){ k.push_back((char)((u>>(8*b))&0xff)); } while( k.size()>1 && k.back()==0 ){ k.pop_back(); } return k; };
      auto kt = [](const std::string &t){ return "\x40"+t; };
      using Row = std::vector<std::string>;
      // an atom: lo <= column c < hi; a row without column c is unknown
      struct Atom { int c; std::string lo, hi; };
      struct Q { std::vector<std::vector<Atom>> or_of_and; };            // OR of ANDs of atoms
      auto col = [](int i){ return expr(op::column, std::to_string(i)); };
      auto lit = [](const std::string &v){ return expr(op::lit, v); };
      auto atom_expr = [&](const Atom &a){ return col(a.c) >= lit(a.lo) && col(a.c) < lit(a.hi); };
      auto atom_val = [](const Atom &a, const Row &r)->int{ // 0 F, 1 U, 2 T
        if( (int)r.size() <= a.c ){ return 1; }
        return (r[a.c] >= a.lo && r[a.c] < a.hi) ? 2 : 0; };
      auto and3 = [](int x,int y){ return std::min(x,y); };
      auto or3  = [](int x,int y){ return std::max(x,y); };
      auto run = [&](const std::vector<Row> &rows, const std::vector<std::vector<std::vector<Atom>>> &queries, const char *what)->int{
        store DB; store::root.clear();
        std::vector<Row> inserted;                                       // what the lookup below lets in
        for( auto &r : rows ){
          bool known=false;                                              // a stored row equal to r on every column of r
          for( auto &e : inserted ){ if( e.size()>=r.size() && std::equal(r.begin(), r.end(), e.begin()) ){ known=true; break; } }
          if( !known ){ inserted.push_back(r); }
          std::optional<expr> e;                                         // look the row up first, as a set
          for( size_t i=0;i<r.size();++i ){ auto c = (col(i) == lit(r[i])); e = e ? (*e && c) : c; }
          int found=0; if( e ){ for( auto x : DB[*e] ){ (void)x; ++found; } }
          qtl::row rr; for( auto &k : r ){ rr.push_back(lex::scalar(k)); }
          if( !found ){ DB[qtl::row()] = rr; }
        }
        std::set<Row> uniq(inserted.begin(), inserted.end());
        int bad=0;
        for( int pass=0; pass<2; ++pass ) for( auto &q : queries ){
          std::optional<expr> e;
          for( auto &conj : q ){
            std::optional<expr> a;
            for( auto &at : conj ){ auto x = atom_expr(at); a = a ? (*a && x) : x; }
            e = e ? (*e || *a) : *a;
          }
          std::set<Row> got, want;
          for( auto x : DB[*e] ){ Row r; for( auto &c : x ){ r.push_back(lex::string::_string(lex::string(c))); } got.insert(r); }
          for( auto &r : uniq ){
            int t = 0;
            for( auto &conj : q ){ int a = 2; for( auto &at : conj ){ a = and3(a, atom_val(at,r)); } t = or3(t,a); }
            if( t==2 ){ want.insert(r); }
          }
          if( got != want ){ ++bad; std::cerr << "§52 FAIL " << what << ": " << got.size() << " rows, expected " << want.size() << "\n"; }
        }
        return bad;
      };
      int f52 = 0;
      // the reduced case
      {
        std::vector<Row> rows{ {kt("a")}, {kn(0)}, {kn(2),kt("c")}, {kn(2.5)}, {kt("")}, {kn(1)}, {kn(1),"",kn(1.5)}, {kt(""),kt("c"),kn(-1)}, {kn(1),kn(0.5)} };
        auto below = [&](int c,double v){ return Atom{c, "\x20", kn(v)}; };
        auto above = [&](int c,double v){ return Atom{c, kn(v)+std::string(1,'\0'), "\x21"}; }; // col > key(v), written as >= key(v)+"\0"
        std::vector<std::vector<std::vector<Atom>>> qs{
          { {below(0,1.5)}, {above(0,1.5)} },
          { {below(1,1)}, {above(1,1)} },
          { {below(0,1)}, {above(0,1)}, {Atom{1,"\x40",kt("c")}} },
          { {below(0,1), above(0,1.5)}, {above(0,1), above(0,1.5)} },   // (<1 OR >1) AND >1.5, distributed
        };
        f52 += run(rows, qs, "reduced case");
      }
      // random tables and queries over the same values
      {
        std::mt19937_64 rng(52);
        std::vector<std::string> vals{ "", kn(-1), kn(0), kn(0.5), kn(1), kn(1.5), kn(2), kn(2.5), kt(""), kt("a"), kt("ab"), kt("b"), kt("c") };
        const double nums[] = {-1,0,0.5,1,1.5,2,2.5};
        const char *txt[] = {"","a","ab","b","c"};
        for( int trial=0; trial<400; ++trial ){
          std::vector<Row> rows; int n = 1 + rng()%12;
          for( int i=0;i<n;++i ){ Row r; int w = 1 + rng()%3; for( int c=0;c<w;++c ){ r.push_back(vals[rng()%vals.size()]); } rows.push_back(r); }
          std::vector<std::vector<std::vector<Atom>>> qs;
          for( int j=0;j<6;++j ){
            std::vector<std::vector<Atom>> disj; int nd = 1 + rng()%3;
            for( int d=0; d<nd; ++d ){
              std::vector<Atom> conj; int na = 1 + rng()%3;
              for( int a=0;a<na;++a ){
                int c = rng()%3; int kind = rng()%4; double v = nums[rng()%7]; std::string t = txt[rng()%5];
                conj.push_back( kind==0 ? Atom{c,"\x20",kn(v)} : kind==1 ? Atom{c,kn(v)+std::string(1,'\0'),"\x21"}
                              : kind==2 ? Atom{c,"\x40",kt(t)} : Atom{c,kt(t)+std::string(1,'\0'),"\x41"} );
              }
              disj.push_back(conj);
            }
            qs.push_back(disj);
          }
          f52 += run(rows, qs, "random trial");
          if( f52 > 5 ){ break; }
        }
      }
      assert(f52 == 0);
      std::cerr << "§52 degenerate split test PASSED\n";
    }

    // §53 the empty value is both the empty string and, when arithmetic produces it, the projective
    // infinity. A stored empty value (a column value, a literal) must keep string order: the least
    // string, equal to itself. The infinity that arithmetic produces compares by position (owner,
    // 2026-12-22): on the left of a comparison it is the lowest value, on the right the highest.
    if( dtree_section("53") )
    {
      using namespace qtl;
      const std::string v[3] = {"", "a", "b"};
      const char *nm[3] = {"''", "'a'", "'b'"};
      int f53 = 0;
      auto expect = [&](const std::string &what, kleen got, bool want){
        if( (got==kleen::T) != want || got==kleen::U ){ ++f53; std::cerr << "§53 FAIL " << what << "\n"; } };
      for( int i=0;i<3;++i ) for( int j=0;j<3;++j ){
        interval lhs{lex::scalar(v[i])}; interval rhs{lex::scalar(v[j])};
        std::string p = std::string(nm[i]) + " op " + nm[j];
        expect(p+" <",  (lhs<rhs),  v[i]<v[j]);   expect(p+" <=", (lhs<=rhs), v[i]<=v[j]);
        expect(p+" >",  (lhs>rhs),  v[i]>v[j]);   expect(p+" >=", (lhs>=rhs), v[i]>=v[j]);
        expect(p+" ==", (lhs==rhs), v[i]==v[j]);  expect(p+" !=", (lhs!=rhs), v[i]!=v[j]);
      }
      // infinity against a number, a range, a stored empty value and itself
      const interval inf = interval::infinity();
      interval one{lex::scalar(1)}; interval rg{lex::scalar(1),lex::scalar(5)}; interval emp{lex::scalar(std::string())};
      for( const interval *o : {&one, &rg} ){
        expect("inf < x",  (inf<*o),  true);  expect("x < inf",  (*o<inf),  true);
        expect("inf <= x", (inf<=*o), true);  expect("x <= inf", (*o<=inf), true);
        expect("inf > x",  (inf>*o),  false); expect("x > inf",  (*o>inf),  false);
        expect("inf >= x", (inf>=*o), false); expect("x >= inf", (*o>=inf), false);
        expect("inf == x", (inf==*o), false); expect("x == inf", (*o==inf), false);
      }
      expect("inf < inf",  (inf<inf),  true);  expect("inf <= inf", (inf<=inf), true);
      expect("inf > inf",  (inf>inf),  false); expect("inf >= inf", (inf>=inf), false);
      expect("inf == inf", (inf==inf), true);  expect("inf != inf", (inf!=inf), false);
      // a stored empty value is not infinity
      expect("'' is not inf", (emp==inf), false);
      expect("'' < 'a' stays", (emp<interval{lex::scalar(std::string("a"))}), true);
      assert(f53 == 0);
      std::cerr << "§53 empty string and infinity PASSED\n";
    }

    // §54 a leaf whose range makes the predicate T is returned whole, without evaluating its rows.
    // Sound only if the predicate is of a trusted kind and no row is too short to have a column it
    // reads. (a) the shortcut fires and saves the row evaluation; (b) rows too short for the
    // predicate's column are not returned just because the leaf's range looks like a match;
    // (c) predicates it must not trust (a function, MATCH, division) get no shortcut.
    if( dtree_section("54") )
    {
      using namespace qtl;
      auto col = [](int i){ return expr(op::column, std::to_string(i)); };
      auto lit = [](int v){ return expr(op::lit, interval(lex::scalar(v))); };
      auto rowset = [](store::lval h){ std::set<std::vector<std::string>> got;
        for( auto r : h ){ std::vector<std::string> v; for( auto &c : r ){ v.push_back(lex::string::_string(lex::string(c))); } got.insert(v); } return got; };
      int f54 = 0;
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++f54; std::cerr << "§54 FAIL " << what << "\n"; } };
      // (a) one numeric column; the first query splits the index, the second can accept leaves whole
      {
        store s54; store::root.clear();
        for( int i=0;i<400;++i ){ s54[std::vector<lex::scalar>{}] = row{lex::scalar(i)}; }
        auto q = col(0) >= lit(100) && col(0) < lit(300);
        // each query splits the index at one more boundary of the predicate; a few passes refine it
        // until the leaf inside the range is a leaf of its own
        std::set<std::vector<std::string>> want;
        for( int i=100;i<300;++i ){ want.insert({lex::string::_string(lex::string(lex::scalar(i)))}); }
        unsigned long evaluated1 = 0; bool every_pass_right = true; int accepted_on = -1;
        for( int pass=0; pass<5; ++pass ){
          traversal_stats::reset();
          if( rowset(s54[q]) != want ){ every_pass_right = false; }
          if( pass==0 ){ evaluated1 = traversal_stats::leaf_rows_evaluated; }
          if( accepted_on<0 && traversal_stats::leaves_accepted>0 ){ accepted_on = pass; }
        }
        expect("every pass is right", every_pass_right);
        expect("leaves accepted whole once the index is refined", accepted_on > 0 && traversal_stats::rows_accepted == 200);
        expect("accepted rows are not evaluated", traversal_stats::leaf_rows_evaluated < evaluated1 / 2);
        auto first = std::set<std::vector<std::string>>{}; (void)first;
        std::cerr << "§54 whole leaves: first accepted on pass " << accepted_on << "; last pass " << traversal_stats::leaves_accepted << " accepted holding "
                  << traversal_stats::rows_accepted << " rows; rows evaluated " << evaluated1 << " then " << traversal_stats::leaf_rows_evaluated << "\n";
      }
      // (b) rows with one column among rows with two; a predicate on column 1
      {
        store s54; store::root.clear();
        std::set<std::vector<std::string>> want;
        for( int i=0;i<400;++i ){
          row r = (i%7==0) ? row{lex::scalar(i)} : row{lex::scalar(i), lex::scalar(i)};
          s54[std::vector<lex::scalar>{}] = r;
          if( i%7!=0 && i>=100 && i<300 ){ std::vector<std::string> v; for( auto &c : r ){ v.push_back(lex::string::_string(lex::string(c))); } want.insert(v); }
        }
        auto q = col(1) >= lit(100) && col(1) < lit(300);
        for( int pass=0; pass<3; ++pass ){ expect("short rows are not returned", rowset(s54[q]) == want); }
      }
      // (c) function and MATCH predicates get no shortcut, and stay right
      {
        store s54; store::root.clear();
        for( int i=0;i<200;++i ){ s54[std::vector<lex::scalar>{}] = row{lex::scalar(i)}; }
        auto q = (col(0) >= lit(0)) && (expr(operation(op::function, std::string("ABS")), {col(0)}) < lit(1000));
        traversal_stats::reset();
        for( int pass=0; pass<3; ++pass ){ expect("function predicate", rowset(s54[q]).size() == 200); }
        expect("no shortcut for a function", traversal_stats::leaves_accepted == 0);
        expect("not trusted: function", !q.covered_columns().has_value());
        auto m = expr(op::match, {col(0), expr(op::lit, std::string("a.*"))});
        expect("not trusted: match", !m.covered_columns().has_value());
        expect("trusted: comparison", (col(1) < lit(3)).covered_columns() == std::optional<std::size_t>(2));
      }
      assert(f54 == 0);
      std::cerr << "§54 whole-leaf acceptance PASSED\n";
    }

    // §55 a prefix handle tells the search about its prefix: the index prunes and splits on the prefix
    // columns, where it used to read every row of the store and filter afterwards. The answers are the
    // same; the rows evaluated fall once the index has learned the prefix columns.
    if( dtree_section("55") )
    {
      using namespace qtl;
      int f55 = 0;
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++f55; std::cerr << "§55 FAIL " << what << "\n"; } };
      // Twice: the seek OFF (the index must learn the prefix, as before) and ON (a prefix matching at most leaf_seek_max_run rows, 256 since 2026-12-30, is sought, so the first pass is already
      // cheap and nothing is learned; what must hold is that a pass reads a small fraction of the rows a full scan would). The one-column prefix here matches about 75 rows: it learned
      // down to no rows evaluated while the limit was 16 (DESIGN_NOTES 66e); with the seek ON it reads about 140 rows per lookup, the run and the unsorted tail.
      for( int seek55=0; seek55<2; ++seek55 ){
      qtl::use_leaf_seek = seek55!=0;
      store s55; store::root.clear();
      std::mt19937_64 rng(55);
      std::vector<std::vector<lex::scalar>> data;
      for( int i=0;i<3000;++i ){
        std::vector<lex::scalar> v{ lex::scalar(std::string("w") + std::to_string(rng()%40)), lex::scalar((int)(rng()%10)), lex::scalar(i) };
        if( i%11==0 ){ v.resize(1); }                       // some rows have only the first column
        data.push_back(v);
        row r; for( auto &x : v ){ r.push_back(x); }
        s55[std::vector<lex::scalar>{}] = r;
      }
      auto enc_row = [](const row &r){ std::vector<std::string> v; for( auto &c : r ){ v.push_back(lex::string::_string(lex::string(c))); } return v; };
      for( int cols=1; cols<=2; ++cols ){
        unsigned long first_eval = 0, last_eval = 0;
        for( int pass=0; pass<4; ++pass ){
          bool right = true; unsigned long eval = 0;
          for( int k=0;k<40;++k ){
            std::vector<lex::scalar> prefix{ lex::scalar(std::string("w") + std::to_string(k)) };
            if( cols==2 ){ prefix.push_back(lex::scalar(k%10)); }
            std::set<std::vector<std::string>> want, got;
            for( auto &v : data ){
              if( v.size() < prefix.size() ){ continue; }
              bool match = true; for( size_t i=0;i<prefix.size() && match;++i ){ match = (v[i]==prefix[i]); }
              if( match ){ row r; for( auto &x : v ){ r.push_back(x); } want.insert(enc_row(r)); }
            }
            traversal_stats::reset();
            for( auto r : s55[prefix] ){ got.insert(enc_row(r)); }
            eval += traversal_stats::leaf_rows_evaluated;
            if( got != want ){ right = false; }
          }
          expect(("answers, columns " + std::to_string(cols) + ", pass " + std::to_string(pass)).c_str(), right);
          if( pass==0 ){ first_eval = eval; } last_eval = eval;
        }
        std::cerr << "§55 " << cols << "-column prefix: rows evaluated " << first_eval << " (first pass) then " << last_eval << " (fourth)\n";
        if( seek55 ){ expect("a sought prefix reads a fraction of a full scan", last_eval * 4 < (unsigned long)data.size() * 40); }
        else{ expect("the index learns the prefix", last_eval < first_eval / 4); }
        // a leaf that holds one value of column 0 is accepted whole, so a one-column prefix evaluates no row once learned. (After a
        // fast sorted split that inherited the parent's ranges this was 2,699 rows on pass 4; the halves' column 0 is exact now.)
        if( cols==1 && !seek55 ){ expect("a one-column prefix is answered without evaluating rows once learned", last_eval==0); }
      }
      }
      qtl::use_leaf_seek = true;
      assert(f55 == 0);
      std::cerr << "§55 prefix handles use the index PASSED\n";
    }

    // §56 the candidate split boundaries are kept in a std::set, whose comparator must be a strict weak
    // ordering. basic_boundary::operator< is not one (a pole, the end with no value, is below everything
    // and everything is below it), and an empty string in a query produces a pole: libc++'s hardened mode
    // aborted in section 49 and with libstdc++ the behaviour is undefined. boundary_order is a total order;
    // every triple of awkward boundaries must obey irreflexivity, asymmetry and transitivity.
    if( dtree_section("56") )
    {
      using namespace qtl;
      std::vector<boundary_t> bs;
      for( auto v : {std::string(), std::string("a"), std::string("ab"), std::string("b"), std::string("a\0b",3), std::string("\xff\xff")} ){
        bs.push_back(boundary_t(lex::scalar(v), infi)); bs.push_back(boundary_t(lex::scalar(v), supre));
      }
      for( double d : {-1.0, 0.0, 0.5, 1.0, 1e300} ){ bs.push_back(boundary_t(lex::scalar(d), infi)); bs.push_back(boundary_t(lex::scalar(d), supre)); }
      bs.push_back(boundary_t());                               // the pole itself
      auto violations = [&](auto less){
        int bad = 0;
        for( auto &a : bs ){
          if( less(a,a) ){ ++bad; }
          for( auto &b : bs ){
            if( less(a,b) && less(b,a) ){ ++bad; }
            for( auto &c : bs ){ if( less(a,b) && less(b,c) && !less(a,c) ){ ++bad; } }
          }
        }
        return bad;
      };
      int ours = violations(boundary_order<boundary_t>());
      int evaluator = violations([](const boundary_t &a, const boundary_t &b){ return a < b; });
      std::cerr << "§56 strict-weak-order violations over " << bs.size() << " boundaries: boundary_order " << ours
                << ", basic_boundary::operator< " << evaluator << " (the evaluator's ordering, not for std::set)\n";
      assert(ours == 0);
      std::set<boundary_t, boundary_order<boundary_t>> set;          // and a set built from them has no duplicates
      for( auto &b : bs ){ set.insert(b); set.insert(b); }
      std::size_t distinct = 0;                                     // elements no earlier one is equivalent to
      for( std::size_t i=0;i<bs.size();++i ){ bool dup=false; for( std::size_t j=0;j<i && !dup;++j ){ dup = !boundary_order<boundary_t>()(bs[i],bs[j]) && !boundary_order<boundary_t>()(bs[j],bs[i]); } if( !dup ){ ++distinct; } }
      assert(set.size() == distinct && distinct == bs.size()-1);     // the pole appears twice in the list
      std::cerr << "§56 boundary ordering PASSED\n";
    }

    // §57 what a port to a mapped file relies on. A block is a plain value (no vtable, so no pointer that
    // changes from run to run); reading writes nothing, so a read-only store changes no byte of the lattice
    // however many queries it answers; a boundary can be CHOSEN while reading and APPLIED later to the leaf
    // holding a given row, and applying one that does not divide the leaf does nothing; and modifying the
    // store while a query reads it is an error, not stale memory.
    if( dtree_section("57") )
    {
      using namespace qtl;
      static_assert(!std::is_polymorphic_v<block> && !std::is_polymorphic_v<vertex>, "a block must have no vtable");
      int f57 = 0;
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++f57; std::cerr << "§57 FAIL " << what << "\n"; } };
      auto col = [](int i){ return expr(op::column, std::to_string(i)); };
      auto lit = [](int v){ return expr(op::lit, interval(lex::scalar(v))); };
      // everything the lattice holds: every path, and for a leaf its bytes, row count and generation
      auto digest = [](){
        std::ostringstream o;
        for( auto &kv : *store::root.m ){
          o << kv.first << "=";
          if( !kv.second ){ o << "null;"; continue; }
          if( kv.second->is_leaf() ){ auto &b = kv.second->leaf(); o << "leaf" << b.size() << "/" << b.generation() << ":" << b.raw(); }
          else { o << *kv.second; }
          o << ";";
        }
        return o.str();
      };
      auto rowset = [](store::lval h){ std::set<std::vector<std::string>> got;
        for( auto r : h ){ std::vector<std::string> v; for( auto &c : r ){ v.push_back(lex::string::_string(lex::string(c))); } got.insert(v); } return got; };
      auto fill = [&](store &s, int n){ store::root.clear(); for( int i=0;i<n;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(i), lex::scalar(i%7)}; } };
      auto want_below = [&](int n, int v){ std::set<std::vector<std::string>> w; for( int i=0;i<n;++i ){ if( i<v ){ w.insert({lex::string::_string(lex::string(lex::scalar(i))), lex::string::_string(lex::string(lex::scalar(i%7)))}); } } return w; };
      // (1) a read-only store: queries change nothing and report the splits they would have made
      {
        store s; fill(s, 300);
        const auto before = digest();
        store::split_on_read = false;
        std::vector<std::tuple<row,int,boundary_t>> learned;
        store::learned_split = [&](const row &r, int c, const boundary_t &b){ learned.emplace_back(r, c, b); };
        bool right = true;
        for( int pass=0; pass<4; ++pass ) for( int v : {50, 120, 200, 260} ){ right = right && (rowset(s[col(0) < lit(v)]) == want_below(300, v)); }
        store::split_on_read = true; store::learned_split = nullptr;
        expect("a read-only store answers correctly", right);
        expect("reading changed no byte of the lattice", digest() == before);
        expect("the splits it would have made were reported", !learned.empty());
        // (2) apply them later, to the leaf that holds the recorded row
        int applied = 0;
        for( auto &[r, c, b] : learned ){
          const auto d0 = digest();
          bool did = store::split_at(store::root, r, c, b);
          if( did ){ ++applied; expect("an applied split changes the lattice", digest() != d0); }
          else { expect("a split that does not divide the leaf changes nothing", digest() == d0); }
          expect("applying the same boundary twice is a no-op the second time", !store::split_at(store::root, r, c, b) && (!did || true));
        }
        expect("at least one reported split applied", applied > 0);
        bool still = true; for( int v : {50, 120, 200, 260} ){ still = still && (rowset(s[col(0) < lit(v)]) == want_below(300, v)); }
        expect("answers are unchanged after applying them", still);
      }
      // (3) a boundary outside the leaf's range, or leaving a side empty, or in an empty store: nothing happens
      {
        store s; fill(s, 40);
        const row any{lex::scalar(5), lex::scalar(5)};
        const boundary_t far(lex::scalar(1000), infi);
        const auto d0 = digest();
        expect("a boundary above every row leaves a side empty: no-op", !store::split_at(store::root, any, 0, far) && digest() == d0);
        expect("a boundary below every row leaves a side empty: no-op", !store::split_at(store::root, any, 0, boundary_t(lex::scalar(-1000), infi)) && digest() == d0);
        expect("a boundary through the rows splits", store::split_at(store::root, any, 0, boundary_t(lex::scalar(20), infi)));
        const auto d1 = digest();
        expect("a boundary outside the child's range: no-op", !store::split_at(store::root, any, 0, boundary_t(lex::scalar(30), infi)) && digest() == d1);
        store::root.clear();
        expect("an empty store: no-op and nothing created", !store::split_at(store::root, any, 0, far) && store::root.m->empty());
      }
      // (4) modifying the store while a query reads it is an error, not stale memory
      {
        store s; fill(s, 50);
        bool threw = false;
        try { for( auto r : s[col(0) >= lit(0)] ){ (void)r; s[std::vector<lex::scalar>{}] = row{lex::scalar(999), lex::scalar(1)}; } }
        catch( const std::runtime_error & ){ threw = true; }
        expect("a store modified during a query throws", threw);
      }
      store::split_on_read = true; store::learned_split = nullptr;
      assert(f57 == 0);
      std::cerr << "§57 read-only store, choose and apply, borrowed reads PASSED\n";
    }

    // §58 deleting many rows in one call: the same rows go as when they are deleted one at a time, with the
    // index refined (so they are spread over several leaves) and duplicates in the list, and what is left
    // answers queries like a plain scan. Deleting one at a time rewrote a leaf per row (quadratic).
    if( dtree_section("58") )
    {
      using namespace qtl;
      int f58 = 0;
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++f58; std::cerr << "§58 FAIL " << what << "\n"; } };
      auto col = [](int i){ return expr(op::column, std::to_string(i)); };
      auto lit = [](int v){ return expr(op::lit, interval(lex::scalar(v))); };
      auto all = [&](store &s){ std::set<std::vector<std::string>> got;
        for( auto r : s[std::vector<lex::scalar>{}] ){ std::vector<std::string> v; for( auto &c : r ){ v.push_back(lex::string::_string(lex::string(c))); } got.insert(v); } return got; };
      std::mt19937_64 rng(58);
      for( int refine=0; refine<2; ++refine ){
        store s; store::root.clear();
        const int N = 600;
        std::vector<row> victims; std::set<int> gone_ids;
        for( int i=0;i<N;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(i), lex::scalar(i%9)}; }
        if( refine ){ for( int pass=0; pass<4; ++pass ) for( int v : {100, 250, 400, 520} ){ for( auto r : s[col(0) < lit(v)] ){ (void)r; } } }
        for( int i=0;i<N;++i ){ if( rng()%4==0 ){ victims.push_back(row{lex::scalar(i), lex::scalar(i%9)}); gone_ids.insert(i); } }
        victims.push_back(victims.front());                                  // a duplicate in the list
        victims.push_back(row{lex::scalar(100000), lex::scalar(1)});          // a row that is not stored
        auto gone = store::erase_rows(victims);
        expect("count of rows removed", gone == gone_ids.size());
        std::set<std::vector<std::string>> want;
        for( int i=0;i<N;++i ){ if( !gone_ids.count(i) ){ want.insert({lex::string::_string(lex::string(lex::scalar(i))), lex::string::_string(lex::string(lex::scalar(i%9)))}); } }
        expect("what is left", all(s) == want);
        bool right = true;
        for( int v : {50, 300, 599} ){
          std::set<std::vector<std::string>> w, g;
          for( auto &r : want ){ (void)r; }
          for( int i=0;i<v;++i ){ if( !gone_ids.count(i) ){ w.insert({lex::string::_string(lex::string(lex::scalar(i))), lex::string::_string(lex::string(lex::scalar(i%9)))}); } }
          for( auto r : s[col(0) < lit(v)] ){ std::vector<std::string> x; for( auto &c : r ){ x.push_back(lex::string::_string(lex::string(c))); } g.insert(x); }
          right = right && (w == g);
        }
        expect("queries after the delete", right);
        expect("deleting them again removes nothing", store::erase_rows(victims) == 0);
      }
      assert(f58 == 0);
      std::cerr << "§58 batch delete PASSED\n";
    }

    // §59 a leaf is a box in the path's coordinates and its rows may fill less of it. Each leaf keeps the range
    // of the values it holds in every column, and a query narrows the leaf's path by it: a leaf with no
    // lower bound whose smallest value is 0 answers "x >= 0" whole, and a leaf that holds no value below 100
    // is not read for "x < 50". The ranges follow inserts and deletes.
    if( dtree_section("59") )
    {
      using namespace qtl;
      int f59 = 0;
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++f59; std::cerr << "§59 FAIL " << what << "\n"; } };
      auto col = [](int i){ return expr(op::column, std::to_string(i)); };
      auto lit = [](int v){ return expr(op::lit, interval(lex::scalar(v))); };
      auto count = [&](store &s, const expr &e){ long n = 0; for( auto r : s[e] ){ (void)r; ++n; } return n; };
      // (a) the unbounded leaf is accepted whole
      {
        store s; store::root.clear();
        for( int i=0;i<300;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(i)}; }
        for( int pass=0; pass<4; ++pass ){ for( int v : {100, 200} ){ count(s, col(0) < lit(v)); } }
        traversal_stats::reset();
        auto n = count(s, col(0) >= lit(0));
        expect("x >= 0 returns every row", n == 300);
        expect("every leaf, including the one with no lower bound, is accepted whole", traversal_stats::leaf_rows_evaluated == 0 && traversal_stats::rows_accepted == 300);
        store::use_leaf_ranges = false; traversal_stats::reset();
        n = count(s, col(0) >= lit(0));
        store::use_leaf_ranges = true;
        expect("without the ranges the same answer, with rows evaluated", n == 300 && traversal_stats::leaf_rows_evaluated > 0);
      }
      // (b) a leaf that holds nothing the predicate can match is not read, even before the index is split
      {
        store s; store::root.clear();
        for( int i=100;i<400;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(i)}; }
        traversal_stats::reset();
        auto n = count(s, col(0) < lit(50));
        expect("nothing below 50", n == 0);
        expect("the leaf is not read", traversal_stats::leaves_skipped == 1 && traversal_stats::leaf_rows_evaluated == 0);
        traversal_stats::reset();
        n = count(s, col(0) < lit(150));
        expect("50 rows below 150", n == 50 && traversal_stats::leaf_rows_evaluated > 0);
      }
      // (c) the ranges follow deletes (an extreme goes) and inserts (a new extreme arrives)
      {
        store s; store::root.clear();
        for( int i=0;i<10;++i ){ s[std::vector<lex::scalar>{}] = row{lex::scalar(i)}; }
        s[row{lex::scalar(0)}] = nullptr;
        expect("after the smallest is deleted, nothing is below 1", count(s, col(0) < lit(1)) == 0);
        s[std::vector<lex::scalar>{}] = row{lex::scalar(-3)};
        expect("a new smallest is found", count(s, col(0) < lit(0)) == 1);
        store::erase_rows({row{lex::scalar(9)}, row{lex::scalar(8)}});
        expect("after the largest are deleted, nothing is above 7", count(s, col(0) > lit(7)) == 0 && count(s, col(0) > lit(6)) == 1);
      }
      // (d) rows that lack a column do not make a leaf look like a match
      {
        store s; store::root.clear();
        for( int i=0;i<50;++i ){ s[std::vector<lex::scalar>{}] = (i%5==0) ? row{lex::scalar(i)} : row{lex::scalar(i), lex::scalar(i)}; }
        long want = 0; for( int i=0;i<50;++i ){ if( i%5!=0 && i>=10 ){ ++want; } }
        bool right = true; for( int pass=0; pass<4; ++pass ){ right = right && (count(s, col(1) >= lit(10)) == want); }
        expect("short rows are not returned", right);
      }
      assert(f59 == 0);
      std::cerr << "§59 leaf column ranges PASSED\n";
    }

    // §60 splitting a leaf that has a sorted part: on column 0 the split is a binary search and two runs of bytes
    // (block::split_sorted_column0), and the halves inherit the leaf's summary ranges, which are then too wide,
    // never wrong. Every query must still agree with a plain scan, over several passes (each pass splits more), after
    // deletes and after inserts that make a tail again; and the leaves must really have been split that way.
    // §61 the minimum leaf size asks for the leaf's OWN size, and ascending lookups by value build no chain of leaves (after Chris's Claude's section 62 on minleaf2, a1eaf8a, 2027-01-01).
    // A leaf below split_min_rows is not split by a search; one at it is. Before, the minimum was compared with the rows the search READ, which for a search that seeks is a run of the sorted part and the
    // tail, far below the leaf's size. Controls: with the minimum 0 the small leaf does split; a minimum above a big leaf keeps it whole although the search reads all of it.
    if( dtree_section("61") )
    {
      using qtl::op;
      int bad = 0;
      auto col = [](int i){ return qtl::expr(op::column, std::to_string(i)); };
      auto lit = [](int v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(lex::scalar(v)))); };
      auto leaves = [&]{ std::size_t n = 0; for( auto &kv : *qtl::store::root.m ){ n += kv.second && kv.second->is_leaf(); } return n; };
      qtl::test pl;
      auto count = [&](const qtl::expr &e){ std::size_t n = 0; for( auto r : pl.s[e] ){ (void)r; ++n; } return n; };
      auto fill = [&](int n){ pl.clear(); for( int i = 0; i < n; ++i ){ pl[qtl::row()] = qtl::row{lex::scalar(i*7919%100003), lex::scalar(i%10), lex::scalar(i)}; } };
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++bad; std::cerr << "§61 FAIL " << what << "\n"; } };
      const auto saved = qtl::store::split_min_rows;
      qtl::store::split_min_rows = 1000;
      fill(990);
      expect("a predicate on column 1, small leaf", count(qtl::expr(op::equal_to, {col(1), lit(3)})) == 99);
      expect("a leaf below the minimum is not split", leaves() == 1);
      fill(1000);
      expect("a predicate on column 1", count(qtl::expr(op::equal_to, {col(1), lit(3)})) == 100);
      expect("a leaf at the minimum is split", leaves() == 2);
      for( int k = 0; k < 10; ++k ){ expect("every value of column 1", count(qtl::expr(op::equal_to, {col(1), lit(k)})) == 100); }
      qtl::store::split_min_rows = 0; fill(990);
      count(qtl::expr(op::equal_to, {col(1), lit(3)}));
      expect("control: with the minimum 0 the small leaf splits", leaves() == 2);
      qtl::store::split_min_rows = 1000; fill(15000);
      std::vector<int> ids; for( int i = 0; i < 300; ++i ){ ids.push_back(i*7919%100003); } std::sort(ids.begin(), ids.end());
      for( int id : ids ){ expect("one row by its value, ascending", count(qtl::expr(op::equal_to, {col(0), lit(id)})) == 1); }
      expect("and no chain", leaves() == 1);
      // the case the old comparison got wrong: a search that SEEKS reads a run of 250 rows of a leaf of 15000 (col0 = i % 60, a point lookup on column 0) and most of them fail: the leaf is over the minimum, so it splits
      qtl::store::split_min_rows = 1000; pl.clear(); for( int i = 0; i < 15000; ++i ){ pl[qtl::row()] = qtl::row{lex::scalar(i%60), lex::scalar(i%10), lex::scalar(i)}; }
      count(qtl::expr(op::logical_and, {qtl::expr(op::equal_to, {col(0), lit(7)}), qtl::expr(op::greater_equal, {col(2), lit(14000)})}));
      expect("a leaf over the minimum splits although the seek read only its run", leaves() >= 2);
      qtl::store::split_min_rows = 20000; fill(15000);
      count(qtl::expr(op::equal_to, {col(1), lit(3)}));
      expect("a leaf below a high minimum is not split by a search that reads all of it", leaves() == 1);
      qtl::store::split_min_rows = saved; pl.clear();
      if( bad ){ std::cerr << "§61 FAILED: " << bad << "\n"; std::exit(1); }
      std::cerr << "§61 minimum leaf size PASSED\n";
    }

    // §63 a RANGE on column 0 is sought when its run is at most 1/leaf_seek_range_fraction of the leaf's sorted part (DESIGN_NOTES 74). Chris's prefix searches: 100 of them over one 1.7M-row leaf took 78 s because each
    // read the whole leaf. Here 20,000 rows in one leaf, a prefix search returning a few hundred: the rows EVALUATED equal the rows returned (nothing read in vain), and the lattice stays one leaf (no failures, so no splits
    // learned). Controls: the fraction 0 reads the leaf whole (evaluated >= 20,000) and splits it; a run that is more than 1/16 of a small leaf is read whole too. Answers equal the model throughout.
    if( dtree_section("63") )
    {
      using qtl::op;
      int bad = 0; const auto saved = qtl::leaf_seek_range_fraction;
      auto c0 = qtl::expr(op::column, std::string("0"));
      auto lit = [](const std::string &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(lex::scalar(v)))); };
      auto leaves = [&]{ std::size_t n = 0; for( auto &kv : *qtl::store::root.m ){ n += kv.second && kv.second->is_leaf(); } return n; };
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++bad; std::cerr << "§63 FAIL " << what << "\n"; } };
      std::mt19937_64 g(63);
      std::vector<std::string> words;
      for( int i = 0; i < 20000; ++i ){ std::string w; for( int c = 0, n = 4 + (int)(g() % 5); c < n; ++c ){ w += char('a' + g() % 26); } words.push_back(w + std::to_string(i)); }
      auto prefix_query = [&](const std::string &p){ std::string hi = p; ++hi.back(); return qtl::expr(op::logical_and, {qtl::expr(op::greater_equal, {c0, lit(p)}), qtl::expr(op::less, {c0, lit(hi)})}); };
      auto want_of = [&](const std::string &p){ std::string hi = p; ++hi.back(); std::size_t n = 0; for( auto const &w : words ){ n += (w >= p && w < hi); } return n; };
      for( int mode = 0; mode < 2; ++mode ){
        qtl::leaf_seek_range_fraction = mode == 0 ? 16 : 0;
        qtl::test pl; pl.clear();
        for( std::size_t i = 0; i < words.size(); ++i ){ pl[qtl::row()] = qtl::row{lex::scalar(words[i]), lex::scalar((int)i)}; }
        qtl::store::root.m->begin();   // (the leaf is one: nothing has read it yet)
        expect("one leaf before the searches", leaves() == 1);
        unsigned long evaluated = 0, returned = 0;
        for( const char *p : {"ma", "qz", "abc", "x"} ){
          qtl::traversal_stats::reset(); std::size_t n = 0; for( auto r : pl.s[prefix_query(p)] ){ (void)r; ++n; }
          expect("the prefix search returns what the model says", n == want_of(p));
          evaluated += qtl::traversal_stats::leaf_rows_evaluated; returned += n;
          if( mode == 1 ){ break; }                                      // the control: the first search reads it whole and splits it; the rest are not the point
        }
        if( mode == 0 ){
          expect("sought: the rows evaluated equal the rows returned", evaluated == returned);
          expect("sought: no failures, so no splits were learned", leaves() == 1);
        }else{
          expect("control (fraction 0): the leaf is read whole", evaluated >= words.size());
          expect("control (fraction 0): its failures split the lattice", leaves() > 1);
        }
        std::cerr << "§63 fraction " << qtl::leaf_seek_range_fraction << ": " << evaluated << " rows evaluated for " << returned << " returned, " << leaves() << " leaves\n";
      }
      // a small leaf, a run over 1/16 of it: read whole (the run must be a small part of the leaf for the seek)
      qtl::leaf_seek_range_fraction = 16;
      { qtl::test pl; pl.clear(); for( int i = 0; i < 100; ++i ){ pl[qtl::row()] = qtl::row{lex::scalar(std::string(1, char('a' + i % 12)) + std::to_string(i)), lex::scalar(i)}; }
        qtl::traversal_stats::reset(); std::size_t n = 0; for( auto r : pl.s[prefix_query("a")] ){ (void)r; ++n; }   // 9 of the 100 rows start with a (the sorted part holds about 65 of them): 9 * 16 > 65
        expect("a small leaf's run over 1/16 is read whole", n == 9 && qtl::traversal_stats::leaf_rows_evaluated >= 100); }
      qtl::leaf_seek_range_fraction = saved; { qtl::test done; done.clear(); }
      if( bad ){ std::cerr << "§63 FAILED: " << bad << "\n"; std::exit(1); }
      std::cerr << "§63 range seek PASSED\n";
    }

    // §64 store::presplit(target_rows, window): leaves cut at the shortest value within +-window of the median (DESIGN_NOTES 74). 30,000 words in one leaf, cut to leaves of at most 1,000 rows: no leaf is bigger, the
    // lattice passes store::check (routing included), the answers to 60 prefix and point searches equal the model, and the boundaries are SHORTER than those of an exact-median cut (window 0), which is the
    // control: a window that changed nothing would fail the comparison. A prefix search also reads fewer rows in the cut leaves with the window.
    if( dtree_section("64") )
    {
      using qtl::op;
      int bad = 0; const auto saved_fraction = qtl::leaf_seek_range_fraction; qtl::leaf_seek_range_fraction = 0;   // read ranges whole, as the comparison of rows evaluated needs
      auto c0 = qtl::expr(op::column, std::string("0"));
      auto lit = [](const std::string &v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(lex::scalar(v)))); };
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++bad; std::cerr << "§64 FAIL " << what << "\n"; } };
      std::mt19937_64 g(64);
      std::vector<std::string> words;
      for( int i = 0; i < 30000; ++i ){ std::string w; for( int c = 0, n = 3 + (int)(g() % 6); c < n; ++c ){ w += char('a' + g() % 26); } words.push_back(w + std::to_string(i)); }
      auto prefix_query = [&](const std::string &p){ std::string hi = p; ++hi.back(); return qtl::expr(op::logical_and, {qtl::expr(op::greater_equal, {c0, lit(p)}), qtl::expr(op::less, {c0, lit(hi)})}); };
      double mean_bytes[2] = {0, 0}; unsigned long vain[2] = {0, 0};
      std::vector<std::string> prefixes; for( int q = 0; q < 60; ++q ){ prefixes.push_back(words[g() % words.size()].substr(0, 1 + q % 3)); }   // the same searches in both modes
      for( int mode = 0; mode < 2; ++mode ){                                    // 0: window 0.1, 1: window 0 (the exact median gap)
        qtl::test pl; pl.clear();
        for( std::size_t i = 0; i < words.size(); ++i ){ pl[qtl::row()] = qtl::row{lex::scalar(words[i]), lex::scalar((int)i)}; }
        const auto r = qtl::store::presplit(1000, mode == 0 ? 0.1 : 0.0);
        std::size_t biggest = 0, nleaves = 0; for( auto &kv : *qtl::store::root.m ){ if( kv.second && kv.second->is_leaf() ){ ++nleaves; biggest = std::max(biggest, kv.second->leaf().size()); } }
        expect("no leaf is over the target", biggest <= 1000);
        expect("it made splits", r.splits > 10 && nleaves == r.splits + 1);
        const std::string c = qtl::store::check(); if( !c.empty() ){ ++bad; std::cerr << "§64 FAIL check() after presplit: " << c << "\n"; }
        mean_bytes[mode] = r.splits ? (double)r.boundary_bytes / (double)r.splits : 0;
        std::size_t wrong = 0; unsigned long ev = 0;
        for( int q = 0; q < 60; ++q ){
          const std::string &p = prefixes[q];
          std::string hi = p; ++hi.back(); std::size_t want = 0; for( auto const &x : words ){ want += (x >= p && x < hi); }
          qtl::traversal_stats::reset(); std::size_t n = 0; for( auto row : pl.s[prefix_query(p)] ){ (void)row; ++n; }
          ev += qtl::traversal_stats::leaf_rows_evaluated; wrong += n != want;
        }
        vain[mode] = ev;
        expect("the answers equal the model", wrong == 0);
        std::cerr << "§64 window " << (mode == 0 ? "0.1" : "0") << ": " << nleaves << " leaves, mean boundary " << mean_bytes[mode] << " bytes, " << ev << " rows evaluated by 60 prefix searches\n";
      }
      expect("the window gives shorter boundaries than the exact median", mean_bytes[0] < mean_bytes[1] * 0.7);
      expect("and the prefix searches read fewer rows in the leaves they cut", vain[0] < vain[1]);
      qtl::leaf_seek_range_fraction = saved_fraction; { qtl::test done; done.clear(); }
      if( bad ){ std::cerr << "§64 FAILED: " << bad << "\n"; std::exit(1); }
      std::cerr << "§64 presplit PASSED\n";
    }

    // §65 the recorder and replay (qtl/recorder.h, DESIGN_NOTES 75): a run that records its inserts, queries and deletes, then the store is cleared and the log replayed: the same rows come back (count and an order-free
    // checksum), the same vertices are visited and the same leaf rows evaluated, exactly, because the engine is deterministic. Also: nothing is written while the recorder is off; sampling keeps every n-th query and every
    // insert and delete; the "shape" level writes no constant (a known value is absent from the file) and cannot be replayed; an expression round-trips through the text form.
    if( dtree_section("65") )
    {
      using qtl::op;
      int bad = 0; auto expect = [&](const char *what, bool ok){ if( !ok ){ ++bad; std::cerr << "§65 FAIL " << what << "\n"; } };
      const std::string path = (std::filesystem::temp_directory_path() / "dtree_recorder_test.log").string(); std::filesystem::remove(path);
      auto col = [](int i){ return qtl::expr(op::column, std::to_string(i)); };
      auto lit = [](long v){ return qtl::expr(op::lit, qtl::interval(lex::scalar((int)v))); };
      auto between = [&](int c, long a, long b){ return qtl::expr(op::logical_and, {qtl::expr(op::greater_equal, {col(c), lit(a)}), qtl::expr(op::less, {col(c), lit(b)})}); };
      struct outcome{ unsigned long rows = 0, visited = 0, evaluated = 0; unsigned long long checksum = 0; };
      auto run = [&](outcome &o){                                        // the workload: 3000 inserts, 40 queries, 100 deletes, 50 inserts, 20 queries
        qtl::store::root.clear(); qtl::store s; qtl::traversal_stats::reset(); o = outcome();
        auto ask = [&](const qtl::expr &e){ for( auto r : s[e] ){ ++o.rows; unsigned long long h = 1469598103934665603ull; for( auto const &c : r ){ for( unsigned char b : std::string_view(c._this._this) ){ h = (h ^ b) * 1099511628211ull; } } o.checksum += h; } };
        auto rowof = [](long i){ return qtl::row{lex::scalar((int)(i * 7919 % 100003)), lex::scalar((int)(i % 10)), lex::scalar((int)i)}; };
        for( long i = 0; i < 3000; ++i ){ s[std::vector<lex::scalar>{}] = rowof(i); }
        for( int q = 0; q < 40; ++q ){ switch( q % 4 ){ case 0: ask(qtl::expr(op::equal_to, {col(1), lit(q % 10)})); break; case 1: ask(between(0, q * 1000, q * 1000 + 3000)); break;
          case 2: ask(qtl::expr(op::logical_and, {between(0, q * 900, q * 900 + 20000), qtl::expr(op::equal_to, {col(1), lit(q % 7)})})); break; default: ask(qtl::expr(op::equal_to, {col(0), lit((long)(q * 13) * 7919 % 100003)})); } }
        for( long i = 0; i < 3000; i += 30 ){ auto r = rowof(i); s[std::vector<lex::scalar>(r.begin(), r.end())] = nullptr; }
        for( long i = 3000; i < 3050; ++i ){ s[std::vector<lex::scalar>{}] = rowof(i); }
        for( int q = 0; q < 20; ++q ){ ask(between(2, q * 100, q * 100 + 400)); }
        o.visited = qtl::traversal_stats::vertices_visited; o.evaluated = qtl::traversal_stats::leaf_rows_evaluated;
      };
      auto count_kinds = [&](const std::string &p, unsigned long &q, unsigned long &i, unsigned long &d, unsigned long &u){ q = i = d = u = 0; std::ifstream in(p); std::string ln; while( std::getline(in, ln) ){ auto a = ln.find('\t'); if( a == std::string::npos ){ continue; } const char k = ln[a + 1]; q += k == 'Q'; i += k == 'I'; d += k == 'D'; u += k == 'U'; } };
      outcome plain, rec; unsigned long q, i, d, u;
      run(plain);                                                             // recorder off (the default): no file
      expect("nothing is written while the recorder is off", !std::filesystem::exists(path));
      expect("the workload did something", plain.rows > 1000 && plain.evaluated > 0);
      expect("the recorder starts", qtl::recorder::start(path));
      run(rec); qtl::recorder::stop();
      expect("recording changes no answer and no counter", rec.rows == plain.rows && rec.checksum == plain.checksum && rec.visited == plain.visited && rec.evaluated == plain.evaluated);
      count_kinds(path, q, i, d, u);
      expect("every operation is in the log", q == 60 && i == 3050 && d == 100 && u == 0);
      qtl::store::root.clear();
      const auto r = qtl::store::replay(path);
      expect("the replay runs every operation", r.queries == 60 && r.inserts == 3050 && r.deletes == 100 && r.unreplayable == 0);
      expect("the replay returns the same rows", r.rows == plain.rows && r.checksum == plain.checksum);
      expect("and costs exactly the same", r.visited == plain.visited && r.evaluated == plain.evaluated);
      // sampling: one query in 3, every insert and delete
      expect("sampling starts", qtl::recorder::start(path, "full", 3)); run(rec); qtl::recorder::stop(); count_kinds(path, q, i, d, u);
      expect("one query in three, all inserts and deletes", q == 20 && i == 3050 && d == 100);
      // the shape level: no constant, no replay
      expect("shape starts", qtl::recorder::start(path, "shape")); run(rec); qtl::recorder::stop();
      { std::ifstream in(path); std::stringstream all; all << in.rdbuf(); const std::string text = all.str(); const std::string known = qtl::recorder::hex(std::string_view(lex::scalar((int)(7919 % 100003))._this._this));
        expect("the shape level writes no constant", text.find(known) == std::string::npos && text.find("=_") != std::string::npos); }
      qtl::store::root.clear(); const auto rs = qtl::store::replay(path);
      expect("a shape log cannot be replayed", rs.unreplayable > 0 && rs.queries == 0 && rs.inserts == 0);
      std::filesystem::remove(path); qtl::store::root.clear();
      if( bad ){ std::cerr << "§65 FAILED: " << bad << "\n"; std::exit(1); }
      std::cerr << "§65 recorder and replay PASSED (60 queries, 3050 inserts, 100 deletes replayed to the same rows, visits and evaluations)\n";
    }

    // §66 presplit on a NUMERIC column and on a column that mixes numbers, strings, junk bytes and the overflow codes (asked 2027-01-01: could split points on values that are not valid numbers cause errors?). The shortest
    // separator between two numbers is a canonical number, but between a number and a string, or two strings, it is a byte string that need not be a number at all; an affine hint, range arithmetic or a function over a
    // leaf's range reads the leaf's boundaries as numbers. Every answer is compared with the row-by-row evaluation, after presplit at three windows, for comparisons, arithmetic (+ - * over the column) and the rounding
    // functions, alone and nested; the boundaries that are not canonical numbers are COUNTED, so the test shows the case it is about happened.
    if( dtree_section("66") )
    {
      using qtl::op;
      int bad = 0;
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++bad; std::cerr << "§66 FAIL " << what << "\n"; } };
      auto c0 = qtl::expr(op::column, std::string("0"));
      auto lit = [](double v){ return qtl::expr(qtl::operation(op::lit, qtl::interval(v))); };
      auto bin = [](op o, const qtl::expr &a, const qtl::expr &b){ return qtl::expr(o, {a, b}); };
      auto fn  = [](const char *n, const qtl::expr &a){ return qtl::expr(qtl::operation(op::function, std::string(n)), {a}); };
      auto adm = [](const qtl::expr &e, const qtl::row &r){
        std::vector<qtl::interval> ivv; for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
        return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(e).admits(qtl::intvec<lex::scalar>(ivv)); };
      std::vector<qtl::expr> preds; std::vector<bool> arith;   // arith: the predicate does arithmetic on the column, which is defined on PLAIN numbers only (lex::is_plain_number, §45f): rows whose column is not a plain number are left out of both sides
      auto add = [&](const qtl::expr &e, bool a){ preds.push_back(e); arith.push_back(a); };
      for( double k : {-1000.0,-3.0,0.0,0.5,2.0,17.0,100.0,12345.0,1e9} ){
        for( op o : {op::less, op::greater_equal, op::equal_to} ){
          add(bin(o, c0, lit(k)), false);
          add(bin(o, bin(op::plus, bin(op::multiplies, c0, lit(2.0)), lit(1.0)), lit(k)), true);     // 2x+1
          add(bin(o, bin(op::minus, c0, lit(3.0)), lit(k)), true);                                  // x-3
          add(bin(o, bin(op::multiplies, c0, lit(-0.5)), lit(k)), true);                            // -x/2
          for( const char *f : {"FLOOR","CEIL","ROUND","TRUNC","ABS"} ){ add(bin(o, fn(f, c0), lit(k)), false); }
          add(bin(o, fn("FLOOR", bin(op::plus, bin(op::multiplies, c0, lit(3.0)), lit(1.0))), lit(k)), true);   // a call over arithmetic
        }
      }
      add(bin(op::logical_and, bin(op::greater, c0, lit(-5.0)), bin(op::less, bin(op::multiplies, c0, lit(2.0)), lit(90.0))), true);
      add(bin(op::logical_or, bin(op::less, fn("ABS", c0), lit(1.0)), bin(op::greater, c0, lit(1e6))), false);
      add(fn("IS_VALID_NUMBER", c0), false);                                                                            // the predicate itself, through the store (never range-exact: read leaf by leaf)
      add(qtl::expr(op::logical_not, {fn("IS_VALID_NUMBER", c0)}), false);
      add(bin(op::logical_and, fn("IS_VALID_NUMBER", c0), bin(op::greater_equal, bin(op::plus, bin(op::multiplies, c0, lit(2.0)), lit(1.0)), lit(17.0))), true);    // numbers only, then arithmetic
      add(bin(op::logical_and, qtl::expr(op::logical_not, {fn("IS_VALID_NUMBER", c0)}), bin(op::less, c0, lit(0.0))), false);                                       // the strings below zero
      unsigned long mismatch_plain = 0, mismatch_unfiltered = 0, unknown_returned = 0, absorbed_rows = 0, mismatch_by_window[4] = {0, 0, 0, 0};
      std::mt19937_64 g(66);   // reseeded per mode and window below, so a run of one window sees the data the full run gives it
      const std::vector<std::string> junk{"a","abc","zz","~","","\x01x","\x81","\x82\x01","\xff","\xfe\xfe","\x03\xad\xfe\xfe\xfc\xff","\x7f","\x90","\x91\x90"};
      unsigned long boundaries = 0, odd_boundaries = 0, checked = 0, wanted = 0;
      const char *only_mode = std::getenv("S66_MODE");   // debugging: run one mode only
      const bool full66 = std::getenv("S66_FULL") != nullptr;   // the QA size: 3000 rows, two passes, every window (about 10 minutes); the default is a twelfth of that
      for( int mode = 0; mode < 3; ++mode ){      // 0 numbers only, 1 numbers + strings + junk bytes, 2 numbers + the overflow codes
        if( only_mode && std::atoi(only_mode) != mode ){ continue; }
        for( double window : {-1.0, 0.0, 0.1, 0.25} ){
          if( !full66 && window != -1.0 && window != 0.1 ){ continue; }
          if( std::getenv("S66_WINDOW") && std::atof(std::getenv("S66_WINDOW")) != window ){ continue; }   // debugging: one window only   // -1: no presplit at all (the control: the leaves the queries' own failures teach)
          qtl::test pl; pl.clear();
          g.seed(66 + 100 * (uint64_t)mode + (window < 0 ? 0 : window == 0 ? 1 : window < 0.2 ? 2 : 3));
          std::vector<qtl::row> rows;
          for( int i = 0, n66 = full66 ? 3000 : (mode == 1 ? 1100 : 500); i < n66; ++i ){
            lex::scalar v;
            const int kind = (int)(g() % 10);
            if( mode == 1 && kind < 4 ){ v = lex::scalar(junk[g() % junk.size()] + (kind & 1 ? std::to_string(g() % 50) : std::string())); }
            else if( mode == 2 && kind == 0 ){ v = lex::scalar(lex::number((g() & 1) ? std::numeric_limits<double>::infinity() : -std::numeric_limits<double>::infinity())); }
            else if( kind < 5 ){ v = lex::scalar(lex::number((double)((int)(g() % 400) - 200) / 8.0)); }                     // k/8: short
            else if( kind < 8 ){ v = lex::scalar(lex::number(std::pow(10.0, (double)((int)(g() % 40) - 20) / 2.0) * (g() & 1 ? 1 : -1))); }   // wide exponents
            else{ v = lex::scalar(lex::number((double)(g() % 100000) / 7.0)); }                                              // long decimals
            rows.push_back(qtl::row{v, lex::scalar((int)i)});
          }
          for( auto const &r : rows ){ pl[qtl::row()] = r; }
          const auto res = window < 0 ? qtl::store::presplit_result{} : qtl::store::presplit(150, window);
          if( window >= 0 ){ expect("presplit made splits", res.splits > 3); }
          const std::string c = qtl::store::check(); if( !c.empty() ){ ++bad; std::cerr << "§66 FAIL check() after presplit: " << c << "\n"; }
          std::set<std::string> seen;
          for( auto &kv : *qtl::store::root.m ){
            if( kv.first.empty() ){ continue; }
            for( const auto &bnd : {kv.first[0].l().value(), kv.first[0].u().value()} ){
              const std::string b = std::string(bnd);
              if( b.empty() || !seen.insert(b).second ){ continue; }
              ++boundaries; if( !lex::is_canonical_number(lex::number(lex::string(b))) ){ ++odd_boundaries; }
            }
          }
          for( int pass = 0; pass < (full66 ? 2 : 1); ++pass ){
            for( std::size_t pi = 0; pi < preds.size(); ++pi ){
              if( !full66 && pi % 4 != 0 && pi + 4 < preds.size() ){ continue; }   // the default size checks every fourth predicate and the last four (IS_VALID_NUMBER)
              const auto &e = preds[pi];
              // What must hold. A PLAIN number row is answered exactly (the store returns it if and only if row evaluation says true). A row that is not a plain number (a string, or a number with more digits than
              // a double) is the range between its neighbours (interval.h tamed): the store must return every such row that row evaluation says is true and none it says is false; where row evaluation says
              // unknown (an exact threshold met by a rounded range) the store may go either way, and a row between its neighbours that all satisfy the predicate is then rightly returned.
              std::set<qtl::row> want_t, want_f, got;
              for( auto r : pl.s[std::vector<lex::scalar>{}] ){ const auto vd = adm(e, r); if( vd == qtl::kleen::T ){ want_t.insert(r); }else if( vd == qtl::kleen::F ){ want_f.insert(r); } }
              for( auto r : pl.s[e] ){ got.insert(r); }
              auto plain = [&](const qtl::row &r){ return lex::is_plain_number((lex::number)(*r.begin())); };
              ++checked; wanted += want_t.size();
              std::size_t lost = 0, extra_plain = 0, extra_false = 0;
              // Absorption (older than this section, and about plain numbers): 15-digit arithmetic makes x - 3 equal -3 for a tiny x, which the store's seek, working from the exact inverse (col == 0), cannot find. Plain
              // numbers under 1e-12 in magnitude (not zero) are left out of the arithmetic predicates and counted.
              auto absorbed = [&](const qtl::row &r){ if( !arith[pi] || !plain(r) ){ return false; } const double d = std::fabs((double)(lex::number)(*r.begin())); return d != 0 && d < 1e-12; };
              for( auto const &r : want_t ){ if( !got.count(r) ){ if( absorbed(r) ){ ++absorbed_rows; }else{ ++lost; } } }
              for( auto const &r : got ){ if( plain(r) ? !want_t.count(r) : want_f.count(r) != 0 ){ if( plain(r) ){ ++extra_plain; }else{ ++extra_false; } } }
              if( lost || extra_plain || extra_false ){ ++mismatch_plain; ++mismatch_by_window[window < 0 ? 0 : window == 0 ? 1 : window < 0.2 ? 2 : 3]; ++bad;
                if( mismatch_plain <= 4 && lost ){ int shown = 0; std::set<std::string> seen_lost; for( auto const &r : want_t ){ if( !got.count(r) && seen_lost.insert(std::string(std::string_view(((lex::number)(*r.begin())).raw()._this))).second && shown++ < 8 ){
                    std::vector<qtl::interval> ivv; for( const auto &c : r ){ ivv.push_back(qtl::interval(c)); }
                    std::string hx; for( unsigned char ch : std::string(std::string_view(((lex::number)(*r.begin())).raw()._this)) ){ char b2[8]; std::snprintf(b2, sizeof b2, "%02x", ch); hx += b2; }
                    std::ostringstream os; os << "§66   LOST row col0 bytes " << hx << " (plain " << lex::is_plain_number((lex::number)(*r.begin())) << ", canonical " << lex::is_canonical_number((lex::number)(*r.begin())) << "); row evaluation: " << e.eval({}, qtl::intvec<lex::scalar>(ivv));
                    std::cerr << os.str() << "\n"; } } }
                if( bad < 8 ){ std::cerr << "§66 FAIL mode " << mode << " window " << window << " pass " << pass << " " << e.stringify() << ": " << lost << " true rows lost, " << extra_plain << " plain rows returned that are not true, " << extra_false << " other rows returned that are false\n"; } }
              else{ for( auto const &r : got ){ if( !plain(r) && !want_t.count(r) ){ ++unknown_returned; } } }
            }
          }
        }
      }
      expect("the case happened: some boundary is not a canonical number", odd_boundaries > 0);
      std::cerr << "§66 predicate runs that break the invariant: " << mismatch_plain << " (" << unknown_returned << " returns of a non-number row that row evaluation leaves unknown, at exact thresholds, were accepted; " << absorbed_rows << " losses of a tiny plain number absorbed by 15-digit arithmetic were set aside); by window (none, 0, 0.1, 0.25): " << mismatch_by_window[0] << " " << mismatch_by_window[1] << " " << mismatch_by_window[2] << " " << mismatch_by_window[3] << "\n";
      { qtl::test done; done.clear(); }
      if( bad ){ std::cerr << "§66 FAILED: " << bad << "\n"; std::exit(1); }
      std::cerr << "§66 presplit on numeric and mixed columns PASSED (" << checked << " predicate runs, " << wanted << " rows wanted; " << boundaries << " distinct boundaries, " << odd_boundaries << " of them not canonical numbers)\n";
    }

    if( dtree_section("60") )
    {
      using namespace qtl;
      int f60 = 0;
      auto expect = [&](const char *what, bool ok){ if( !ok ){ ++f60; std::cerr << "§60 FAIL " << what << "\n"; } };
      auto col = [](int i){ return expr(op::column, std::to_string(i)); };
      auto lit = [](int v){ return expr(op::lit, interval(lex::scalar(v))); };
      store s; store::root.clear();
      std::mt19937_64 rng(60);
      std::vector<std::vector<int>> model;
      auto add = [&](int n){ for( int i=0;i<n;++i ){ std::vector<int> v{(int)(rng()%500), (int)(rng()%20), (int)model.size()}; model.push_back(v);
        s[std::vector<lex::scalar>{}] = row{lex::scalar(v[0]), lex::scalar(v[1]), lex::scalar(v[2])}; } };
      auto answers = [&](const expr &e){ std::set<std::vector<int>> got; for( auto r : s[e] ){ std::vector<int> v; for( auto &c : r ){ v.push_back((int)(double)c); } got.insert(v); } return got; };
      auto merge_all = [&](){ for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() ){ kv.second->leaf().merge(); } } };
      add(3000); merge_all();
      const std::vector<std::pair<int,int>> ranges{{0,100},{150,160},{400,500},{250,251},{0,500},{30,470}};
      bool right = true; int pass = 0;
      for( ; pass<4; ++pass ){
        for( auto [a,b] : ranges ){
          std::set<std::vector<int>> want; for( auto &v : model ){ if( v[0] >= a && v[0] < b ){ want.insert(v); } }
          right = right && (answers(col(0) >= lit(a) && col(0) < lit(b)) == want);
          std::set<std::vector<int>> want2; for( auto &v : model ){ if( v[0] >= a && v[0] < b && v[1] == 7 ){ want2.insert(v); } }
          right = right && (answers(col(0) >= lit(a) && col(0) < lit(b) && col(1) == lit(7)) == want2);
        }
        if( pass == 1 ){                                                      // deletes, then inserts that make a tail
          std::vector<row> victims; for( size_t i=0;i<model.size();i+=7 ){ victims.push_back(row{lex::scalar(model[i][0]), lex::scalar(model[i][1]), lex::scalar(model[i][2])}); }
          store::erase_rows(victims);
          std::vector<std::vector<int>> keep; for( size_t i=0;i<model.size();++i ){ if( i%7 ){ keep.push_back(model[i]); } } model = keep;
          add(200);
        }
        if( pass == 2 ){ merge_all(); }
      }
      expect("answers equal a plain scan over four passes with deletes and inserts", right);
      std::size_t leaves = 0, sorted_leaves = 0;
      for( auto &kv : *store::root.m ){ if( kv.second && kv.second->is_leaf() && kv.second->leaf().size() ){ ++leaves; if( kv.second->leaf().sorted_rows() > 0 ){ ++sorted_leaves; } } }
      expect("the index was split", leaves > 4);
      expect("leaves with a sorted part exist after the splits", sorted_leaves > 0);
      std::cerr << "§60 " << leaves << " leaves, " << sorted_leaves << " with a sorted part\n";
      assert(f60 == 0);
      std::cerr << "§60 splitting sorted leaves PASSED\n";
    }

    exit(0);
  }
#endif

#if 0
  std::cerr << &pl << "\n";
  std::cerr << __LINE__ << '\n';
  auto l = pl[{ "12"_s }];
  auto b = l.begin();
  //  assert(b.it().r());
  // auto e = l.end();
  // std::cerr << (b != e) << '\n';
  for( auto x : pl[{ "12"_s }] ){ 
    //    std::cerr << x.first << ":" << x.second  << "\n";
    std::cerr << x << "\n";
  }
#endif

  std::vector<std::string>ops={"<","<=","=",">=",">","!="};
  std::deque<long>pos={0,0,0};
  while( !std::cin.eof() ){
    auto r=rndrow();
    TRACE( std::cerr << "r=" << r << '\n'; )
      if( r.size()>1 && !uniq.count(r) ){
	  int n=1+(rnd(0,rnd(0,std::max(r.size(),(size_t)2)-2)));
          auto k=qtl::row(r.begin(),r.begin()+n);
          auto v=qtl::row(r.begin()+n,r.end());
          std::cerr << '[' << k <<  "]=" <<  v << '\n';
	  pl[k]=v;      
	  uniq.insert(r);
    }else if( pl.m.base.size() ){
	int o=rnd(0,ops.size()+1);
	int m=rnd(0,pl.m.base.size()-1);
        r=pl.m.base[m];
        TRACE( std::cerr << "m[" << m << "]==" << r << '\n'; )
	if( o>ops.size() ){
	    TRACE( std::cerr << '[' << r <<  "]=nullptr" << '\n'; )
	     //pl[r]=nullptr;      
	    //if( rnd(0,log(pl.m.base.size())) > r.size() ){
	    // int n=rnd(0,r.size()-1); 
	    //  NOTRACE( std::cerr << '[' << "col."<<n << "=" << r[n] <<  "]=nullptr" << '\n'; )
	    //}
	}else if( o==ops.size() ){
	    int n=rnd(1,r.size()-1); 
	    while( ((r[n]=rndstring(n)), uniq.count(r)) ){}
	    //n=1+(rnd(0,rnd(0,std::max(r.size(),(size_t)2)-2)));
          auto k=qtl::row(r.begin(),r.begin()+n);
          auto v=qtl::row(r.begin()+n,r.end());
          std::cerr << '[' << k <<  "]=" <<  v << '\n';
	  pl[k]=v;      
	  uniq.insert(r);
	}else{
    	    int n=rnd(0,r.size()-1); 
            auto k=qtl::row(r.begin(),r.begin()+(n>1?rnd(0,n-1):0));
	    //int o=rnd(0,ops.size()-1);
	    auto op=ops[o];

    	    std::cerr << "pl[" << k << "][ " << "col."<<n << op << r[n] <<  " ]" << '\n';

	    std::ostringstream s;
            s<<n;
	    qtl::expr col=qtl::expr(qtl::op::column,s.str());
	    qtl::expr val=qtl::expr(qtl::op::lit,qtl::interval(r[n]));

	    NOTRACE( std::cerr << col.stringify() << op << val.stringify() << "\n"; )
	      qtl::op cmp=std::vector<qtl::op>{qtl::op::less,qtl::op::less_equal,qtl::op::equal_to,qtl::op::greater_equal,qtl::op::greater,qtl::op::not_equal_to}[o];

	    qtl::expr e(cmp,{col,val});
	    NOTRACE( std::cerr << e.stringify() << "\n"; )
	    NOTRACE( pl.write(); )
	    for( auto r:pl[k][ e ] ){
		std::cerr << r << "\n";
            }
	}
    }
    TRACE( std::cerr << "m.size()=" << pl.m.base.size() << '\n'; )
      if( pl.m.base.size()==10 ){
	;TRACE( std::cerr << "debughook\n"; );
      }
      NOTRACE(  pl.s.write(); )
      if( rnd(1.0/sqrt(1.0+pl.m.base.size())) ){
	qtl::store::root.save("s.tmp");
	qtl::store::root.get("s.tmp");
      }

    pos.pop_front();
    pos.push_back(rnd.tellg());
    static auto p2=[](long n){ return n & -n; };
    static auto m2=[](long n){ return p2(n)-1; };
    static auto next_power_2=[](long n){
      n -= 1;
      n |= n>>1;
      n |= n>>2;
      n |= n>>4;
      n |= n>>8;
      return n+1;
    };

    long m=m2(pos[0])|m2(pos[1])|3;
    long s=next_power_2(pos.back()&m)+(pos.back()&~m);

    TRACE( qtl::cout << pos << "->" << s << "=" << std::oct << s << std::dec << '\n'; )

    TRACE( qtl::cout << m2(pos[0]) << "|" << m2(pos[1]) << "|3 = " << m << '\n'; )
    TRACE( qtl::cout << "np2(" << (pos.back()&m) << ")+" << (pos.back()&~m) << "\n"; )
    rnd.seekg(s);
    pos.back()=s;
  }
//  TRACE( pl.s.write(); )
//  qtl::store::root.save("s.");
TRACE( std::cerr << "root:" << qtl::store::root << "\n"; );
#if 0
TRACE( std::cerr << "confluence:" << qtl::store::confluence << "\n"; ); // 
/*
./qtl/store.h:3338:35: error: use of overloaded operator '<<' is ambiguous (with operand types 'basic_ostream<char, std::__1::char_traits<char> >' and 'std::map<path, std::optional<std::vector<splits> > >')
./qtl/out.h:602:23: note: candidate function [with T = std::__1::map<qtl::store::path, std::__1::optional<std::__1::vector<qtl::store::splits, std::__1::allocator<qtl::store::splits> > >, std::__1::less<qtl::store::path>, std::__1::allocator<std::__1::pair<const qtl::store::path, std::__1::optional<std::__1::vector<qtl::store::splits, std::__1::allocator<qtl::store::splits> > > > > >, $1 = void, $2 = std::__1::__map_iterator<std::__1::__tree_iterator<std::__1::__value_type<qtl::store::path, std::__1::optional<std::__1::vector<qtl::store::splits, std::__1::allocator<qtl::store::splits> > > >, std::__1::__tree_node<std::__1::__value_type<qtl::store::path, std::__1::optional<std::__1::vector<qtl::store::splits, std::__1::allocator<qtl::store::splits> > > >, void *> *, long> >]
static  std::ostream& operator<<(std::ostream& os, const T& obj)
                      ^
./qtl/store.h:647:26: note: candidate function [with T = std::__1::map<qtl::store::path, std::__1::optional<std::__1::vector<qtl::store::splits, std::__1::allocator<qtl::store::splits> > >, std::__1::less<qtl::store::path>, std::__1::allocator<std::__1::pair<const qtl::store::path, std::__1::optional<std::__1::vector<qtl::store::splits, std::__1::allocator<qtl::store::splits> > > > > >, $1 = void, $2 = std::__1::__map_iterator<std::__1::__tree_iterator<std::__1::__value_type<qtl::store::path, std::__1::optional<std::__1::vector<qtl::store::splits, std::__1::allocator<qtl::store::splits> > > >, std::__1::__tree_node<std::__1::__value_type<qtl::store::path, std::__1::optional<std::__1::vector<qtl::store::splits, std::__1::allocator<qtl::store::splits> > > >, void *> *, long> >]
    friend std::ostream &operator<<(std::ostream &os, const T &obj)

*/
#else
  qtl::store::dumpconfluence();
#endif

//qtl::store::operator<<(std::cerr << "confluence:", qtl::store::dumpconfluence());
//qtl::operator<<(std::cerr << "confluence:", qtl::store::dumpconfluence());
#if 0
operator<<(std::cerr << "confluence:", qtl::store::dumpconfluence());
/*
./qtl/store.h:3342:1: error: no matching function for call to 'operator<<
 */

#endif
    TRACE( qtl::store::dumpsharedmap(); )    

//  std::cerr << "done\n";
operator<<(std::cerr, "done\n");
}
#endif
#endif
