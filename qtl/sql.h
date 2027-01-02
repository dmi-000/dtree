#include "expr.h"
#include "store.h"
#include "lint.h"
#define BOOST_NSPIRIT_X3_DEBUG
#include <boost/spirit/home/x3.hpp>
#include <boost/spirit/home/x3/binary/binary.hpp>
#include <boost/spirit/home/x3/directive/repeat.hpp>
#include <boost/spirit/include/support_utree.hpp>
#if 1
// https://stackoverflow.com/questions/18158376/getting-boostspiritqi-to-use-stl-containers
#include <boost/fusion/adapted/std_tuple.hpp>
#include <boost/fusion/include/std_tuple.hpp>
#include <boost/fusion/adapted/std_pair.hpp>
#include <boost/fusion/include/std_pair.hpp>
#include <boost/fusion/adapted/boost_tuple.hpp>
#include <boost/fusion/include/boost_tuple.hpp>
#endif
#include <boost/range/adaptor/reversed.hpp>
#include <boost/optional/optional_io.hpp>

namespace qtl{
  namespace x3 = boost::spirit::x3;
  using x3::int_;
  using x3::long_;
  using x3::char_;
  using x3::lit;
  using x3::double_;
  using x3::bin;
  using x3::hex;
  using x3::oct;
  using x3::raw;
  using x3::lexeme;
  using x3::attr;
  using x3::omit;
  using x3::repeat;
  using x3::string;
  using x3::alpha;
  using x3::alnum;
  using x3::no_case;

  using boost::fusion::at_c;


#if 0
inline static std::map<std::string,expr> dictionary={
                                              {"col0",expr(op::column,"0"s)},
                                              {"col1",expr(op::column,"1"s)},
    					      {"col2",expr(op::column,"2"s)},
					      {"col3",expr(op::column,"3"s)},
					      {"col4",expr(op::column,"4"s)},
					      {"col5",expr(op::column,"5"s)},
					      {"col6",expr(op::column,"6"s)},
					      {"col7",expr(op::column,"7"s)},
					      {"col8",expr(op::column,"8"s)},
					      {"col9",expr(op::column,"9"s)},
};
#endif
using  namespace qtl::literals;
  inline static std::map<std::string,std::map<std::string,qtl::interval>> valtab{
    {"",
     {
     {"TRUE",qtl::interval(kleen::T)},
     {"FALSE",qtl::interval(kleen::F)},
     {"MAYBE",qtl::interval(kleen::U)},
     }
    },
  };
  inline static std::map<std::string,std::map<std::string,expr>> symtab={
  {"",
   {
         {"col0",0_column},
         {"col1",1_column},
         {"col2",2_column},
         {"col3",3_column},
         {"col4",4_column},
         {"col5",5_column},
         {"col6",6_column},
         {"col7",7_column},
         {"col8",8_column},
         {"col9",9_column},
   }
  },
 };
 inline static std::string sep(".");
  
#define as_string( p ) 	( x3::rule<struct as_string, std::string>{}= ( raw[ p ] [ to_string ] ) )
//#define copy_expr( p ) 	( x3::rule<struct _, qtl::expr>{}= ( p [ copy_attr ] ) )
#define copy_expr( p ) 	( p [ copy_attr ] )
#define TYPENAME(t) boost::core::demangle(std::string(typeid(t).name()).c_str())

 // The names a statement on table `t` can see: the table's own, then global
 // ones. Within a namespace an alias comes before a variable of the same name;
 // a variable appears as a literal, so bind() resolves both.
 static inline std::map<std::string,expr> names_for(const std::string &t){
   std::map<std::string,expr> names;
   for( const std::string &ns : {t, std::string()} ){
     if( auto a=symtab.find(ns); a!=symtab.end() ){
       names.insert(a->second.begin(), a->second.end()); // keeps the earlier entry
     }
     if( auto v=valtab.find(ns); v!=valtab.end() ){
       for( auto const &x : v->second ){
         names.emplace(x.first, qtl::expr(qtl::operation(op::lit, x.second)));
       }
     }
   }
   return names;
 }

 static auto const assignment_rule=x3::rule<struct assignment, std::pair<std::string,qtl::expr>>{}=
    (name_rule >> lit("=") >> expr_rule)
  [ ([](auto& ctx){
	 NOTRACE( std::cerr << "assignment_rule " << __LINE__ << "\n"; )
	 NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	 _val(ctx).first  = at_c<0>( _attr(ctx) );
	 _val(ctx).second = at_c<1>( _attr(ctx) );
      })]
;
static auto const assignment_list=
  ( assignment_rule % ',') 
  [ ([](auto& ctx){
#if 0
	 TRACE( std::cerr << "assignment_list " << __LINE__ << "\n"; )
	 TRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 TRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )

         TRACE( qtl::cerr << valtab << '\n'; )

	 for( auto x:_attr(ctx) ){
	   std::cerr << "{" << x.first << ", (" << x.second << " = " << x.second.bind(dict).eval(valtab) << ") }" << '\n';
	   valtab[x.first]=x.second.bind(dict).eval(valtab);
         }
         TRACE( qtl::cerr << valtab << '\n'; )
#else
	   _val(ctx) = _attr(ctx);
#endif
      })]
  ;
 static auto const set_clause=
   (
   (no_case[lit("SET")] > assignment_list )
   >> -( no_case[lit("INTO")|lit("USING")|lit("FROM")|lit("NAMESPACE")] > name_rule)
    )
     [ ([](auto& ctx){
	 NOTRACE( std::cerr << "set_clause " << __LINE__ << "\n"; )
	 NOTRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	   std::string prefix="";
	 NOTRACE( std::cerr << "type(at_c<0>( _attr(ctx) )) " << qtl::type_name< decltype( at_c<0>( _attr(ctx) ) )>()  << "\n"; )
   	 NOTRACE( std::cerr << "type(at_c<1>( _attr(ctx) )) " << qtl::type_name< decltype( at_c<1>( _attr(ctx) ) )>()  << "\n"; )
	 NOTRACE( std::cerr << "at_c<1>( _attr(ctx) ) " << at_c<1>( _attr(ctx) )  << "\n"; )
	 NOTRACE( std::cerr << "type(*at_c<1>( _attr(ctx) )) " << qtl::type_name< decltype( *at_c<1>( _attr(ctx) ) )>()  << "\n"; )
	   //NOTRACE( std::cerr << "type( (*at_c<1>( _attr(ctx) )).identifier " << qtl::type_name< decltype( (*at_c<1>( _attr(ctx) )).identifier )>()  << "\n"; )
	   //NOTRACE( std::cerr << "(*at_c<1>( _attr(ctx) )).identifier;" << (*at_c<1>( _attr(ctx) )).identifier << "\n"; )
	   //NOTRACE( std::cerr << "*(*at_c<1>( _attr(ctx) )).identifier;" << *(*at_c<1>( _attr(ctx) )).identifier << "\n"; )
         NOTRACE( qtl::cerr << valtab << '\n'; )
	   std::cout << "SET "; 
         if(  at_c<1>( _attr(ctx) ) ){
	   prefix = *at_c<1>( _attr(ctx) );
	    std::cout << "USING " << prefix<< "\n";
	 }
	 for( auto x:at_c<0>(_attr(ctx)) ){
           qtl::cout << x.first << " = " << x.second.stringify() << "\n";;
	   auto v=x.second.bind(names_for(prefix)).eval();
	   valtab[prefix][x.first]=v;
	   if( prefix.empty() && x.first=="LINT" ){ qtl::lint::enabled = ((qtl::kleen)(v != qtl::interval(0.0)) == qtl::kleen::T); }   // SET LINT = 1 turns the lint on
	   if( !prefix.empty() ){
	     valtab[""][prefix + sep + x.first]=v;
	   }else if( auto f=x.first.find(sep); f>0 && f < x.first.size()-sep.size() ){
	     valtab[x.first.substr(0,f)][x.first.substr(f+sep.size())]=v;
           }
         }
         TRACE( qtl::cerr << valtab << '\n'; )
	   })]

;
#if 0
static auto const alias_list=
  ( assignment_rule % ',') 
#if 0
  [ ([](auto& ctx){
	 NOTRACE( std::cerr << "alias_list " << __LINE__ << "\n"; )
	 NOTRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
         TRACE( qtl::cerr << "aliases=" << dictionary << '\n'; )
	 for( auto x:_attr(ctx) ){
	   std::cerr << "{" << x.first << " = " << x.second << "}" << '\n';
	   dictionary[x.first]=x.second;
         }
         TRACE( qtl::cerr << "aliases=" << dictionary << '\n'; )
      })]
#endif
  ;
#endif
 static auto const alias_clause=
     (
     (no_case[lit("ALIAS")] > assignment_list )
     >> -( no_case[lit("INTO")|lit("USING")|lit("FROM")|lit("NAMESPACE")] > name_rule)
     )
     [ ([](auto& ctx){
	 NOTRACE( std::cerr << "alias_clause " << __LINE__ << "\n"; )
         NOTRACE( qtl::cerr << "aliases=" << symtab << '\n'; )
	 NOTRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	   std::string prefix="";
	 NOTRACE( std::cerr << "type(at_c<0>( _attr(ctx) )) " << qtl::type_name< decltype( at_c<0>( _attr(ctx) ) )>()  << "\n"; )
   	 NOTRACE( std::cerr << "type(at_c<1>( _attr(ctx) )) " << qtl::type_name< decltype( at_c<1>( _attr(ctx) ) )>()  << "\n"; )
	 NOTRACE( std::cerr << "at_c<1>( _attr(ctx) ) " << at_c<1>( _attr(ctx) )  << "\n"; )
	 NOTRACE( std::cerr << "type(*at_c<1>( _attr(ctx) )) " << qtl::type_name< decltype( *at_c<1>( _attr(ctx) ) )>()  << "\n"; )
	   //NOTRACE( std::cerr << "type( (*at_c<1>( _attr(ctx) )).identifier " << qtl::type_name< decltype( (*at_c<1>( _attr(ctx) )).identifier )>()  << "\n"; )
	   //NOTRACE( std::cerr << "(*at_c<1>( _attr(ctx) )).identifier;" << (*at_c<1>( _attr(ctx) )).identifier << "\n"; )
	 NOTRACE( std::cerr << "*(*at_c<1>( _attr(ctx) )).identifier;" << *(*at_c<1>( _attr(ctx) )).identifier << "\n"; )
	 std::cout << "ALIAS ";
         if(  at_c<1>( _attr(ctx) ) ){
	   prefix=*at_c<1>( _attr(ctx) );
	   std::cout << "USING " << prefix << '\n';
	 }
	 for( auto x:at_c<0>(_attr(ctx)) ){
	   std::cout << x.first << " = "  << x.second.stringify() << "\n";
	   qtl::expr bound=x.second.bind(names_for(prefix));
	   symtab[prefix][x.first]=bound;
	   if( !prefix.empty() ){
	     symtab[""][prefix + sep + x.first]=bound;
	   }else if( auto f=x.first.find(sep); f>0 && f < x.first.size()-sep.size() ){
	     symtab[x.first.substr(0,f)][x.first.substr(f+sep.size())]=bound;
           }
         }
	 TRACE( qtl::cerr << "aliases=" << symtab << '\n'; )
   })]
	;

static inline std::map<std::string,bool> is_numeric={
	{"double"s,true},
	{"varchare"s,false},
};

static auto const create_table_clause=
  (
    no_case[ lit("CREATE") > lit ("TABLE") ]
    >
    name_rule
    >
   '('
    >
    (
	(
	  name_rule
	  >>
	  name_rule
	  >>
	  *expr_rule
	)
	%
        ','
    )
    >
    ')' 
  )
  [ ([](auto& ctx){
       	 NOTRACE( std::cerr << "create_clause" << __LINE__ << "\n"; )
	 NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
         NOTRACE( std::cout << "type(at_c<0>): " << qtl::type_name<decltype( at_c<0>( _attr(ctx) ) )>() << '\n'; );
         NOTRACE( std::cout << "type(at_c<1>): " << qtl::type_name<decltype( at_c<1>( _attr(ctx) ) )>() << '\n'; );

	 std::cout << "CREATE TABLE ";
	 std::string prefix = at_c<0>(_attr(ctx) );
	 std::cout << prefix << '\n';
	 std::vector<qtl::expr> v;
	 int col=0;
	 qtl::lint::tables[prefix].clear();                                 // a table created again starts with no declarations
	 for( auto a: at_c<1>( _attr(ctx) ) ){
           ++col;
	   NOTRACE( std::cout << "type(a): " << qtl::type_name<decltype(a)>() << "\n";) 
	   auto x=at_c<0>(a);
	   auto y=at_c<1>(a);
	   { std::vector<std::string> words; for( auto const &w : at_c<2>(a) ){ for( auto const &x : qtl::lint::head_words(w) ){ words.push_back(x); } }
	     qtl::lint::declare_column(prefix,col,x,y,words); }          // advisory; nothing below reads it
	   NOTRACE( std::cout << "type(x): " << qtl::type_name<decltype(x)>() << "\n"; )
    	   NOTRACE( std::cout << "type(x): " << qtl::type_name<decltype(y)>() << "\n";) 
	     qtl::cout << "ALIAS " << prefix << "." << x << " = column(" << col << ")" << '\n';
	   auto e=qtl::expr(op::column,std::to_string(col));
	   symtab[prefix][x] = e;
	   symtab[""][prefix + sep + x] = e;
	   if( auto ty=is_numeric.find(y); ty!=is_numeric.end() && ty->second ){      // find: operator[] would add an unknown type name to the map
	     e=qtl::expr(qtl::operation(op::function,"NUMERIC_TO_STRING"s), {e});
	   }
	   v.push_back(e);
	 }
	 auto e=qtl::expr(qtl::operation(op::function,"PRINT"s), v);
	 symtab[prefix]["*"s] = e;
	 TRACE( qtl::cout << symtab << '\n'; );
  })]
;
static inline qtl::store file;

static auto const insert_clause=
  (no_case[ lit("INSERT") > lit("INTO") ] > name_rule >> -no_case[ lit("VALUES")] >> -lit("(") >> list_rule > -lit(')') )
  [ ([](auto& ctx){
	 TRACE( std::cerr << "insert_clause" << __LINE__ << "\n"; )
	 NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
         using boost::fusion::at_c;
         NOTRACE( std::cout << "type(at_c<0>): " << qtl::type_name<decltype( at_c<0>( _attr(ctx) ) )>() << '\n'; );
         NOTRACE( std::cout << "type(at_c<1>): " << qtl::type_name<decltype( at_c<1>( _attr(ctx) ) )>() << '\n'; );
	 std::cout << "INSERT ";
	 auto into= at_c<0>( _attr(ctx) );
	 std::cout <<  "INTO " << into << '\n';
	 std::vector<lex::string> v;
	 bool ranged=false;
	 for( auto x: at_c<1>( _attr(ctx) ) ){
	   std::cout <<  x  << '\n';
           auto y=x.bind(names_for(into)).eval();
	   TRACE( std::cout <<  y  << '\n'; );
	   // a row holds single values: a wider range (or all values) is refused
	   if( !y.is_null() && !y.is_point() ){ ranged=true; }
           v.push_back(y.l().value().raw());
         }
	 NOTRACE( std::cout << v << '\n'; )
	 if( ranged ){
	   std::cout << "error: a range cannot be stored; nothing inserted\n";
	 }else{
	   file[ into ]=v;
	 }
	 NOTRACE( std::cout << file << '\n'; );
      })]
  ;

 static auto const where_clause=
   (no_case[lit("WHERE")] > expr_rule)
;

// Aggregates in a select list. An aggregate is a per-row function in functab (COUNT: 1, or 0 for an unknown argument; SUM and AVG: the
// argument when it is a number, else unknown) and a finish; the select layer evaluates the call for every row that satisfies WHERE,
// adds the values that are not unknown and counts them (the state is a pair: the sum and how many were added), then finishes. The state
// is where a higher precision would plug in (a compensated pair, or exact decimal): the registry says only how a state becomes a value.
// COUNT(*) and COUNT() count the rows; COUNT(x) the rows where x is not unknown; SUM(x) is 0 and AVG(x) is 0/0 (the universal range, by the
// engine's own division) when nothing was added. When every item of the list is an aggregate the query returns one row (an aggregate is
// an operator on the list of rows; DESIGN_NOTES sections 48 and 54). Mixed with plain items it needs GROUP BY, which does not exist yet.
enum class aggregate_kind { sum, smallest, largest };
struct aggregate_def { aggregate_kind kind; std::function<qtl::interval(double sum,double added)> finish; bool needs_argument; };
static inline const std::map<std::string,aggregate_def> &aggregate_table(){
  static const std::map<std::string,aggregate_def> t{
    {"COUNT",{aggregate_kind::sum,      [](double s,double){ return qtl::interval(s); }, false}},
    {"SUM",  {aggregate_kind::sum,      [](double s,double){ return qtl::interval(s); }, true}},
    {"AVG",  {aggregate_kind::sum,      [](double s,double n){ return qtl::interval(s)/qtl::interval(n); }, true}},
    {"MIN",  {aggregate_kind::smallest, nullptr, true}},      // the smallest encoded value, or the projective infinity (above and below every value) when there was none
    {"MAX",  {aggregate_kind::largest,  nullptr, true}},
  };
  return t;
}
static inline bool is_aggregate(const qtl::expr &e){
  return e.o==qtl::op::function && e.identifier && aggregate_table().count(*e.identifier);
}
// a keyword: the word, not the start of a longer name
#define KW(w) x3::lexeme[no_case[lit(w)] >> !(x3::alnum | x3::char_('_'))]
// GROUP BY expr, ...: one row per distinct value of the list (DESIGN_NOTES section 58)
static auto const group_clause=
  (KW("GROUP") > KW("BY") > list_rule);

// The aggregate and GROUP BY fold, shared by SELECT on a table and on a join. for_each_row(f) calls f(row) for every row that satisfies WHERE; eval_on(expr, row)
// evaluates an expression on a row (the whole expression, as for any select item). Prints the result rows, or an error.
template<class ForEachRow, class EvalOn>
static void aggregate_rows(const std::vector<qtl::expr> &items, const boost::optional<std::vector<qtl::expr>> &group_, ForEachRow for_each_row, EvalOn eval_on){
	     const bool grouped=(bool)group_;
	     std::vector<qtl::expr> keys; if( grouped ){ keys=*group_; }
	     if( grouped && keys.empty() ){ std::cout << "error: GROUP BY needs an expression\n"; return; }
	     std::vector<int> key_of(items.size(),-1);       // for a plain item: which GROUP BY expression it is
	     for( std::size_t i=0; i<items.size(); ++i ){
	       if( is_aggregate(items[i]) ){ continue; }
	       if( !grouped ){ std::cout << "error: an aggregate cannot be mixed with other items without GROUP BY\n"; return; }
	       for( std::size_t j=0; j<keys.size(); ++j ){ if( items[i].stringify()==keys[j].stringify() ){ key_of[i]=(int)j; break; } }
	       if( key_of[i]<0 ){ std::cout << "error: " << items[i].stringify() << " is neither an aggregate nor in GROUP BY\n"; return; }
	     }
	     for( auto const &e : items ){ if( is_aggregate(e) && aggregate_table().at(*e.identifier).needs_argument && e.branches.empty() ){ std::cout << "error: " << *e.identifier << " needs an argument\n"; return; } }
	     struct group_state { std::vector<qtl::interval> key_values; std::vector<double> sum, added; std::vector<std::optional<std::string>> best; };
	     auto fresh=[&]{ group_state g; g.sum.assign(items.size(),0); g.added.assign(items.size(),0); g.best.resize(items.size()); return g; };
	     std::map<std::string,group_state> groups;        // by the framed key: the order of the map is the order of the keys
	     if( !grouped ){ groups.emplace(std::string(),fresh()); }
	     for_each_row([&](const auto &row){
	       std::string gk; std::vector<qtl::interval> kv;
	       if( grouped ){
	         // each key component is two scalars, a flag (0 unknown, 1 known) and the value, framed by lex::vector as PACK frames its components: the
	         // pair ('a','bc') is not ('ab','c'), an unknown key is a group of its own that sorts first and is not the stored empty value
	         std::vector<lex::scalar> parts;
	         for( auto const &k : keys ){
	           const auto one=eval_on(k,row); kv.push_back(one);
	           if( one.is_point() && !one.is_inf_point() ){ parts.push_back(lex::scalar(1)); parts.push_back(one.l().value()); }
	           else{ parts.push_back(lex::scalar(0)); parts.push_back(lex::scalar(std::string())); }
	         }
	         lex::vector<lex::scalar> framed(parts); gk=std::string(framed.view_());
	       }
	       auto it=groups.find(gk);
	       if( it==groups.end() ){ it=groups.emplace(gk,fresh()).first; it->second.key_values=kv; }
	       group_state &g=it->second;
	       for( std::size_t i=0; i<items.size(); ++i ){
	         if( key_of[i]>=0 ){ continue; }
	         const auto one=eval_on(items[i],row);      // the whole call, per row
	         if( !one.is_point() ){ continue; }
	         switch( aggregate_table().at(*items[i].identifier).kind ){
	         case aggregate_kind::sum:      g.sum[i] += (double)(lex::number)one.l().value(); g.added[i] += 1; break;
	         case aggregate_kind::smallest: { const std::string b(one.l().value()._this._this); if( !g.best[i] || b < *g.best[i] ){ g.best[i]=b; } } break;
	         case aggregate_kind::largest:  { const std::string b(one.l().value()._this._this); if( !g.best[i] || *g.best[i] < b ){ g.best[i]=b; } } break;
	         }
	       }
	     });
	     for( auto const &kg : groups ){
	       const group_state &g=kg.second;
	       for( std::size_t i=0; i<items.size(); ++i ){
	         if( key_of[i]>=0 ){ std::cout << g.key_values[key_of[i]] << ','; continue; }
	         const auto &def=aggregate_table().at(*items[i].identifier);
	         if( def.kind==aggregate_kind::sum ){ std::cout << def.finish(g.sum[i],g.added[i]) << ','; }
	         else if( g.best[i] ){ std::cout << qtl::interval(lex::scalar(lex::raw(*g.best[i]))) << ','; }
	         else{ std::cout << qtl::interval::infinity() << ','; }      // MIN or MAX of nothing: the projective infinity, the identity of both
	       }
	       std::cout << '\n';
	     }
}

// The lint over the expressions of one statement on one table (only when SET LINT = 1): bound as a query binds them, then read, never evaluated.
static void lint_statement(const std::string &table,const std::vector<qtl::expr> &items,const boost::optional<qtl::expr> &where,
                           const boost::optional<std::vector<qtl::expr>> &group){
  if( !qtl::lint::enabled ){ return; }
  auto one=[&](qtl::expr e){ const std::string text=qtl::lint::natural_text(e,table); qtl::expr b=e.bind(names_for(table)); qtl::lint::check(b,table,text); };
  for( auto const &e : items ){ one(e); }
  if( where ){ one(*where); }
  if( group ){ for( auto const &k : *group ){ one(k); } }
}

// SELECT list FROM table [WHERE cond] [GROUP BY keys]: run by the SELECT rule and by SELECT DISTINCT (which is GROUP BY every item)
static void run_select(const boost::variant<std::string,std::vector<qtl::expr>> &list_, const std::string &from_,
                       boost::optional<qtl::expr> where_, const boost::optional<std::vector<qtl::expr>> &group_){
         using boost::fusion::at_c;
	 TRACE( std::cerr << "select_clause" << __LINE__ << "\n"; )
         using boost::fusion::at_c;
	 NOTRACE( std::cout << "which: " << list_.which() << '\n'; )
	 std::cout << "SELECT ";

	 if( list_.which() == 0 ){ // *
	   std::cout << "*\n";
	 }else{ //list_rule
	     for( auto x: boost::get<std::vector<qtl::expr>>( list_ ) ){
	       std::cout << x.stringify() << '\n';
             }
         }

	 std::string from = from_;
	 std::cout << "FROM "  << from << "\n";
	 lint_statement(from_, list_.which()==0 ? std::vector<qtl::expr>{} : boost::get<std::vector<qtl::expr>>(list_), where_, group_);

         if(  where_ ){
	   std::cout << "WHERE " << where_->stringify() <<'\n';
         }
         if(  group_ ){
	   std::cout << "GROUP BY";
	   for( auto const &k : *group_ ){ std::cout << ' ' << k.stringify(); }
	   std::cout << '\n';
         }
	 NOTRACE( std::cout << file << '\n'; );
         auto v = where_
             ? file[from][where_->bind(names_for(from))]
             : file[from];
	 TRACE(std::cout << v.predicate << '\n'; )
	 if( list_.which() != 0 ){
	   const auto &items=boost::get<std::vector<qtl::expr>>( list_ );
	   const bool grouped=(bool)group_;
	   std::size_t aggregates=0; for( auto const &e : items ){ if( is_aggregate(e) ){ ++aggregates; } }
	   if( aggregates || grouped ){
	     // GROUP BY k1, k2, ...: one result row per different value of the list, in the order of the keys (the engine's byte order), the rows of a group
	     // folded as an aggregate list is. A plain item must be one of the key expressions (the same text). Without GROUP BY every item is an aggregate and
	     // there is one result row, whatever the rows.
	     // Without GROUP BY, a list of COUNT(*) and COUNT(column) is counted by the store: a leaf whose rows all qualify, and all have the column, is
	     // counted whole and not read (section 54). COUNT of an expression is not: it reads the rows.
	     std::vector<std::size_t> need(items.size(),0);      // the number of columns a row must have to be counted by COUNT(item)
	     bool leaf_count=!grouped;
	     for( std::size_t i=0; i<items.size() && leaf_count; ++i ){
	       if( !is_aggregate(items[i]) || *items[i].identifier!="COUNT" ){ leaf_count=false; break; }
	       if( items[i].branches.empty() ){ need[i]=0; continue; }
	       qtl::expr probe=items[i]; qtl::expr bound=probe.bind(names_for(from));         // read only: which column the argument is, after the names are bound
	       const auto &arg=bound.branches[0];
	       if( arg.o==qtl::op::column && arg.identifier && !arg.identifier->empty() && arg.identifier->find_first_not_of("0123456789")==std::string::npos ){
	         need[i]=std::stoul(*arg.identifier)+1;
	       }else{ leaf_count=false; }
	     }
	     if( leaf_count ){
	       std::map<std::size_t,double> counted;
	       for( std::size_t i=0; i<items.size(); ++i ){
	         if( !counted.count(need[i]) ){ counted[need[i]]=(double)v.count_rows(need[i]); }
	         std::cout << qtl::interval(counted[need[i]]) << ',';
	       }
	       std::cout << '\n';
	       return;
	     }
	     aggregate_rows(items, group_,
	                    [&](auto f){ for( auto r:v ){ auto p=path()+r; f(p); } },
	                    [&](const qtl::expr &e,const auto &p){ qtl::expr c=e; return c.bind(names_for(from)).eval({},p); });
	     return;
	   }
	 }
	 for( auto r:v ){
	   NOTRACE( continue; /* profile just the query with no output */)
	    NOTRACE( std::cout << __LINE__ << "\n"; )
	    if( list_.which() == 0 ){
	      if( auto s0=symtab.find(from); s0 != symtab.end() && s0->second.find("*") != s0->second.end() ) {
                auto p=path()+r;
	        s0->second["*"s].eval({},p);
	      }else{
	        int i=0;
	        for( auto x:r ){
		  if( i>1 ){ std::cout << ", "; }
		  if( i!=0 ){ std::cout << x; }
		  ++i;
                }
	      }
	    }else{
	      auto p=path()+r;
	      NOTRACE( std::cout << p << '\n');
	      for( auto e: boost::get<std::vector<qtl::expr>>( list_ ) ){
	        std::cout << e.bind(names_for(from)).eval({},p)  << ',';
              }
            }
           std::cout << '\n';
         }

	 NOTRACE( std::cout << file << '\n'; );
}

static auto const select_clause=
  //  (  (lit("SELECT") >> (list_rule | (lit("*")>>attr('*')) ) ) >>  lit("FROM") >> id_rule >> -where_clause  )
  //  (lit("SELECT") > (list_rule | string("*") ) >> lit("FROM") >> id_rule >> -where_clause)
  (no_case[lit("SELECT")] > (string("*") | list_rule) >> no_case[lit("FROM")] >> name_rule >> -where_clause >> -group_clause)
  [ ([](auto& ctx){
         using boost::fusion::at_c;
         run_select(at_c<0>(_attr(ctx)), at_c<1>(_attr(ctx)), at_c<2>(_attr(ctx)), at_c<3>(_attr(ctx)));
      })]
  ;

// SELECT DISTINCT list FROM table [WHERE cond]: the different rows of the list, in key order: GROUP BY every item
static auto const select_distinct_clause=
  ((no_case[lit("SELECT")] >> KW("DISTINCT")) > (list_rule >> no_case[lit("FROM")] >> name_rule >> -where_clause))
  [ ([](auto& ctx){
         using boost::fusion::at_c;
         const std::vector<qtl::expr> &items=at_c<0>(_attr(ctx));
         for( auto const &e : items ){ if( is_aggregate(e) ){ std::cout << "error: DISTINCT cannot be used with an aggregate\n"; return; } }
         run_select(boost::variant<std::string,std::vector<qtl::expr>>(items), at_c<1>(_attr(ctx)), at_c<2>(_attr(ctx)),
                    boost::optional<std::vector<qtl::expr>>(items));
      })]
  ;

// SELECT list FROM a [x] [LEFT] JOIN b [y] ON cond [[LEFT] JOIN c ON cond ...] [WHERE cond]: joins from left to right.
// Rows of every table are collected first (a query borrows the store). A joined row is a "wide row": the columns
// of the tables so far, table by table (table k's column c is column offset(k)+c, where a table's width is its
// longest row), each an interval (a point, or the null interval where the column is missing: unknown, not empty).
// For each wide row the rows of the next table are found: by a hash of that table's column when cond is, or has
// as a term of a conjunction, `earlier.x == next.y`; else by putting the wide row into cond as constants and
// querying the table (when it has at least join_substitute_min_rows rows, cut beforehand on the columns cond
// reads); else by scanning it. cond is always evaluated on the pair, so how candidates are found only has to
// give a superset. WHERE is applied to the finished wide rows. LEFT JOIN keeps a wide row with no match.
// RIGHT JOIN (two tables only) runs as LEFT JOIN with the tables exchanged. A per-row query on a freshly
// loaded table was no faster than the scan: its one big leaf is not split on the key.
// Names must be qualified (a.x, b.y; or an alias) or colN (which means the first table's columns).
inline static bool join_probe=true;
inline static bool join_substitute=true;
inline static std::size_t join_substitute_min_rows=2000;
static auto const select_join_clause=
  (no_case[lit("SELECT")] >> -(KW("DISTINCT") >> x3::attr(true)) >> (string("*") | list_rule) >> no_case[lit("FROM")]
   >> name_rule >> -( !(KW("LEFT") | KW("RIGHT") | KW("FULL") | KW("OUTER") | KW("INNER") | KW("JOIN")) >> name_rule )          // table, alias
   >> +( -(KW("LEFT") >> x3::attr(true)) >> -(KW("RIGHT") >> x3::attr(true)) >> -(KW("FULL") >> x3::attr(true))
         >> -(KW("OUTER")|KW("INNER")) >> KW("JOIN")
         >> name_rule >> -( !KW("ON") >> name_rule )                                    // table, alias
         >> no_case[lit("ON")] >> expr_rule )
   >> -where_clause >> -group_clause)
  [ ([](auto& ctx){
         using boost::fusion::at_c;
         auto &at=_attr(ctx);
         const bool star = at_c<1>(at).which()==0;
         const bool distinct = bool(at_c<0>(at));
         struct tab_t { std::string table, alias; int side=0; std::optional<qtl::expr> on; };   // side: 0 inner, 1 left
         std::vector<tab_t> tabs;                                                                // as written; side: 0 inner, 1 left, 2 right, 3 full
         tabs.push_back({at_c<2>(at), at_c<3>(at) ? *at_c<3>(at) : at_c<2>(at), 0, std::nullopt});
         for( auto const &g : at_c<4>(at) ){
           tab_t t; t.table=at_c<3>(g); t.alias=at_c<4>(g) ? *at_c<4>(g) : t.table; t.on=at_c<5>(g);
           t.side = at_c<0>(g) ? 1 : at_c<1>(g) ? 2 : at_c<2>(g) ? 3 : 0;
           tabs.push_back(t);
         }
         auto &wh=at_c<5>(at);
         std::cout << "SELECT " << (distinct ? "DISTINCT " : "");
         if( star ){ std::cout << "*\n"; }
         else{ for( auto x: boost::get<std::vector<qtl::expr>>(at_c<1>(at)) ){ std::cout << x.stringify() << '\n'; } }
         std::cout << "FROM " << tabs[0].table << (tabs[0].alias!=tabs[0].table?" "+tabs[0].alias:"");
         for( std::size_t k=1; k<tabs.size(); ++k ){
           std::cout << (tabs[k].side==1?" LEFT JOIN ":tabs[k].side==2?" RIGHT JOIN ":tabs[k].side==3?" FULL JOIN ":" JOIN ") << tabs[k].table << (tabs[k].alias!=tabs[k].table?" "+tabs[k].alias:"")
                     << "\nON " << tabs[k].on->stringify() << "\n";
         }
         if( wh ){ std::cout << "WHERE " << wh->stringify() << '\n'; }
         if( at_c<6>(at) ){ std::cout << "GROUP BY"; for( auto const &k : *at_c<6>(at) ){ std::cout << ' ' << k.stringify(); } std::cout << '\n'; }

         // executed as written, left to right (a RIGHT JOIN keeps the rows of its table that nothing matched, with the
         // earlier columns unknown, and drops the earlier rows that matched nothing)
         std::vector<tab_t> ex=tabs;

         auto column_of=[](const qtl::row &r,int k)->const lex::scalar *{
           int i=0; for( auto const &c : r ){ if( i++==k ){ return &c; } } return nullptr;
         };
         std::vector<std::vector<qtl::row>> rows(ex.size());
         std::vector<std::size_t> width(ex.size(),0), offset(ex.size(),0);
         for( std::size_t k=0; k<ex.size(); ++k ){
           for( auto r : file[ex[k].table] ){ rows[k].push_back(r); }
           for( auto const &r : rows[k] ){ std::size_t n=0; for( auto const &c:r ){ (void)c; ++n; } width[k]=std::max(width[k],n); }
           if( k>0 ){ offset[k]=offset[k-1]+width[k-1]; }
         }
         auto shift_expr=[](qtl::expr e,int by){
           std::function<void(qtl::tree<qtl::operation<>>&)> shift=[&](qtl::tree<qtl::operation<>> &t){
             if( t.o==op::column && t.identifier ){ try{ t.identifier=std::to_string(std::stoi(*t.identifier)+by); }catch( ... ){ } }
             for( auto &b : t.branches ){ shift(b); }
           };
           shift(e); return e;
         };
         // names: the first table's own, and every qualified name of each table under its alias, moved past the tables before it
         std::map<std::string,expr> names=names_for(ex[0].table);
         if( auto g=symtab.find(""); g!=symtab.end() ){
           for( std::size_t k=0; k<ex.size(); ++k ){
             bool earlier_same=false; for( std::size_t m=0; m<k; ++m ){ earlier_same = earlier_same || ex[m].table==ex[k].table; }
             for( auto const &x : g->second ){
               if( x.first.compare(0,ex[k].table.size()+sep.size(),ex[k].table+sep)!=0 ){ continue; }
               const std::string rest=x.first.substr(ex[k].table.size()+sep.size());
               auto e=shift_expr(x.second,(int)offset[k]);
               names[ex[k].alias+sep+rest]=e;
               if( !earlier_same ){ names[x.first]=e; }   // in a self join the table's own name stays the first table's
             }
           }
         }
         std::optional<qtl::expr> whc; if( wh ){ whc=wh->bind(names); }
         if( qtl::lint::enabled ){      // the lint over the items, WHERE, every ON and GROUP BY, with the tables' declarations laid side by side
           std::vector<std::string> tnames; for( auto const &x : ex ){ tnames.push_back(x.table); }
           const qtl::lint::table_decl wide=qtl::lint::join_decl(tnames,std::vector<std::size_t>(offset.begin(),offset.end()));
           auto one=[&](qtl::expr e){ const std::string text=qtl::lint::natural_text(e,&wide); qtl::expr b=e.bind(names); qtl::lint::check(b,&wide,text); };
           if( !star ){ for( auto const &e : boost::get<std::vector<qtl::expr>>(at_c<1>(at)) ){ one(e); } }
           if( wh ){ one(*wh); }
           for( std::size_t k=1; k<ex.size(); ++k ){ one(*ex[k].on); }
           if( at_c<6>(at) ){ for( auto const &g : *at_c<6>(at) ){ one(g); } }
         }

         using wide_t=std::vector<qtl::interval>;
         auto at_k=[](const wide_t &w,std::size_t k){ return k<w.size() ? w[k] : qtl::interval(nullptr); };
         auto holds=[](const qtl::expr &cond,const wide_t &w){
           return qtl::optexpr<qtl::interval,qtl::intvec<lex::scalar>>(cond).admits(qtl::intvec<lex::scalar>(w))==qtl::kleen::T;
         };
         // the key of a value is its encoded bytes: stored values that are equal have equal bytes (numbers are normalised)
         auto key_of=[](const lex::scalar &c){ return std::string(std::string_view(c._this._this)); };

         std::vector<wide_t> cur;
         for( auto const &r : rows[0] ){ wide_t w; for( auto const &c : r ){ w.push_back(qtl::interval(c)); } cur.push_back(w); }
         for( std::size_t k=1; k<ex.size(); ++k ){
           const int W=(int)offset[k];
           const qtl::expr on=ex[k].on->bind(names);
           const qtl::expr on_template=on;   // before anything evaluates it (evaluation caches flags in the nodes)
           // a hash key: ON, or one term of a conjunction in it, is column(earlier) == column(this table)
           int pa=-1, pb=-1;
           std::function<void(const qtl::tree<qtl::operation<>> &)> find_key=[&](const qtl::tree<qtl::operation<>> &t){
             if( pa>=0 ){ return; }
             if( t.o==op::logical_and ){ for( auto const &b : t.branches ){ find_key(b); } return; }
             if( t.o==op::equal_to && t.branches.size()==2 && t.branches[0].o==op::column && t.branches[1].o==op::column
                 && t.branches[0].identifier && t.branches[1].identifier ){
               try{
                 int x=std::stoi(*t.branches[0].identifier), y=std::stoi(*t.branches[1].identifier);
                 if( x<W && y>=W ){ pa=x; pb=y-W; }
                 else if( y<W && x>=W ){ pa=y; pb=x-W; }
               }catch( ... ){ }
             }
           };
           if( join_probe ){ find_key(on); }
           auto const &R=rows[k];
           std::unordered_multimap<std::string,std::size_t> index;
           if( pa>=0 ){ for( std::size_t i=0; i<R.size(); ++i ){ if( auto c=column_of(R[i],pb) ){ index.emplace(key_of(*c),i); } } }
           // the condition with the earlier columns replaced by the wide row's values and this table's columns renumbered from 0
           auto substituted=[&](const wide_t &w)->std::optional<qtl::expr>{
             qtl::expr q=on_template;
             bool uses_b=false;
             std::function<void(qtl::tree<qtl::operation<>>&)> sub=[&](qtl::tree<qtl::operation<>> &t){
               if( t.o==op::column && t.identifier ){
                 int c=-1; try{ c=std::stoi(*t.identifier); }catch( ... ){ }
                 if( c>=0 && c<W ){
                   static_cast<qtl::operation<>&>(t)=qtl::operation<>(op::lit, at_k(w,c));
                   t.branches.clear();
                 }else if( c>=W ){ t.identifier=std::to_string(c-W); uses_b=true; }
                 return;
               }
               for( auto &b : t.branches ){ sub(b); }
             };
             sub(q);
             if( !uses_b ){ return std::nullopt; }
             return q;
           };
           // Substituting only pays when this table's leaves can be skipped, and a freshly loaded table is one leaf
           // (split where queries' hints say, a few cuts per query: too slow for a join). So before the loop it is cut
           // on the columns the condition reads, at evenly spaced values, median first (N log B row copies).
           const bool use_subst = pa<0 && join_substitute && R.size()>=join_substitute_min_rows;
           if( use_subst ){
             std::set<int> bcols;
             std::function<void(const qtl::tree<qtl::operation<>>&)> walk=[&](const qtl::tree<qtl::operation<>> &t){
               if( t.o==op::column && t.identifier ){ try{ int c=std::stoi(*t.identifier); if( c>=W ){ bcols.insert(c-W); } }catch( ... ){ } }
               for( auto const &b : t.branches ){ walk(b); }
             };
             walk(on_template);
             for( int c : bcols ){
               std::vector<std::pair<lex::scalar,std::size_t>> keys;
               for( std::size_t i=0; i<R.size(); ++i ){ if( auto v=column_of(R[i],c) ){ keys.emplace_back(*v,i); } }
               std::sort(keys.begin(),keys.end(),[](auto const &x,auto const &y){ return x.first<y.first; });
               const std::size_t parts=std::clamp<std::size_t>(keys.size()/32,2,4096);
               std::function<void(std::size_t,std::size_t)> cut=[&](std::size_t lo,std::size_t hi){   // parts lo..hi-1
                 if( lo>=hi ){ return; }
                 const std::size_t mid=(lo+hi)/2, at=(mid+1)*keys.size()/(parts+1);
                 if( at<keys.size() ){ store::split_at(store::root,R[keys[at].second],c,boundary_t(keys[at].first,infi)); }
                 cut(lo,mid); cut(mid+1,hi);
               };
               cut(0,parts);
             }
           }
           std::vector<wide_t> next;
           std::set<qtl::row> used;            // rows of this table some wide row matched (FULL JOIN adds the others)
           for( auto const &w : cur ){
             bool matched=false;
             auto consider=[&](const qtl::row &r2){
               wide_t c=w; while( (int)c.size()<W ){ c.push_back(qtl::interval(nullptr)); }
               for( auto const &x : r2 ){ c.push_back(qtl::interval(x)); }
               if( !holds(on,c) ){ return; }
               matched=true; if( ex[k].side>=2 ){ used.insert(r2); }
               next.push_back(std::move(c));
             };
             if( pa>=0 ){
               const qtl::interval key=at_k(w,pa);
               if( key.is_point() && !key.is_null() ){     // a missing column equals nothing
                 auto range=index.equal_range(key_of(key.l().value()));
                 std::vector<std::size_t> hits;
                 for( auto i=range.first; i!=range.second; ++i ){ hits.push_back(i->second); }
                 std::sort(hits.begin(),hits.end());  // the table's rows in the order the store gives them
                 for( auto i : hits ){ consider(R[i]); }
               }
             }else if( use_subst ){
               if( auto q=substituted(w) ){
                 std::vector<qtl::row> cand;
                 for( auto r2 : file[ex[k].table][*q] ){ cand.push_back(r2); }
                 for( auto const &r2 : cand ){ consider(r2); }
               }else{
                 for( auto const &r2 : R ){ consider(r2); }
               }
             }else{
               for( auto const &r2 : R ){ consider(r2); }
             }
             if( !matched && (ex[k].side==1 || ex[k].side==3) ){ next.push_back(w); }
           }
           if( ex[k].side>=2 ){                // RIGHT or FULL: rows of this table no wide row matched, the earlier columns unknown
             for( auto const &r2 : R ){
               if( used.count(r2) ){ continue; }
               wide_t c(W,qtl::interval(nullptr));
               for( auto const &x : r2 ){ c.push_back(qtl::interval(x)); }
               next.push_back(std::move(c));
             }
           }
           cur=std::move(next);
         }

         // the answer: aggregates and GROUP BY are folded over the joined rows that satisfy WHERE, as for a table (aggregate_rows)
         if( !star ){
           const auto &items=boost::get<std::vector<qtl::expr>>(at_c<1>(at));
           bool any_aggregate=false; for( auto const &e : items ){ any_aggregate = any_aggregate || is_aggregate(e); }
           // DISTINCT is GROUP BY every item (as for one table)
           if( distinct && ( any_aggregate || at_c<6>(at) ) ){ std::cout << "error: DISTINCT cannot be used with an aggregate or GROUP BY\n"; return; }
           if( any_aggregate || distinct || at_c<6>(at) ){
             aggregate_rows(items, distinct ? boost::optional<std::vector<qtl::expr>>(items) : at_c<6>(at),
                            [&](auto f){ for( auto const &w : cur ){ if( whc && !holds(*whc,w) ){ continue; } f(w); } },
                            [&](const qtl::expr &e,const wide_t &w){ qtl::expr c=e; return c.bind(names).eval({},qtl::intvec<lex::scalar>(w)); });
             return;
           }
         }else if( distinct || at_c<6>(at) ){ std::cout << "error: * cannot be used with " << (distinct ? "DISTINCT" : "GROUP BY") << "\n"; return; }
         for( auto const &w : cur ){
           if( whc && !holds(*whc,w) ){ continue; }
           if( star ){
             const char *sepc="";
             std::vector<std::size_t> order; for( std::size_t k=0; k<ex.size(); ++k ){ order.push_back(k); }
             for( auto k : order ){
               for( std::size_t c=1; c<width[k]; ++c ){                          // column 0 is the table's name
                 const qtl::interval v=at_k(w,offset[k]+c);
                 if( v.is_null() ){ continue; }
                 std::cout << sepc << v.l().value(); sepc=", ";
               }
             }
           }else{
             wide_t padded=w;
             for( auto e : boost::get<std::vector<qtl::expr>>(at_c<1>(at)) ){
               std::cout << e.bind(names).eval({},qtl::intvec<lex::scalar>(padded)) << ',';
             }
           }
           std::cout << '\n';
         }
      })]
  ;
static auto const delete_clause=
  (no_case[lit("DELETE") > lit("FROM")]> name_rule >> -where_clause)
  [ ([](auto& ctx){
	 TRACE( std::cerr << "delete_clause" << __LINE__ << "\n"; )
	 NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
         using boost::fusion::at_c;
         NOTRACE( std::cout << "type(at_c<0>): " << qtl::type_name<decltype( at_c<0>( _attr(ctx) ) )>() << '\n'; );
         NOTRACE( std::cout << "type(at_c<1>): " << qtl::type_name<decltype( at_c<1>( _attr(ctx) ) )>() << '\n'; );

         std::cout << "DELETE ";
	 std::string from = at_c<0>( _attr(ctx) );
	 std::cout <<  "FROM " << from << '\n';
	 if( at_c<1>(_attr(ctx)) ){
	   std::cout <<  "WHERE " << at_c<1>( _attr(ctx) )->stringify() << '\n';
	 }
	 lint_statement(from, {}, at_c<1>(_attr(ctx)), boost::none);
	 // Delete exactly the rows a SELECT with the same WHERE returns: a row for
	 // which the condition is unknown stays.
	 auto v = at_c<1>(_attr(ctx))
	     ? file[from][at_c<1>(_attr(ctx))->bind(names_for(from))]
	     : file[from];
	 std::vector<qtl::row> del; // collected first: deleting changes the store
	 for( auto r:v ){ del.push_back(r); }
	 file.erase_rows(del);   // one pass per leaf, not one rewrite of a leaf per row
	   NOTRACE( std::cout << file << '\n'; );
      })]
  ;

 static auto const sql_rule=
   ( (select_join_clause | select_distinct_clause | select_clause | set_clause | alias_clause | insert_clause | delete_clause | create_table_clause) > (lit(";")|x3::eoi) )
   ;

} // end namespace qtl

#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1+defined TEST_H
#if 0
#include "display_attribute_type.hpp"
#else
namespace tools
{
  namespace spirit = boost::spirit;

  template <typename Expr, typename Iterator = spirit::unused_type>
    struct attribute_of_parser
    {
      typedef typename spirit::result_of::compile<
      spirit::qi::domain, Expr
        >::type parser_expression_type;

      typedef typename spirit::traits::attribute_of<
      parser_expression_type, spirit::unused_type, Iterator
        >::type type;
    };

    template <typename T>
      void display_attribute_of_parser(T const &) 
      {
        // Report invalid expression error as early as possible.
        // If you got an error_invalid_expression error message here,
        // then the expression (expr) is not a valid spirit qi expression.
        BOOST_SPIRIT_ASSERT_MATCH(spirit::qi::domain, T);

        typedef typename attribute_of_parser<T>::type type;
	//	std::cout << typeid(type).name() << std::endl;
		std::cout << typeid(type).name() ;
		std::cout << '\n';
      }

    template <typename T>
      void display_attribute_of_parser(std::ostream& os, T const &) 
      {
        // Report invalid expression error as early as possible.
        // If you got an error_invalid_expression error message here,
        // then the expression (expr) is not a valid spirit qi expression.
        BOOST_SPIRIT_ASSERT_MATCH(spirit::qi::domain, T);

        typedef typename attribute_of_parser<T>::type type;
        os << typeid(type).name() << /*std::endl*/ '\n';
      }
}
#endif
#if 0
 void parse_test(const std::string &s){
   namespace x3 = boost::spirit::x3;

     //        std::tuple<std::string,int> result;
     //     boost::fusion::deque<double, int> result;
	     //	   TRACE( std::cerr << "type(atom_rule)=" <<   qtl::type_name<decltype(atom_rule)>() << "\n"; )
	   qtl::expr result;
	  try{
	    auto b=s.begin();

	    //	    std::cout <<  qtl::type_name<decltype(b)>() << "\n"; 
	    while( b!=e ){

	     boost::spirit::x3::ascii::space_type space;
#if 0
 static auto const sql_rule =expr_rule_t{}=
   expr_rule;
	     auto p=phrase_parse( b,e, sql_rule,space,result );
#else
	     TRACE( std::cout << __LINE__ << '\n'; )
	       auto p=phrase_parse( b,e, sql_rule,space/*,result*/ );
#endif
       // std::cout << "type(result): " << qtl::type_name<decltype(result)>() << "\n";
       //      std::cout << "at<0>" << boost::fusion::at_c<0>(result) << "\n";
      //         std::cout << "at<1>" << boost::fusion::at_c<1>(result) << "\n";
       //		      TRACE( std::cerr << p << "," << "{" << std::get<0>(result) << "," << std::get<1>(result) << "}" << '\n'; )
  	      if( !p ){ break; }
	      //	       std::cout << "result: " << result << '\n';
	      //               std::cout << result.stringify() << std::endl;
	      //               std::cout << result.eval({{"a",1},{"b",2},{"c",3}}) << std::endl;
              //   std::cout << '\n' << std::endl;
	    }
	    if( b!=e ){
	      std::cout << "parse ended at " << std::string(b,e) << '\n';
            }
	  }

	  catch (x3::expectation_failure<std::string::const_iterator> const& e) 
	    { 
	      std::cout << "expectation_failure: " << e.what() << " : " << e.which() << " : " << *e.where() << std::endl; 
	      std::cout << "Expected: " << e.which() << " at '" << std::string(e.where(), s.end()) << "'\n";
	      //	      std::cout << "expected: "; print_info(x.what_);
	      //	      std::cout << "got: \"" << std::string(x.first, x.last) << '"' << std::endl;
	    } 
	  std::cout << '\n';
  }
#elif 0
namespace qtl{
} // end namespace qtl
using qtl::parse_test;
#else
void parse_test(const std::string &s){
   namespace x3 = boost::spirit::x3;
   using qtl::start_rule;
     //        std::tuple<std::string,int> result;
     //     boost::fusion::deque<double, int> result;
	     //	   TRACE( std::cerr << "type(atom_rule)=" <<   qtl::type_name<decltype(atom_rule)>() << "\n"; )
	   qtl::expr result;
	  try{
	    auto b=s.begin();
	    auto e=s.end();
	    //	    std::cout <<  qtl::type_name<decltype(b)>() << "\n"; 
	    while( b!=e ){

	     boost::spirit::x3::ascii::space_type space;
#if 0
      TRACE( std::cout << __LINE__ << '\n'; )
		static auto const sql_rule =qtl::assignment_list;
       //       /usr/local/include/boost/spirit/home/x3/nonterminal/rule.hpp:32:9: error: static_assert failed due to requirement '!is_same<decltype(get<expr_rule>(context)), unused_type>::value' "BOOST_SPIRIT_DEFINE undefined for this rule."
       auto p=phrase_parse( b,e, sql_rule,space/*,result*/ );
#else
      NOTRACE( std::cout << __LINE__ << '\n'; )
       auto p=phrase_parse( b,e, qtl::sql_rule,space/*,result*/ );
#endif
       // std::cout << "type(result): " << qtl::type_name<decltype(result)>() << "\n";
       //      std::cout << "at<0>" << boost::fusion::at_c<0>(result) << "\n";
      //         std::cout << "at<1>" << boost::fusion::at_c<1>(result) << "\n";
       //		      TRACE( std::cerr << p << "," << "{" << std::get<0>(result) << "," << std::get<1>(result) << "}" << '\n'; )
  	      if( !p ){ break; }
	      //	       std::cout << "result: " << result << '\n';	  
    //               std::cout << result.stringify() << std::endl;
	      //               std::cout << result.eval({{"a",1},{"b",2},{"c",3}}) << std::endl;
	      std::cout << '\n' /*<< std::endl*/; // error: multiple overloads of 'tuple' instantiate to the same signature 'void ()'
	    }
	    if( b!=e ){
	      std::cout << "parse ended at " << std::string(b,e) << '\n';
            }
	    //	    for( auto x:qtl::file ){
	    //               std::cout << x << "\n";
	    //            }
	  }

	  catch (x3::expectation_failure<std::string::const_iterator> const& e) 
	    { 
	      std::cout << "expectation_failure: " << e.what() << " : " << e.which() << " : " << *e.where() << /*std::endl*/ '\n';
	      std::cout << "Expected: " << e.which() << " at '" << std::string(e.where(), s.end()) << "'\n";
	      //	      std::cout << "expected: "; print_info(x.what_);
	      //	      std::cout << "got: \"" << std::string(x.first, x.last) << '"' << std::endl;
	    } 
	  std::cout << '\n';
  }

#endif
// Asserted statement tests. Run before the database file is loaded; they leave
// no rows or names behind.
static void statement_tests(){
  const auto symtab0=qtl::symtab;
  const auto valtab0=qtl::valtab;
  int failures=0;
  // run statements; return what the LAST one printed after its echo
  auto run=[](const std::vector<std::string> &stmts){
    std::ostringstream out;
    auto *old=std::cout.rdbuf(out.rdbuf());
    for( auto const &s:stmts ){ out.str(""); parse_test(s+"\n"); }
    std::cout.rdbuf(old);
    return out.str();
  };
  auto count=[](const std::string &hay,const std::string &needle){
    int n=0;
    for( auto i=hay.find(needle); i!=std::string::npos; i=hay.find(needle,i+needle.size()) ){ ++n; }
    return n;
  };
  auto expect=[&](const char *what,const std::string &out,const std::string &needle,int n){
    if( count(out,needle)!=n ){
      ++failures;
      std::cerr << "statement test FAIL (" << what << "): want " << n << " of " << needle << " in:\n" << out << '\n';
    }
  };
  // a store with no rows at all (nothing has been loaded or inserted yet)
  expect("empty store SELECT", run({"SELECT * FROM s0;"}), "_s", 0);
  expect("empty store SELECT WHERE", run({"SELECT col1 FROM s0 WHERE col1 == 'x';"}), "_s,", 0);
  run({"DELETE FROM s0;","DELETE FROM s0 WHERE col1 == 'x';"});
  // ... and querying must leave nothing behind that save() cannot write
  for( auto const &x : *qtl::store::root.m ){
    if( !x.second ){ ++failures; std::cerr << "statement test FAIL: a query left a null index entry\n"; }
  }
  // DELETE removes exactly what SELECT with the same WHERE returns
  run({"INSERT INTO s1 VALUES 'keep';","DELETE FROM s1 WHERE column(9) < 1;"});
  expect("unknown WHERE deletes nothing", run({"SELECT * FROM s1;"}), "\"keep\"", 1);
  // col0..col9 work in statements
  run({"INSERT INTO s2 VALUES 'aa','x';","INSERT INTO s2 VALUES 'bb','y';"});
  auto out=run({"SELECT col2 FROM s2 WHERE col1 == 'aa';"});
  expect("colN", out, "\"x\"_s,", 1);
  expect("colN excludes", out, "\"y\"_s,", 0);
  // TRUE, FALSE
  expect("TRUE", run({"SELECT col1 FROM s2 WHERE TRUE;"}), "\"aa\"_s,", 1);
  expect("FALSE", run({"SELECT col1 FROM s2 WHERE FALSE;"}), "\"aa\"_s,", 0);
  // global variables are visible to INSERT and WHERE; the table's own win
  run({"SET v='global';","INSERT INTO s3 VALUES v;","SET v='own' INTO s4;","INSERT INTO s4 VALUES v;"});
  expect("global SET in INSERT", run({"SELECT * FROM s3;"}), "\"global\"", 1);
  expect("table SET wins", run({"SELECT * FROM s4;"}), "\"own\"", 1);
  expect("global SET in WHERE", run({"SELECT col1 FROM s3 WHERE col1 == v;"}), "\"global\"_s,", 1);
  // SELECT * shows a double column as text of its value (NUMERIC_TO_STRING) and a varchare column as it is. Random mutant rand9_2 (`&&` to `||` in the
  // wrapping condition, so every column of a known type was wrapped) rendered '12' as -39.89 and survived every test: the tables above have no typed columns.
  run({"CREATE TABLE typed_cols ( k varchare, v double );","INSERT INTO typed_cols VALUES '12',34;","INSERT INTO typed_cols VALUES 'qq',5;"});
  expect("SELECT * on a varchare and a double column (text stays text)", run({"SELECT * FROM typed_cols;"}), "{ \"12\"_s, \"34\"_s}", 1);
  expect("SELECT * on a varchare and a double column (second row)", run({"SELECT * FROM typed_cols;"}), "{ \"qq\"_s, \"5\"_s}", 1);
  // t.name, and an alias built from colN
  run({"CREATE TABLE s5 ( k varchare );","INSERT INTO s5 VALUES 'qq';"});
  expect("t.name", run({"SELECT s5.k FROM s5;"}), "\"qq\"_s,", 1);
  run({"ALIAS al = col1 INTO s5;"});
  expect("alias of colN", run({"SELECT al FROM s5 WHERE al == 'qq';"}), "\"qq\"_s,", 1);
  run({"DELETE FROM s5 WHERE col1 == 'qq';"});
  expect("delete by colN", run({"SELECT col1 FROM s5;"}), "\"qq\"", 0);

  // FLOOR, CEIL, TRUNC, ROUND (ties to even) on rows
  run({"INSERT INTO rd VALUES 2.5;","INSERT INTO rd VALUES 3.5;","INSERT INTO rd VALUES -0.5;","INSERT INTO rd VALUES 7.2;","INSERT INTO rd VALUES -7.2;"});
  auto nrows=[&](const std::string &where){ return count(run({"SELECT col1 FROM rd WHERE "+where+";"}),"_s,"); };
  if( nrows("ROUND(col1) == 2")!=1 || nrows("ROUND(col1) == 4")!=1 || nrows("ROUND(col1) == 0")!=1 ){ ++failures; std::cerr << "statement test FAIL: ROUND\n"; }
  if( nrows("FLOOR(col1) == -8")!=1 || nrows("FLOOR(col1) == -1")!=1 || nrows("FLOOR(col1) == 7")!=1 ){ ++failures; std::cerr << "statement test FAIL: FLOOR\n"; }
  if( nrows("CEIL(col1) == 8")!=1 || nrows("CEIL(col1) == 0")!=1 || nrows("CEIL(col1) == -7")!=1 ){ ++failures; std::cerr << "statement test FAIL: CEIL\n"; }
  if( nrows("TRUNC(col1) == -7")!=1 || nrows("TRUNC(col1) == 0")!=1 || nrows("TRUNC(col1) == 3")!=1 ){ ++failures; std::cerr << "statement test FAIL: TRUNC\n"; }
  // STRING_TO_NUMBER and NUMERIC_TO_STRING: text that is not a plain decimal number is unknown, not a number
  {
    run({"INSERT INTO cv VALUES '10';","INSERT INTO cv VALUES '2';","INSERT INTO cv VALUES 'abc';","INSERT INTO cv VALUES '1e3';","INSERT INTO cv VALUES ' 7';",
         "INSERT INTO cv VALUES '-3.5';","INSERT INTO cv VALUES '';","INSERT INTO cv VALUES '12abc';","INSERT INTO cv VALUES '1e';","INSERT INTO cv VALUES '.5';","INSERT INTO cv VALUES '1e9999';"});
    auto has=[&](const std::string &w,const char *v){ return count(run({"SELECT col1 FROM cv WHERE "+w+";"}),std::string("\"")+v+"\"_s,")==1; };
    auto n_of=[&](const std::string &w){ return count(run({"SELECT col1 FROM cv WHERE "+w+";"}),"_s,"); };
    bool ok = n_of("STRING_TO_NUMBER(col1) > 5")==2 && has("STRING_TO_NUMBER(col1) > 5","10") && has("STRING_TO_NUMBER(col1) > 5","1e3")      // 10 and 1000
           && n_of("STRING_TO_NUMBER(col1) < 0")==1 && has("STRING_TO_NUMBER(col1) < 0","-3.5")
           && n_of("STRING_TO_NUMBER(col1) == 0.5")==1 && has("STRING_TO_NUMBER(col1) == 0.5",".5")
           && n_of("STRING_TO_NUMBER(col1) == 2")==1
           && n_of("ISNULL(STRING_TO_NUMBER(col1))")==6;     // 'abc', ' 7', '', '12abc', '1e', '1e9999' (exponent too large)
    if( !ok ){ ++failures; std::cerr << "statement test FAIL: STRING_TO_NUMBER (>5: " << n_of("STRING_TO_NUMBER(col1) > 5") << ", <0: " << n_of("STRING_TO_NUMBER(col1) < 0")
                                      << ", ==0.5: " << n_of("STRING_TO_NUMBER(col1) == 0.5") << ", ==2: " << n_of("STRING_TO_NUMBER(col1) == 2") << ", unknown: " << n_of("ISNULL(STRING_TO_NUMBER(col1))") << ")\n"; }
  }
  // POWER(x, y): double arithmetic; unknown for a non-number or a negative base with a fractional exponent; 0^0 = 1; 0^negative = infinity
  {
    run({"INSERT INTO pw VALUES 1;"});
    // the result line is the stored 1, printed "\x82"_s, : count that line (the echo of the WHERE has _s, in its arguments)
    auto yes=[&](const std::string &w){ return count(run({"SELECT col1 FROM pw WHERE "+w+";"}),"\"\\x82\"_s,\n")==1; };
    std::vector<std::pair<const char*,bool>> checks={
      {"POWER(2,10) == 1024",yes("POWER(2,10) == 1024")}, {"POWER(-2,3) == -8",yes("POWER(-2,3) == -8")}, {"POWER(-2,2) == 4",yes("POWER(-2,2) == 4")},
      {"POWER(2,-1) == 0.5",yes("POWER(2,-1) == 0.5")}, {"POWER(0,0) == 1",yes("POWER(0,0) == 1")}, {"POWER(1.5,2) == 2.25",yes("POWER(1.5,2) == 2.25")},
      {"POWER(10,6) == 1000000",yes("POWER(10,6) == 1000000")}, {"POWER(0,3) == 0",yes("POWER(0,3) == 0")}, {"POWER(7,0) == 1",yes("POWER(7,0) == 1")},
      {"sqrt 2 between 1.41421356 and 1.41421357",yes("POWER(2,0.5) > 1.41421356 && POWER(2,0.5) < 1.41421357")},
      {"negative base, fractional exponent is unknown",yes("ISNULL(POWER(-8,0.5))")},
      {"a string is unknown",yes("ISNULL(POWER('abc',2))") && yes("ISNULL(POWER(2,'abc'))")},
      {"0^-1 is the projective infinity",yes("POWER(0,-1) == 1/0")},
      {"beyond double is the overflow code",yes("POWER(10,400) > 1e308")},
      {"2^2^... composes",yes("POWER(POWER(2,3),2) == 64")},
    };
    for( auto const &c : checks ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: POWER: " << c.first << "\n"; } }
  }
  // PACK(a, b, ...) and UNPACK(p, i): a pack sorts like its components compared one after another, a shorter one first; a value that is
  // not the exact encoding of a pack is unknown; so is a bad index; a range argument is the universal range (never reached through
  // comparisons over columns: to_range_form makes the comparison U)
  {
    run({"INSERT INTO pk VALUES 1;"});
    auto yes=[&](const std::string &w){ return count(run({"SELECT col1 FROM pk WHERE "+w+";"}),"\"\\x82\"_s,\n")==1; };
    std::vector<std::pair<std::string,bool>> checks={
      {"equal",yes("PACK(1,2) == PACK(1,2)")}, {"not equal",yes("PACK(1,2) != PACK(1,3)")},
      {"second component decides",yes("PACK(1,2) < PACK(1,3)") && yes("PACK(1,3) > PACK(1,2)")},
      {"first component decides",yes("PACK(1,9) < PACK(2,0)") && yes("PACK(2,0) > PACK(1,9)")},
      {"numbers compare as numbers",yes("PACK(2,'a') < PACK(10,'a')") && yes("PACK(-3,'z') < PACK(2,'a')")},
      {"a shorter pack first",yes("PACK(1) < PACK(1,0)") && yes("PACK(1,0) > PACK(1)") && yes("PACK(1) < PACK(1,'')")},
      {"empty component",yes("PACK('a','') < PACK('a','b')") && yes("PACK('','z') < PACK('a')")},
      {"strings",yes("PACK('ab','c') > PACK('a','zz')") && yes("PACK('a','b') < PACK('a','c')")},
      {"unpack each",yes("UNPACK(PACK(7,'x'),1) == 7") && yes("UNPACK(PACK(7,'x'),2) == 'x'") && yes("UNPACK(PACK('a',2,3.5),3) == 3.5")},
      {"unpack the empty component",yes("UNPACK(PACK('',5),1) == ''") && yes("UNPACK(PACK(5,''),2) == ''")},
      {"a pack inside a pack keeps its grouping",yes("UNPACK(UNPACK(PACK(PACK(1,2),3),1),2) == 2") && yes("UNPACK(PACK(PACK(1,2),3),2) == 3")
                                                    && yes("ISNULL(UNPACK(PACK(PACK(1,2),3),3))") && yes("PACK(PACK(1,2),3) != PACK(1,2,3)")},
      {"index 0, past the end, fractional, negative, text: unknown",yes("ISNULL(UNPACK(PACK(7,8),0))") && yes("ISNULL(UNPACK(PACK(7,8),3))")
                                                    && yes("ISNULL(UNPACK(PACK(7,8),1.5))") && yes("ISNULL(UNPACK(PACK(7,8),-1))") && yes("ISNULL(UNPACK(PACK(7,8),'a'))")},
      {"a value that is not a pack is unknown",yes("ISNULL(UNPACK('abc',1))") && yes("ISNULL(UNPACK(5,1))") && yes("ISNULL(UNPACK('a',1))")},
      {"the empty string is a pack of nothing: no component",yes("ISNULL(UNPACK('',1))")},
      {"no components is unknown",yes("ISNULL(PACK())")},
      {"an unknown component is unknown",yes("ISNULL(PACK(1,UNPACK('abc',1)))")},
      {"a computed infinity is not packed",yes("ISNULL(PACK(1,1/0))")},
      {"the stored empty value is a component",!yes("ISNULL(PACK(1,''))") && yes("PACK(1,'') < PACK(1,'a')")},
    };
    for( auto const &c : checks ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: PACK: " << c.first << "\n"; } }
    // flat columns: the comparison of two packs is the lexicographic comparison of the columns, over a grid of rows
    for( int a=0; a<=6; ++a ){ for( int b=0; b<=9; ++b ){ run({"INSERT INTO pf VALUES "+std::to_string(a)+","+std::to_string(b)+";"}); } }
    auto rows=[&](const std::string &w){   // the result lines
      int n=0; std::istringstream in(run({"SELECT col1, col2 FROM pf WHERE "+w+";"}));
      for( std::string l; std::getline(in,l); ){ if( !l.empty() && l[0]=='"' && l.find("_s,")!=std::string::npos ){ ++n; } }   // a result line starts with a value; the echo of WHERE does not
      return n;
    };
    int bad=0;
    for( int a=0; a<=6; ++a ){ for( int b : {0,5,9} ){
      const std::string k="PACK("+std::to_string(a)+","+std::to_string(b)+")";
      int lt=0, eq=0, gt=0; for( int x=0; x<=6; ++x ){ for( int y=0; y<=9; ++y ){ if( x<a || (x==a && y<b) ){ ++lt; } else if( x==a && y==b ){ ++eq; } else { ++gt; } } }
      if( rows("PACK(col1,col2) < "+k)!=lt || rows("PACK(col1,col2) == "+k)!=eq || rows("PACK(col1,col2) > "+k)!=gt ){ ++bad; }
    } }
    if( bad ){ ++failures; std::cerr << "statement test FAIL: PACK over columns differs from the lexicographic model in " << bad << " cases\n"; }
  }
  // UNPACK on arbitrary bytes: never a throw or an abort; whatever it accepts is the exact encoding of a pack (every component, packed
  // again, gives back the same bytes). Random bytes heavy in NUL, \x01, \x7d and \x7e, valid packs cut short, and valid packs with
  // bytes added after the last terminator.
  {
    using F = qtl::operation<>;
    auto fn=[&](const char *n,const std::vector<qtl::interval> &a){ return F::functab.at(n).fn(a); };
    std::mt19937_64 g(5150);
    auto text=[&](const std::string &b){ return qtl::interval(lex::scalar(b)); };
    long accepted=0, tried=0, bad=0;
    auto check=[&](const std::string &content){
      ++tried;
      std::vector<qtl::interval> parts;
      for( int i=1; i<=64; ++i ){
        qtl::interval r=fn("UNPACK",{text(content),qtl::interval(lex::scalar(i))});
        if( r.is_null() ){ break; }
        parts.push_back(r);
      }
      if( parts.empty() ){ return; }
      ++accepted;
      qtl::interval again=fn("PACK",parts);
      if( again.is_null() || !again.is_point() || (std::string)(lex::string)again.l().value()!=content ){ ++bad; }
    };
    try{
      auto rnd=[&](std::size_t n){ std::string t(n,'\0'); for( char &c : t ){ const int m=g()%6; c = m==0?'\0':m==1?'\x01':m==2?'\x7e':m==3?'\x7d':(char)(g()%256); } return t; };
      for( int t=0; t<60000; ++t ){ check(rnd(g()%14)); }
      for( int t=0; t<20000; ++t ){
        std::vector<qtl::interval> parts; for( int j=0, n=1+g()%3; j<n; ++j ){ parts.push_back(g()%2 ? qtl::interval(lex::scalar((int)(g()%50)-5)) : qtl::interval(lex::scalar(rnd(g()%4)))); }
        qtl::interval p=fn("PACK",parts);
        const std::string content=(std::string)(lex::string)p.l().value();
        check(content);                                                                   // a valid pack: must be accepted
        if( content.size()>1 ){ check(content.substr(0,1+g()%(content.size()-1))); }    // cut short
        check(content+rnd(1+g()%3));                                                      // bytes after the last terminator
      }
    }catch( ... ){ ++bad; std::cerr << "statement test FAIL: UNPACK threw on arbitrary bytes\n"; }
    if( bad || accepted<20000 ){ ++failures; std::cerr << "statement test FAIL: UNPACK on arbitrary bytes: " << bad << " accepted values that are not a pack's exact encoding; accepted " << accepted << " of " << tried << "\n"; }
    else{ std::cerr << "UNPACK on arbitrary bytes: " << tried << " strings, " << accepted << " accepted, every one the exact encoding of its components\n"; }
  }
  // COUNT(*), COUNT() and COUNT(x): the rows that satisfy WHERE, and the rows where x is not unknown. One result row.
  {
    run({"INSERT INTO ct VALUES 1,'a';","INSERT INTO ct VALUES 2,'b';","INSERT INTO ct VALUES 3,'c';","INSERT INTO ct VALUES 4,'12';","INSERT INTO ct VALUES 5,'e';",
         "INSERT INTO ct VALUES 9;","INSERT INTO ct VALUES 10;","INSERT INTO ct VALUES 3,'c2';"});
    auto enc=[](std::vector<int> v){ std::ostringstream o; for( int n : v ){ o << qtl::interval((double)n) << ','; } return o.str(); };
    auto got=[&](const std::string &q,std::vector<int> want){ return count(run({q}),"\n"+enc(want)+"\n")==1; };
    std::vector<std::pair<std::string,bool>> checks={
      {"COUNT(*)",got("SELECT COUNT(*) FROM ct;",{8})}, {"COUNT()",got("SELECT COUNT() FROM ct;",{8})},
      {"COUNT(col1) counts the rows that have it",got("SELECT COUNT(col1) FROM ct;",{8})},
      {"COUNT(col2) skips the rows without a second column",got("SELECT COUNT(col2) FROM ct;",{6})},
      {"two aggregates, one pass",got("SELECT COUNT(*), COUNT(col2) FROM ct;",{8,6})},
      {"WHERE",got("SELECT COUNT(*) FROM ct WHERE col1 > 2;",{6}) && got("SELECT COUNT(*) FROM ct WHERE col1 == 3;",{2})},
      {"WHERE and an argument",got("SELECT COUNT(col2) FROM ct WHERE col1 > 2;",{4})},
      {"no row satisfies WHERE: 0",got("SELECT COUNT(*) FROM ct WHERE col1 > 100;",{0}) && got("SELECT COUNT(col2) FROM ct WHERE col1 > 100;",{0})},
      {"an expression argument: unknown is not counted",got("SELECT COUNT(STRING_TO_NUMBER(col2)) FROM ct;",{1}) && got("SELECT COUNT(col1 + 1) FROM ct;",{8})},
      {"an empty table: 0",got("SELECT COUNT(*) FROM s0;",{0})},
    };
    for( auto const &c : checks ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: COUNT: " << c.first << "\n"; } }
    expect("an aggregate with a plain item needs GROUP BY",run({"SELECT col1, COUNT(*) FROM ct;"}),"error: an aggregate cannot be mixed",1);
    // a larger table, so that the store has split: COUNT against a model for many WHERE
    int bad=0; const int N=400;
    for( int i=0; i<N; ++i ){ run({"INSERT INTO cb VALUES "+std::to_string((i*37)%101)+","+std::to_string(i)+";"}); }
    for( int k : {-1,0,1,17,50,99,100,101,200} ){
      int want_ge=0, want_eq=0; for( int i=0; i<N; ++i ){ const int a=(i*37)%101; if( a>=k ){ ++want_ge; } if( a==k ){ ++want_eq; } }
      if( !got("SELECT COUNT(*) FROM cb WHERE col1 >= "+std::to_string(k)+";",{want_ge}) || !got("SELECT COUNT(col2) FROM cb WHERE col1 == "+std::to_string(k)+";",{want_eq}) ){ ++bad; }
    }
    // COUNT(column) over rows of different widths, in a table that has split: a leaf is counted whole only if every row has the column
    { const int M=300; int w2=0, w3=0;
      for( int i=0; i<M; ++i ){
        std::string row=std::to_string(i); if( i%3 ){ row+=","+std::to_string(i%11); if( i%5==0 ){ row+=","+std::to_string(i%13); } }
        run({"INSERT INTO cw3 VALUES "+row+";"}); }
      for( int k : {-1,0,1,50,150,299,300} ){
        int n=0, n2=0, n3=0; for( int i=0;i<M;++i ){ if( i>=k ){ ++n; if( i%3 ){ ++n2; if( i%5==0 ){ ++n3; } } } }
        if( !got("SELECT COUNT(*), COUNT(col1), COUNT(col2), COUNT(col3) FROM cw3 WHERE col1 >= "+std::to_string(k)+";",{n,n,n2,n3}) ){ ++bad; }
        if( !got("SELECT COUNT(col2) FROM cw3 WHERE col1 >= "+std::to_string(k)+";",{n2}) || !got("SELECT COUNT(col3 + 1) FROM cw3 WHERE col1 >= "+std::to_string(k)+";",{n3}) ){ ++bad; }
      }
      (void)w2; (void)w3; }
    if( !got("SELECT COUNT(*) FROM cb;",{N}) ){ ++bad; }
    // rows stored twice are one row: COUNT(*) is the number of different rows, as SELECT shows them
    run({"INSERT INTO cd VALUES 1,'a';","INSERT INTO cd VALUES 1,'a';","INSERT INTO cd VALUES 2,'b';","INSERT INTO cd VALUES 2,'b';","INSERT INTO cd VALUES 2,'b';","INSERT INTO cd VALUES 3;"});
    if( !got("SELECT COUNT(*) FROM cd;",{3}) || !got("SELECT COUNT(*) FROM cd WHERE col1 >= 2;",{2}) || !got("SELECT COUNT(col2) FROM cd;",{2}) ){ ++bad; }
    for( int i=0; i<N; ++i ){ run({"INSERT INTO cb VALUES "+std::to_string((i*37)%101)+","+std::to_string(i)+";"}); }    // the same rows again
    { int ge50=0; for( int i=0;i<N;++i ){ if( (i*37)%101>=50 ){ ++ge50; } }
      if( !got("SELECT COUNT(*) FROM cb;",{N}) || !got("SELECT COUNT(*) FROM cb WHERE col1 >= 50;",{ge50}) ){ ++bad; } }
    if( bad ){ ++failures; std::cerr << "statement test FAIL: COUNT over a larger table differs from the model in " << bad << " cases\n"; }
  }
  // (A one-character string such as 'x' IS the encoding of some number: strings carry no tag. The test uses a string that is not one.)
  // SUM(x) and AVG(x): the values that are numbers are added; a string, a missing column and an unknown value are skipped, not counted
  // in the divisor; rows stored twice are one row; SUM of nothing is 0 and AVG of nothing is 0/0, the engine's own division.
  {
    run({"INSERT INTO sm VALUES 1,10;","INSERT INTO sm VALUES 1,10;","INSERT INTO sm VALUES 2,20;","INSERT INTO sm VALUES 3,'not a number';","INSERT INTO sm VALUES 4;",
         "INSERT INTO sm VALUES 5,2.5;","INSERT INTO sm VALUES 6,10;"});
    auto line=[&](const std::string &q,const std::vector<qtl::interval> &want){ std::ostringstream o; for( auto const &w : want ){ o << w << ','; } return count(run({q}),"\n"+o.str()+"\n")==1; };
    using I=qtl::interval;
    const I zero_over_zero=I(0.0)/I(0.0);
    std::vector<std::pair<std::string,bool>> checks={
      {"SUM skips strings and missing columns, a stored duplicate is one row",line("SELECT SUM(col2) FROM sm;",{I(42.5)})},
      {"AVG divides by the values added (4), not by the rows (6) or COUNT(col2) (5)",line("SELECT AVG(col2) FROM sm;",{I(10.625)})},
      {"COUNT(col2) counts the string too",line("SELECT COUNT(col2) FROM sm;",{I(5.0)})},
      {"SUM and AVG of a column every row has",line("SELECT SUM(col1) FROM sm;",{I(21.0)}) && line("SELECT AVG(col1) FROM sm;",{I(3.5)})},
      {"WHERE",line("SELECT SUM(col2) FROM sm WHERE col1 >= 5;",{I(12.5)}) && line("SELECT AVG(col2) FROM sm WHERE col1 >= 5;",{I(6.25)})},
      {"an expression argument",line("SELECT SUM(col1 * 2) FROM sm;",{I(42.0)})},
      {"several aggregates in one pass",line("SELECT COUNT(*), SUM(col2), AVG(col2) FROM sm;",{I(6.0),I(42.5),I(10.625)})},
      {"nothing satisfies WHERE: SUM is 0, AVG is 0/0",line("SELECT SUM(col2) FROM sm WHERE col1 > 100;",{I(0.0)}) && line("SELECT AVG(col2) FROM sm WHERE col1 > 100;",{zero_over_zero})},
      {"only a string: SUM is 0, AVG is 0/0",line("SELECT SUM(col2) FROM sm WHERE col1 == 3;",{I(0.0)}) && line("SELECT AVG(col2) FROM sm WHERE col1 == 3;",{zero_over_zero})},
    };
    for( auto const &c : checks ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: SUM/AVG: " << c.first << "\n"; } }
    expect("SUM() needs an argument",run({"SELECT SUM() FROM sm;"}),"error: SUM needs an argument",1);
    expect("AVG() needs an argument",run({"SELECT AVG() FROM sm;"}),"error: AVG needs an argument",1);
    expect("COUNT(*) is not what SUM() falls back to",run({"SELECT SUM() FROM sm;"}),"\n"+[&]{ std::ostringstream o; o << I(6.0) << ','; return o.str(); }()+"\n",0);
    expect("a plain item next to SUM needs GROUP BY",run({"SELECT col1, SUM(col2) FROM sm;"}),"error: an aggregate cannot be mixed",1);
    // MIN(x) and MAX(x): the smallest and largest by the order of the encoded values (numbers by their value; strings by their bytes;
    // a column of both by bytes), unknown values skipped; of nothing the projective infinity, which is above and below every value.
    run({"INSERT INTO mn VALUES 1,10;","INSERT INTO mn VALUES 2,20;","INSERT INTO mn VALUES 3,2.5;","INSERT INTO mn VALUES 4;","INSERT INTO mn VALUES 5,-4;",
         "INSERT INTO ms VALUES 1,'pear';","INSERT INTO ms VALUES 2,'apple';","INSERT INTO ms VALUES 3,'fig';","INSERT INTO ms VALUES 4,'figs';",
         "INSERT INTO mx VALUES 1,5;","INSERT INTO mx VALUES 2,'abc';",
         "INSERT INTO ml VALUES 1,'a-long-common-beginning-then-2';","INSERT INTO ml VALUES 2,'a-long-common-beginning-then-1';",
         "INSERT INTO mh VALUES 1,'a-long-common-beginning-then-1';","INSERT INTO mh VALUES 2,'a-long-common-beginning-then-2';"});
    const I infinity=I::infinity();
    std::vector<std::pair<std::string,bool>> mm={
      {"MIN and MAX of numbers, a missing column skipped",line("SELECT MIN(col2) FROM mn;",{I(-4.0)}) && line("SELECT MAX(col2) FROM mn;",{I(20.0)})},
      {"MIN and MAX of a column every row has",line("SELECT MIN(col1) FROM mn;",{I(1.0)}) && line("SELECT MAX(col1) FROM mn;",{I(5.0)})},
      {"MIN and MAX of strings, a string that begins another is the larger",line("SELECT MIN(col2) FROM ms;",{I(lex::scalar(std::string("apple")))}) && line("SELECT MAX(col2) FROM ms;",{I(lex::scalar(std::string("pear")))})},
      {"a column of a string and a number: by bytes, the string is the smaller",line("SELECT MIN(col2) FROM mx;",{I(lex::scalar(std::string("abc")))}) && line("SELECT MAX(col2) FROM mx;",{I(5.0)})},
      {"long strings that differ only at the end (a double could not tell them apart): the order is the bytes'",
         line("SELECT MIN(col2) FROM ml;",{I(lex::scalar(std::string("a-long-common-beginning-then-1")))}) && line("SELECT MAX(col2) FROM mh;",{I(lex::scalar(std::string("a-long-common-beginning-then-2")))})},
      {"WHERE",line("SELECT MIN(col2) FROM mn WHERE col1 >= 3;",{I(-4.0)}) && line("SELECT MAX(col2) FROM mn WHERE col1 >= 3;",{I(2.5)})},
      {"an expression argument",line("SELECT MIN(col1 * 2) FROM mn;",{I(2.0)}) && line("SELECT MAX(col1 * 2) FROM mn;",{I(10.0)})},
      {"several aggregates in one pass",line("SELECT COUNT(*), MIN(col1), MAX(col1), SUM(col1) FROM mn;",{I(5.0),I(1.0),I(5.0),I(15.0)})},
      {"of nothing: the projective infinity, for both",line("SELECT MIN(col2) FROM mn WHERE col1 > 100;",{infinity}) && line("SELECT MAX(col2) FROM mn WHERE col1 > 100;",{infinity})},
      {"only unknown values (no row has the column): the projective infinity",line("SELECT MIN(col2) FROM mn WHERE col1 == 4;",{infinity}) && line("SELECT MAX(col2) FROM mn WHERE col1 == 4;",{infinity})},
    };
    for( auto const &c : mm ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: MIN/MAX: " << c.first << "\n"; } }
    expect("MIN() needs an argument",run({"SELECT MIN() FROM mn;"}),"error: MIN needs an argument",1);
    expect("MAX() needs an argument",run({"SELECT MAX() FROM mn;"}),"error: MAX needs an argument",1);
    // GROUP BY: one result row per different value of the key list, in key order (the engine's byte order), each row folded as an aggregate list is.
    {
      auto result=[&](const std::string &q){ std::vector<std::string> out; std::istringstream in(run({q}));
        for( std::string l; std::getline(in,l); ){ if( !l.empty() && l.back()==',' ){ out.push_back(l); } } return out; };
      auto row_of=[&](std::vector<qtl::interval> v){ std::ostringstream o; for( auto const &x : v ){ o << x << ','; } return o.str(); };
      auto is=[&](const std::string &q,std::vector<std::vector<qtl::interval>> want){ std::vector<std::string> w; for( auto &r : want ){ w.push_back(row_of(r)); } return result(q)==w; };
      const I nul(nullptr);
      const I text(lex::scalar(std::string("text-not-number")));
      run({"INSERT INTO gt VALUES 1,10;","INSERT INTO gt VALUES 1,20;","INSERT INTO gt VALUES 2,5;","INSERT INTO gt VALUES 2,'text-not-number';",
           "INSERT INTO gt VALUES 3,7.5;","INSERT INTO gt VALUES 3,2.5;","INSERT INTO gt VALUES 4;","INSERT INTO gt VALUES 1,10;"});     // the last is a row stored twice
      std::vector<std::pair<std::string,bool>> gs={
        {"a count per key, in key order",is("SELECT col1, COUNT(*) FROM gt GROUP BY col1;",{{I(1.0),I(2.0)},{I(2.0),I(2.0)},{I(3.0),I(2.0)},{I(4.0),I(1.0)}})},
        {"SUM and AVG per key (a key with no numbers: 0 and 0/0)",is("SELECT col1, SUM(col2), AVG(col2) FROM gt GROUP BY col1;",
            {{I(1.0),I(30.0),I(15.0)},{I(2.0),I(5.0),I(5.0)},{I(3.0),I(10.0),I(5.0)},{I(4.0),I(0.0),I(0.0)/I(0.0)}})},
        {"MIN and MAX per key (the string is below the numbers; nothing: the projective infinity)",is("SELECT col1, MIN(col2), MAX(col2) FROM gt GROUP BY col1;",
            {{I(1.0),I(10.0),I(20.0)},{I(2.0),text,I(5.0)},{I(3.0),I(2.5),I(7.5)},{I(4.0),I::infinity(),I::infinity()}})},
        {"only aggregates: still one row per key, not one total",is("SELECT COUNT(*) FROM gt GROUP BY col1;",{{I(2.0)},{I(2.0)},{I(2.0)},{I(1.0)}})},
        {"no aggregate: the different values of the key",is("SELECT col1 FROM gt GROUP BY col1;",{{I(1.0)},{I(2.0)},{I(3.0)},{I(4.0)}})},
        {"WHERE then GROUP BY",is("SELECT col1, COUNT(*) FROM gt WHERE col1 >= 3 GROUP BY col1;",{{I(3.0),I(2.0)},{I(4.0),I(1.0)}})},
        {"an expression as the key",is("SELECT FLOOR(col1 / 2), COUNT(*) FROM gt GROUP BY FLOOR(col1 / 2);",{{I(0.0),I(2.0)},{I(1.0),I(4.0)},{I(2.0),I(1.0)}})},
        {"an unknown key is a group of its own, first; then by bytes",is("SELECT col2, COUNT(*) FROM gt GROUP BY col2;",
            {{nul,I(1.0)},{text,I(1.0)},{I(2.5),I(1.0)},{I(5.0),I(1.0)},{I(7.5),I(1.0)},{I(10.0),I(1.0)},{I(20.0),I(1.0)}})},
        {"nothing selected: no group (and without GROUP BY one row)",result("SELECT col1, COUNT(*) FROM gt WHERE col1 > 100 GROUP BY col1;").empty()
            && is("SELECT COUNT(*) FROM gt WHERE col1 > 100;",{{I(0.0)}})},
      };
      for( auto const &c : gs ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: GROUP BY: " << c.first << "\n"; } }
      expect("a plain item that is not a key",run({"SELECT col2, COUNT(*) FROM gt GROUP BY col1;"}),"is neither an aggregate nor in GROUP BY",1);
      expect("an empty GROUP BY",run({"SELECT col1 FROM gt GROUP BY;"}),"error: GROUP BY needs an expression",1);
      // the key is framed: ('a','bc') is not ('ab','c'); and each key alone may repeat while the pair does not
      run({"INSERT INTO gk VALUES 'a','bc',1;","INSERT INTO gk VALUES 'a','bc',2;","INSERT INTO gk VALUES 'ab','c',3;",
           "INSERT INTO gq VALUES 1,1,'x';","INSERT INTO gq VALUES 1,2,'x';","INSERT INTO gq VALUES 2,1,'x';","INSERT INTO gq VALUES 2,1,'y';"});
      auto S=[](const char *t){ return I(lex::scalar(std::string(t))); };
      std::vector<std::pair<std::string,bool>> gk={
        {"keys that join to the same bytes are different groups",is("SELECT col1, col2, COUNT(*) FROM gk GROUP BY col1, col2;",{{S("a"),S("bc"),I(2.0)},{S("ab"),S("c"),I(1.0)}})},
        {"the whole key decides, not its first column",is("SELECT col1, col2, COUNT(*) FROM gq GROUP BY col1, col2;",{{I(1.0),I(1.0),I(1.0)},{I(1.0),I(2.0),I(1.0)},{I(2.0),I(1.0),I(2.0)}})},
        {"one key column alone",is("SELECT col1, COUNT(*) FROM gq GROUP BY col1;",{{I(1.0),I(2.0)},{I(2.0),I(2.0)}})},
      };
      for( auto const &c : gk ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: GROUP BY: " << c.first << "\n"; } }
      // DISTINCT is GROUP BY every item: the different rows, in key order, a row stored twice once, an unknown value once (first)
      std::vector<std::pair<std::string,bool>> ds={
        {"DISTINCT one column",is("SELECT DISTINCT col1 FROM gt;",{{I(1.0)},{I(2.0)},{I(3.0)},{I(4.0)}})},
        {"DISTINCT two columns",is("SELECT DISTINCT col1, col2 FROM gq;",{{I(1.0),I(1.0)},{I(1.0),I(2.0)},{I(2.0),I(1.0)}})},
        {"DISTINCT of a column with an unknown value",is("SELECT DISTINCT col2 FROM gt;",{{nul},{text},{I(2.5)},{I(5.0)},{I(7.5)},{I(10.0)},{I(20.0)}})},
        {"DISTINCT rows, one stored twice and one with no second column",is("SELECT DISTINCT col1, col2 FROM gt;",
            {{I(1.0),I(10.0)},{I(1.0),I(20.0)},{I(2.0),text},{I(2.0),I(5.0)},{I(3.0),I(2.5)},{I(3.0),I(7.5)},{I(4.0),nul}})},
        {"DISTINCT with WHERE",is("SELECT DISTINCT col1 FROM gt WHERE col1 >= 3;",{{I(3.0)},{I(4.0)}})},
        {"DISTINCT of an expression",is("SELECT DISTINCT col1 + 1 FROM gt;",{{I(2.0)},{I(3.0)},{I(4.0)},{I(5.0)}})},
      };
      for( auto const &c : ds ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: DISTINCT: " << c.first << "\n"; } }
      expect("DISTINCT with an aggregate",run({"SELECT DISTINCT col1, COUNT(*) FROM gt;"}),"error: DISTINCT cannot be used with an aggregate",1);
      // a table that has split, against a model and against invariants: the counts of the groups add up to the count, the sums to the sum,
      // the smallest of the smallest is the smallest (values in eighths: exact in any order)
      const int N=300; int bad=0;
      for( int i=0; i<N; ++i ){ char b[32]; std::snprintf(b,sizeof b,"%.3f",i/8.0); run({"INSERT INTO gs VALUES "+std::to_string(i%7)+","+std::string(b)+";"}); }
      std::vector<std::vector<qtl::interval>> want; double tot_n=0, tot_sum=0;
      for( int k=0; k<7; ++k ){ double n=0, sum=0, lo=1e9, hi=-1e9; for( int i=0;i<N;++i ){ if( i%7==k ){ ++n; sum+=i/8.0; lo=std::min(lo,i/8.0); hi=std::max(hi,i/8.0); } }
        want.push_back({I((double)k),I(n),I(sum),I(lo),I(hi)}); tot_n+=n; tot_sum+=sum; }
      if( !is("SELECT col1, COUNT(*), SUM(col2), MIN(col2), MAX(col2) FROM gs GROUP BY col1;",want) ){ ++bad; }
      if( tot_n!=N || tot_sum!=[&]{ double t=0; for( int i=0;i<N;++i ){ t+=i/8.0; } return t; }() ){ ++bad; }
      if( !is("SELECT COUNT(*), SUM(col2), MIN(col2), MAX(col2) FROM gs;",{{I((double)N),I(tot_sum),I(0.0),I((N-1)/8.0)}}) ){ ++bad; }
      if( !is("SELECT DISTINCT col1 FROM gs;",{{I(0.0)},{I(1.0)},{I(2.0)},{I(3.0)},{I(4.0)},{I(5.0)},{I(6.0)}}) ){ ++bad; }
      if( bad ){ ++failures; std::cerr << "statement test FAIL: GROUP BY over a larger table differs from the model in " << bad << " cases\n"; }
    }
    // a table that has split, values in eighths so that every sum is exact in whatever order the rows are read
    int bad=0; const int N=300;
    auto eighths=[](int i){ char b[32]; std::snprintf(b,sizeof b,"%.3f",i/8.0); return std::string(b); };
    for( int i=0; i<N; ++i ){ run({"INSERT INTO sb VALUES "+std::to_string(i)+","+eighths(i)+";"}); }
    for( int k : {-1,0,1,37,150,299,300,500} ){
      double sum=0; int n=0; for( int i=0;i<N;++i ){ if( i>=k ){ sum += i/8.0; ++n; } }
      const std::string w=" FROM sb WHERE col1 >= "+std::to_string(k)+";";
      if( !line("SELECT SUM(col2)"+w,{I(sum)}) || !line("SELECT AVG(col2)"+w,{n ? I(sum)/I((double)n) : zero_over_zero}) || !line("SELECT COUNT(col2)"+w,{I((double)n)}) ){ ++bad; }
      if( !line("SELECT MIN(col2)"+w,{n ? I(std::max(k,0)/8.0) : I::infinity()}) || !line("SELECT MAX(col2)"+w,{n ? I((N-1)/8.0) : I::infinity()})
          || !line("SELECT MIN(col1)"+w,{n ? I((double)std::max(k,0)) : I::infinity()}) || !line("SELECT MAX(col1)"+w,{n ? I((double)(N-1)) : I::infinity()}) ){ ++bad; }
    }
    if( bad ){ ++failures; std::cerr << "statement test FAIL: SUM/AVG/MIN/MAX over a larger table differ from the model in " << bad << " cases\n"; }
  }
  // DATE, DATE_TO_DAYS, DAYS_TO_DATE: dates are ISO 8601 strings; a value that is not one is unknown
  {
    run({"INSERT INTO dt VALUES '2026-12-24';","INSERT INTO dt VALUES '2026-12-25';","INSERT INTO dt VALUES '2027-01-01T04:00:00';",
         "INSERT INTO dt VALUES '2026-06-15T10:00:00.5';","INSERT INTO dt VALUES 'not a date';","INSERT INTO dt VALUES '2024-02-29';"});
    auto rows=[&](const std::string &w){ return count(run({"SELECT col1 FROM dt WHERE "+w+";"}),"_s,"); };
    auto has=[&](const std::string &w,const char *v){ return count(run({"SELECT col1 FROM dt WHERE "+w+";"}),std::string("\"")+v+"\"_s,")==1; };
    std::vector<std::pair<std::string,bool>> checks;
    // a comparison with a normalised constant is a comparison of strings (so it prunes); a string that is no date sorts by bytes
    // like any string, here above every date: it is in the result of >= and not of <
    checks.push_back({"col1 >= DATE('2026-12-25') (3 rows)", rows("col1 >= DATE('2026-12-25')")==3 && has("col1 >= DATE('2026-12-25')","2026-12-25") && has("col1 >= DATE('2026-12-25')","2027-01-01T04:00:00")});
    checks.push_back({"offset converted first (2 rows)", rows("col1 >= DATE('2026-12-31T20:00:00-08:00')")==2 && has("col1 >= DATE('2026-12-31T20:00:00-08:00')","2027-01-01T04:00:00")});
    checks.push_back({"basic format constant", rows("col1 < DATE('20240301')")==1 && has("col1 < DATE('20240301')","2024-02-29")});
    // DATE() of stored text; unknown for text that is not a date
    checks.push_back({"DATE(col1) == '2026-12-25'", rows("DATE(col1) == '2026-12-25'")==1});
    checks.push_back({"ISNULL(DATE(col1))", rows("ISNULL(DATE(col1))")==1 && has("ISNULL(DATE(col1))","not a date")});
    checks.push_back({"DATE_TO_DAYS", rows("DATE_TO_DAYS(col1) == 20812")==1 && has("DATE_TO_DAYS(col1) == 20812","2026-12-25")});
    checks.push_back({"date arithmetic, +7 days", rows("DAYS_TO_DATE(DATE_TO_DAYS(col1) + 7) == '2027-01-01'")==1 && has("DAYS_TO_DATE(DATE_TO_DAYS(col1) + 7) == '2027-01-01'","2026-12-25")});
    checks.push_back({"difference in days", rows("DATE_TO_DAYS(col1) - DATE_TO_DAYS('2026-12-24') == 1")==1});
    checks.push_back({"a constant call (all rows)", rows("DAYS_TO_DATE(0) == '1970-01-01'")==6 && rows("ISNULL(DAYS_TO_DATE(0.5))")==6 && rows("ISNULL(DAYS_TO_DATE(1e9))")==6});
    for( auto const &c : checks ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: dates: " << c.first << "\n"; } }
  }
  // JOIN ... ON: inner join; the probe on b's column and the plain scan must agree, and match a model
  {
    run({"CREATE TABLE j1 ( k varchare, a varchare );","CREATE TABLE j2 ( k varchare, b varchare );","CREATE TABLE j3 ( k varchare );"});
    const std::vector<std::pair<int,const char*>> t1{{1,"a1"},{2,"a2"},{3,"a3"},{2,"a2b"},{5,"a5"}}, t2{{2,"b2"},{3,"b3"},{4,"b4"},{2,"b2b"},{5,"b5"}};
    for( auto const &x : t1 ){ run({"INSERT INTO j1 VALUES "+std::to_string(x.first)+",'"+x.second+"';"}); }
    for( auto const &x : t2 ){ run({"INSERT INTO j2 VALUES "+std::to_string(x.first)+",'"+x.second+"';"}); }
    // the result lines of a join query: lines holding a value, as a sorted list
    auto lines=[&](const std::string &q){
      std::multiset<std::string> out;
      std::istringstream in(run({q}));
      for( std::string l; std::getline(in,l); ){ if( l.find("_s,")!=std::string::npos && l.find("SELECT")==std::string::npos ){ out.insert(l); } }
      return out;
    };
    // model: pairs a,b with a test on the keys
    auto model=[&](auto keep,auto wh){
      std::multiset<std::string> out;
      for( auto const &x : t1 ){ for( auto const &y : t2 ){ if( keep(x.first,y.first) && wh(y.second) ){ out.insert(std::string("\"")+x.second+"\"_s,\""+y.second+"\"_s,"); } } }
      return out;
    };
    auto all=[](const char *){ return true; };
    struct { const char *sql; std::function<bool(int,int)> keep; std::function<bool(const char*)> wh; } cases[]={
      {"SELECT j1.a, j2.b FROM j1 JOIN j2 ON j1.k == j2.k;", [](int a,int b){ return a==b; }, all},
      {"SELECT j1.a, j2.b FROM j1 JOIN j2 ON j1.k == j2.k WHERE j2.b == 'b2b';", [](int a,int b){ return a==b; }, [](const char *b){ return std::string(b)=="b2b"; }},
      {"SELECT j1.a, j2.b FROM j1 JOIN j2 ON j2.k == j1.k;", [](int a,int b){ return a==b; }, all},                     // sides swapped
      {"SELECT j1.a, j2.b FROM j1 JOIN j2 ON j1.k < j2.k;", [](int a,int b){ return a<b; }, all},                        // no probe
      {"SELECT j1.a, j2.b FROM j1 JOIN j2 ON j1.k + 1 == j2.k;", [](int a,int b){ return a+1==b; }, all},                // no probe
      {"SELECT j1.a, j2.b FROM j1 JOIN j2 ON j1.k == j2.k && j1.k > 2;", [](int a,int b){ return a==b && a>2; }, all},   // probe on a conjunction? no: scan
      {"SELECT j1.a, j2.b FROM j1 JOIN j2 ON j2.k >= j1.k && j2.k < j1.k + 2;", [](int a,int b){ return b>=a && b<a+2; }, all},   // a band
      {"SELECT j1.a, j2.b FROM j1 JOIN j2 ON FLOOR(j2.k) == j1.k;", [](int a,int b){ return a==b; }, all},              // a function of b's column
      {"SELECT j1.a, j2.b FROM j1 JOIN j2 ON ROUND(j2.k) > j1.k + 1 && CEIL(j1.k) < j2.k;", [](int a,int b){ return b>a+1 && a<b; }, all},
    };
    for( int probe=0; probe<3; ++probe ){   // 0: hash on a bare equality; 1: query b with a's row substituted; 2: scan b
      qtl::join_probe=(probe==0); qtl::join_substitute=(probe<2); qtl::join_substitute_min_rows=0;   // small tables too
      for( auto const &c : cases ){
        auto got=lines(c.sql), want=model(c.keep,c.wh);
        if( got!=want ){
          ++failures;
          std::cerr << "statement test FAIL (join, probe=" << probe << "): " << c.sql << " got " << got.size() << " rows, want " << want.size() << '\n';
          for( auto const &l : got ){ std::cerr << "  got  " << l << '\n'; }
          for( auto const &l : want ){ std::cerr << "  want " << l << '\n'; }
        }
      }
    }
    qtl::join_probe=true;
    // LEFT JOIN: every row of a once per match, or once with b's columns unknown (printed NULL)
    {
      auto lmodel=[&](auto keep,auto wh,bool nulls_pass){
        std::multiset<std::string> out;
        for( auto const &x : t1 ){
          bool any=false;
          for( auto const &y : t2 ){
            if( keep(x.first,y.first) ){ any=true; if( wh(y.second) ){ out.insert(std::string("\"")+x.second+"\"_s,\""+y.second+"\"_s,"); } }
          }
          if( !any && nulls_pass ){ out.insert(std::string("\"")+x.second+"\"_s,NULL,"); }
        }
        return out;
      };
      struct { const char *sql; std::function<bool(int,int)> keep; std::function<bool(const char*)> wh; bool nulls; } lc[]={
        {"SELECT j1.a, j2.b FROM j1 LEFT JOIN j2 ON j1.k == j2.k;", [](int a,int b){ return a==b; }, all, true},
        {"SELECT j1.a, j2.b FROM j1 LEFT JOIN j2 ON j2.k == j1.k;", [](int a,int b){ return a==b; }, all, true},
        {"SELECT j1.a, j2.b FROM j1 LEFT JOIN j2 ON j1.k < j2.k;", [](int a,int b){ return a<b; }, all, true},          // scan; the largest key has none
        {"SELECT j1.a, j2.b FROM j1 LEFT JOIN j2 ON j1.k == j2.k WHERE j2.b == 'b2b';", [](int a,int b){ return a==b; },
         [](const char *b){ return std::string(b)=="b2b"; }, false},                                    // WHERE is unknown on a NULL row: the row goes
      };
      for( int probe=0; probe<3; ++probe ){
        qtl::join_probe=(probe==0); qtl::join_substitute=(probe<2); qtl::join_substitute_min_rows=0;   // small tables too
        for( int n=0; n<4; ++n ){
          auto got=lines(lc[n].sql), want=lmodel(lc[n].keep,lc[n].wh,lc[n].nulls);
          if( got!=want ){
            ++failures; std::cerr << "statement test FAIL (left join, probe=" << probe << "): " << lc[n].sql << " got " << got.size() << " want " << want.size() << '\n';
            for( auto const &l : got ){ std::cerr << "  got  " << l << '\n'; } for( auto const &l : want ){ std::cerr << "  want " << l << '\n'; }
          }
        }
        // the rows of a with no match, by ISNULL on a column of b
        auto got=lines("SELECT j1.a FROM j1 LEFT JOIN j2 ON j1.k == j2.k WHERE ISNULL(j2.k);");
        std::multiset<std::string> want{"\"a1\"_s,"};
        if( got!=want ){ ++failures; std::cerr << "statement test FAIL (left join ISNULL anti-join, probe=" << probe << "): got " << got.size() << " rows\n"; for( auto const &l : got ){ std::cerr << "  got  " << l << '\n'; } }
      }
      qtl::join_probe=true; qtl::join_substitute=true;
      // ISNULL on its own: a missing column is unknown, a stored value is not
      expect("ISNULL of a value", run({"SELECT col1 FROM s2 WHERE ISNULL(col1);"}), "_s,", 0);
      expect("ISNULL of a missing column", run({"SELECT col1 FROM s2 WHERE ISNULL(col9);"}), "_s,", 2);
      expect("ISNULL false on present", run({"SELECT col1 FROM s2 WHERE NOT ISNULL(col2);"}), "_s,", 2);
    }
    // equal values with different spellings, strings, the empty value and a short row: hash and scan must agree
    {
      run({"CREATE TABLE j4 ( k varchare, x varchare );","CREATE TABLE j5 ( k varchare, y varchare );"});
      run({"INSERT INTO j4 VALUES 1,'p1';","INSERT INTO j4 VALUES 2.0,'p2';","INSERT INTO j4 VALUES 'x','p3';","INSERT INTO j4 VALUES '','p4';",
           "INSERT INTO j4 VALUES 1e0,'p5';","INSERT INTO j4 VALUES 7;"});
      run({"INSERT INTO j5 VALUES 1.0,'q1';","INSERT INTO j5 VALUES 2,'q2';","INSERT INTO j5 VALUES 'x','q3';","INSERT INTO j5 VALUES '','q4';",
           "INSERT INTO j5 VALUES 7,'q5';","INSERT INTO j5 VALUES 0.2e1,'q6';"});
      const std::string q="SELECT j4.x, j5.y FROM j4 JOIN j5 ON j4.k == j5.k;";
      qtl::join_substitute_min_rows=0;
      qtl::join_probe=true;  qtl::join_substitute=true;  auto h=lines(q);
      qtl::join_probe=false; qtl::join_substitute=true;  auto sb=lines(q);
      qtl::join_probe=false; qtl::join_substitute=false; auto sc=lines(q);
      qtl::join_probe=true;  qtl::join_substitute=true; qtl::join_substitute_min_rows=2000;
      if( sb!=sc ){ ++failures; std::cerr << "statement test FAIL (join edge keys): substituted " << sb.size() << " rows, scan " << sc.size() << '\n'; }
      if( h!=sc ){ ++failures; std::cerr << "statement test FAIL (join edge keys): hash " << h.size() << " rows, scan " << sc.size() << '\n';
                   for( auto const &l : h ){ std::cerr << "  hash " << l << '\n'; } for( auto const &l : sc ){ std::cerr << "  scan " << l << '\n'; } }
      // 1, 1e0 match 1.0 (two rows); 2.0 matches 2 and 0.2e1 (two rows); 'x' matches 'x'; a pair with 7 has a short row on the left
      if( sc.count("\"p1\"_s,\"q1\"_s,")!=1 || sc.count("\"p5\"_s,\"q1\"_s,")!=1 || sc.count("\"p2\"_s,\"q2\"_s,")!=1
          || sc.count("\"p2\"_s,\"q6\"_s,")!=1 || sc.count("\"p3\"_s,\"q3\"_s,")!=1 ){
        ++failures; std::cerr << "statement test FAIL (join edge keys): expected pairs missing, scan gave " << sc.size() << " rows\n";
        for( auto const &l : sc ){ std::cerr << "  scan " << l << '\n'; } }
    }
    // large tables (above join_substitute_min_rows): b is cut on the columns the condition reads before the outer loop;
    // the answers must be those of the scan, for a band, a function of b's column, and a condition that reads two of b's columns
    {
      run({"CREATE TABLE j6 ( k varchare, a varchare );","CREATE TABLE j7 ( k varchare, m varchare, b varchare );"});
      std::mt19937_64 g(17);
      auto num=[](int d){ return lex::string(qtl::interval((double)d).l().value().raw()); };
      for( int i=0; i<150; ++i ){ qtl::file[std::string("j6")] = std::vector<lex::string>{ num((int)(g()%900)), lex::string(std::string("a")+std::to_string(i)) }; }
      for( int i=0; i<3000; ++i ){ qtl::file[std::string("j7")] = std::vector<lex::string>{ num((int)(g()%900)), num((int)(g()%50)), lex::string(std::string("b")+std::to_string(i)) }; }
      for( const char *on : { "j7.k >= j6.k && j7.k < j6.k + 3", "FLOOR(j7.k) == j6.k", "j7.k >= j6.k && j7.m < 5 && j7.k < j6.k + 20", "ROUND(j7.k / 2) == j6.k - 1" } ){
        const std::string q=std::string("SELECT j6.a, j7.b FROM j6 JOIN j7 ON ")+on+";";
        qtl::join_probe=false; qtl::join_substitute=false; auto sc=lines(q);
        qtl::join_substitute=true; qtl::join_substitute_min_rows=2000; auto sb=lines(q);
        qtl::join_substitute_min_rows=2000;
        if( sb!=sc || sc.empty() ){ ++failures; std::cerr << "statement test FAIL (large join, " << on << "): substituted " << sb.size() << " rows, scan " << sc.size() << '\n'; }
      }
      qtl::join_probe=true; qtl::join_substitute=true;
    }
    // a chain of three tables, compared with a model: inner and LEFT JOINs, conditions that read the first table from
    // the third join, and a WHERE on the end
    {
      run({"CREATE TABLE j8 ( k varchare, c varchare );"});
      const std::vector<std::pair<int,const char*>> t3{{2,"c2"},{3,"c3"},{3,"c3b"},{6,"c6"},{5,"c5"}};
      for( auto const &x : t3 ){ run({"INSERT INTO j8 VALUES "+std::to_string(x.first)+",'"+x.second+"';"}); }
      using E=std::pair<int,const char*>;
      // model: keep12(x,y) joins j2 to j1 (LEFT if left12); keep23(x,y,z) joins j8 (LEFT if left23); y is null when unmatched
      auto chain=[&](auto keep12,bool left12,auto keep23,bool left23,auto wh){
        std::multiset<std::string> out;
        for( auto const &x : t1 ){
          std::vector<const E*> ys;
          for( auto const &y : t2 ){ if( keep12(x,y) ){ ys.push_back(&y); } }
          if( ys.empty() ){ if( left12 ){ ys.push_back(nullptr); }else{ continue; } }
          for( auto const *y : ys ){
            std::vector<const E*> zs;
            if( y ){ for( auto const &z : t3 ){ if( keep23(x,*y,z) ){ zs.push_back(&z); } } }
            if( zs.empty() ){ if( left23 ){ zs.push_back(nullptr); }else{ continue; } }
            for( auto const *z : zs ){
              if( !wh(x,y,z) ){ continue; }
              out.insert(std::string("\"")+x.second+"\"_s,"+(y?std::string("\"")+y->second+"\"_s,":"NULL,")+(z?std::string("\"")+z->second+"\"_s,":"NULL,"));
            }
          }
        }
        return out;
      };
      auto yes=[](const E&,const E*,const E*){ return true; };
      struct C3 { const char *sql; std::multiset<std::string> want; };
      std::vector<C3> cs;
      cs.push_back({"SELECT j1.a, j2.b, j8.c FROM j1 JOIN j2 ON j1.k == j2.k JOIN j8 ON j2.k == j8.k;",
                    chain([](const E&x,const E&y){ return x.first==y.first; },false,[](const E&,const E&y,const E&z){ return y.first==z.first; },false,yes)});
      cs.push_back({"SELECT j1.a, j2.b, j8.c FROM j1 JOIN j2 ON j1.k == j2.k JOIN j8 ON j8.k == j1.k + 1;",
                    chain([](const E&x,const E&y){ return x.first==y.first; },false,[](const E&x,const E&,const E&z){ return z.first==x.first+1; },false,yes)});
      cs.push_back({"SELECT j1.a, j2.b, j8.c FROM j1 LEFT JOIN j2 ON j1.k == j2.k LEFT JOIN j8 ON j2.k == j8.k;",
                    chain([](const E&x,const E&y){ return x.first==y.first; },true,[](const E&,const E&y,const E&z){ return y.first==z.first; },true,yes)});
      cs.push_back({"SELECT j1.a, j2.b, j8.c FROM j1 JOIN j2 ON j1.k == j2.k LEFT JOIN j8 ON j2.k < j8.k;",
                    chain([](const E&x,const E&y){ return x.first==y.first; },false,[](const E&,const E&y,const E&z){ return y.first<z.first; },true,yes)});
      cs.push_back({"SELECT j1.a, j2.b, j8.c FROM j1 LEFT JOIN j2 ON j1.k < j2.k JOIN j8 ON j8.k >= j2.k && j8.k < j2.k + 2 WHERE j1.a != 'a2';",
                    chain([](const E&x,const E&y){ return x.first<y.first; },true,[](const E&,const E&y,const E&z){ return z.first>=y.first && z.first<y.first+2; },false,
                          [](const E&x,const E*,const E*){ return std::string(x.second)!="a2"; })});
      for( int mode=0; mode<3; ++mode ){
        qtl::join_probe=(mode==0); qtl::join_substitute=(mode<2); qtl::join_substitute_min_rows=0;
        for( auto const &c : cs ){
          auto got=lines(c.sql);
          if( got!=c.want || c.want.empty() ){ ++failures; std::cerr << "statement test FAIL (three tables, mode " << mode << "): " << c.sql << " got " << got.size() << " want " << c.want.size() << '\n';
                                                for( auto const &l : got ){ std::cerr << "  got  " << l << '\n'; } for( auto const &l : c.want ){ std::cerr << "  want " << l << '\n'; } }
        }
      }
      qtl::join_probe=true; qtl::join_substitute=true; qtl::join_substitute_min_rows=2000;
      // every join type on both joins of a chain of three (inner, LEFT, RIGHT, FULL: 16 combinations), two shapes of ON, against a model
      // written as plain nested loops over tuples that may lack a row (a missing row makes a condition that reads it unknown: no match)
      {
        const char *kw[4]={"JOIN","LEFT JOIN","RIGHT JOIN","FULL JOIN"};
        auto model3=[&](int ty2,int ty3,bool shape_b){
          std::vector<std::array<const E*,3>> s1, s2;
          std::set<const E*> usedY, usedZ;
          for( auto const &x : t1 ){
            bool any=false;
            for( auto const &y : t2 ){ const bool ok = shape_b ? x.first<y.first : x.first==y.first; if( ok ){ any=true; s1.push_back({&x,&y,nullptr}); usedY.insert(&y); } }
            if( !any && (ty2==1||ty2==3) ){ s1.push_back({&x,nullptr,nullptr}); }
          }
          if( ty2>=2 ){ for( auto const &y : t2 ){ if( !usedY.count(&y) ){ s1.push_back({nullptr,&y,nullptr}); } } }
          for( auto const &tp : s1 ){
            bool any=false;
            for( auto const &z : t3 ){
              bool ok;
              if( shape_b ){ ok = tp[0] && z.first==tp[0]->first+1; }       // reads the FIRST table: unknown when it is missing
              else{ ok = tp[1] && tp[1]->first==z.first; }                  // reads the second
              if( ok ){ any=true; s2.push_back({tp[0],tp[1],&z}); usedZ.insert(&z); }
            }
            if( !any && (ty3==1||ty3==3) ){ s2.push_back({tp[0],tp[1],nullptr}); }
          }
          if( ty3>=2 ){ for( auto const &z : t3 ){ if( !usedZ.count(&z) ){ s2.push_back({nullptr,nullptr,&z}); } } }
          std::multiset<std::string> out;
          for( auto const &t : s2 ){
            auto q=[](const E *e,bool first=false){ (void)first; return e ? std::string("\"")+e->second+"\"_s," : std::string("NULL,"); };
            out.insert(q(t[0])+q(t[1])+q(t[2]));
          }
          return out;
        };
        int bad3=0, cases3=0;
        for( int mode=0; mode<3; ++mode ){
          qtl::join_probe=(mode==0); qtl::join_substitute=(mode<2); qtl::join_substitute_min_rows=0;
          for( int shape=0; shape<2; ++shape ){
            for( int ty2=0; ty2<4; ++ty2 ){
              for( int ty3=0; ty3<4; ++ty3 ){
                const std::string q = std::string("SELECT j1.a, j2.b, j8.c FROM j1 ")+kw[ty2]+" j2 ON "+(shape?"j1.k < j2.k":"j1.k == j2.k")+" "+kw[ty3]+" j8 ON "+(shape?"j8.k == j1.k + 1":"j2.k == j8.k")+";";
                auto got=lines(q), want=model3(ty2,ty3,shape);
                ++cases3;
                if( got!=want ){ ++bad3; ++failures; if( bad3<4 ){ std::cerr << "statement test FAIL (three tables, types " << ty2 << "," << ty3 << ", shape " << shape << ", mode " << mode << "): " << q << " got " << got.size() << " want " << want.size() << '\n'; } }
              }
            }
          }
        }
        qtl::join_probe=true; qtl::join_substitute=true; qtl::join_substitute_min_rows=2000;
        if( cases3!=96 ){ ++failures; std::cerr << "statement test FAIL: expected 96 join-type cases\n"; }
      }
    }
    // FULL JOIN: the LEFT JOIN rows plus each row of b that matched nothing, with a's columns unknown
    {
      auto fmodel=[&](auto keep,auto wh_b,bool where_given){
        std::multiset<std::string> out;
        for( auto const &x : t1 ){
          bool any=false;
          for( auto const &y : t2 ){ if( keep(x.first,y.first) ){ any=true; if( wh_b(y.second) ){ out.insert(std::string("\"")+x.second+"\"_s,\""+y.second+"\"_s,"); } } }
          if( !any && !where_given ){ out.insert(std::string("\"")+x.second+"\"_s,NULL,"); }
        }
        for( auto const &y : t2 ){
          bool any=false; for( auto const &x : t1 ){ if( keep(x.first,y.first) ){ any=true; break; } }
          if( !any && wh_b(y.second) ){ out.insert(std::string("NULL,\"")+y.second+"\"_s,"); }
        }
        return out;
      };
      struct { const char *sql; std::function<bool(int,int)> keep; std::function<bool(const char*)> wh; bool where_given; } fc[]={
        {"SELECT j1.a, j2.b FROM j1 FULL JOIN j2 ON j1.k == j2.k;", [](int a,int b){ return a==b; }, all, false},
        {"SELECT j1.a, j2.b FROM j1 FULL OUTER JOIN j2 ON j2.k == j1.k;", [](int a,int b){ return a==b; }, all, false},
        {"SELECT j1.a, j2.b FROM j1 FULL JOIN j2 ON j1.k < j2.k;", [](int a,int b){ return a<b; }, all, false},
        {"SELECT j1.a, j2.b FROM j1 FULL JOIN j2 ON j1.k == j2.k WHERE j2.b != 'b2';", [](int a,int b){ return a==b; },
         [](const char *b){ return std::string(b)!="b2"; }, true},
      };
      for( int probe=0; probe<3; ++probe ){
        qtl::join_probe=(probe==0); qtl::join_substitute=(probe<2); qtl::join_substitute_min_rows=0;
        for( auto const &c : fc ){
          auto got=lines(c.sql), want=fmodel(c.keep,c.wh,c.where_given);
          if( got!=want || want.empty() ){ ++failures; std::cerr << "statement test FAIL (full join, mode " << probe << "): " << c.sql << " got " << got.size() << " want " << want.size() << '\n';
                                           for( auto const &l : got ){ std::cerr << "  got  " << l << '\n'; } for( auto const &l : want ){ std::cerr << "  want " << l << '\n'; } }
        }
        if( lines("SELECT j1.a, j2.b FROM j1 LEFT OUTER JOIN j2 ON j1.k == j2.k;")!=lines("SELECT j1.a, j2.b FROM j1 LEFT JOIN j2 ON j1.k == j2.k;")
            || lines("SELECT j1.a, j2.b FROM j1 INNER JOIN j2 ON j1.k == j2.k;")!=lines("SELECT j1.a, j2.b FROM j1 JOIN j2 ON j1.k == j2.k;") ){
          ++failures; std::cerr << "statement test FAIL: OUTER / INNER spellings, mode " << probe << '\n'; }
      }
      qtl::join_probe=true; qtl::join_substitute=true; qtl::join_substitute_min_rows=2000;
    }
    // table aliases, and a join of a table with itself
    {
      auto smodel=[&](auto keep){
        std::multiset<std::string> out;
        for( auto const &x : t1 ){ for( auto const &y : t1 ){ if( keep(x,y) ){ out.insert(std::string("\"")+x.second+"\"_s,\""+y.second+"\"_s,"); } } }
        return out;
      };
      struct { const char *sql; std::function<bool(std::pair<int,const char*>,std::pair<int,const char*>)> keep; } sc[]={
        {"SELECT x.a, y.a FROM j1 x JOIN j1 y ON x.k == y.k;", [](auto x,auto y){ return x.first==y.first; }},
        {"SELECT x.a, y.a FROM j1 x JOIN j1 y ON x.k < y.k;", [](auto x,auto y){ return x.first<y.first; }},
        {"SELECT x.a, y.a FROM j1 x JOIN j1 y ON y.k == x.k + 1;", [](auto x,auto y){ return y.first==x.first+1; }},
      };
      for( int probe=0; probe<3; ++probe ){
        qtl::join_probe=(probe==0); qtl::join_substitute=(probe<2); qtl::join_substitute_min_rows=0;
        for( int n=0; n<3; ++n ){
          auto got=lines(sc[n].sql), want=smodel(sc[n].keep);
          if( got!=want || want.empty() ){ ++failures; std::cerr << "statement test FAIL (self join, mode " << probe << "): " << sc[n].sql << " got " << got.size() << " want " << want.size() << '\n'; }
        }
        // an alias changes only the name: the same rows as without
        auto plain=lines("SELECT j1.a, j2.b FROM j1 JOIN j2 ON j1.k == j2.k;");
        auto aliased=lines("SELECT p.a, q.b FROM j1 p JOIN j2 q ON p.k == q.k;");
        auto leftal=lines("SELECT p.a, q.b FROM j1 p LEFT JOIN j2 q ON p.k == q.k;"), leftpl=lines("SELECT j1.a, j2.b FROM j1 LEFT JOIN j2 ON j1.k == j2.k;");
        auto rightal=lines("SELECT p.a, q.b FROM j1 p RIGHT JOIN j2 q ON p.k == q.k;"), rightpl=lines("SELECT j1.a, j2.b FROM j1 RIGHT JOIN j2 ON j1.k == j2.k;");
        if( plain!=aliased || plain.empty() || leftal!=leftpl || rightal!=rightpl ){ ++failures; std::cerr << "statement test FAIL (aliases, mode " << probe << "): aliased " << aliased.size() << " plain " << plain.size() << '\n'; }
      }
      qtl::join_probe=true; qtl::join_substitute=true; qtl::join_substitute_min_rows=2000;
    }
    // RIGHT JOIN: every row of b once per match, or once with a's columns unknown; columns print as written
    {
      auto rmodel=[&](auto keep,auto wh,bool nulls_pass){
        std::multiset<std::string> out;
        for( auto const &y : t2 ){
          bool any=false;
          for( auto const &x : t1 ){ if( keep(x.first,y.first) ){ any=true; if( wh(x.second) ){ out.insert(std::string("\"")+x.second+"\"_s,\""+y.second+"\"_s,"); } } }
          if( !any && nulls_pass ){ out.insert(std::string("NULL,\"")+y.second+"\"_s,"); }
        }
        return out;
      };
      struct { const char *sql; std::function<bool(int,int)> keep; std::function<bool(const char*)> wh; bool nulls; } rc[]={
        {"SELECT j1.a, j2.b FROM j1 RIGHT JOIN j2 ON j1.k == j2.k;", [](int a,int b){ return a==b; }, all, true},
        {"SELECT j1.a, j2.b FROM j1 RIGHT JOIN j2 ON j2.k == j1.k;", [](int a,int b){ return a==b; }, all, true},
        {"SELECT j1.a, j2.b FROM j1 RIGHT JOIN j2 ON j1.k < j2.k;", [](int a,int b){ return a<b; }, all, true},
        {"SELECT j1.a, j2.b FROM j1 RIGHT JOIN j2 ON j1.k == j2.k WHERE j1.a == 'a2b';", [](int a,int b){ return a==b; },
         [](const char *x){ return std::string(x)=="a2b"; }, false},
      };
      for( int probe=0; probe<3; ++probe ){
        qtl::join_probe=(probe==0); qtl::join_substitute=(probe<2); qtl::join_substitute_min_rows=0;
        for( auto const &c : rc ){
          auto got=lines(c.sql), want=rmodel(c.keep,c.wh,c.nulls);
          if( got!=want ){ ++failures; std::cerr << "statement test FAIL (right join, mode " << probe << "): " << c.sql << " got " << got.size() << " want " << want.size() << '\n';
                           for( auto const &l : got ){ std::cerr << "  got  " << l << '\n'; } for( auto const &l : want ){ std::cerr << "  want " << l << '\n'; } }
        }
      }
      qtl::join_probe=true; qtl::join_substitute=true; qtl::join_substitute_min_rows=2000;
      // * prints the tables as written: a's columns, then b's; a row of b with no match prints b's alone
      auto last_line=[](std::string t){ while( !t.empty() && t.back()=='\n' ){ t.pop_back(); } auto i=t.rfind('\n'); return i==std::string::npos?t:t.substr(i+1); };
      auto m=last_line(run({"SELECT * FROM j1 RIGHT JOIN j2 ON j1.k == j2.k WHERE j2.b == 'b3';"}));
      if( m.find("\"a3\"")==std::string::npos || m.find("\"b3\"")==std::string::npos || m.find("\"a3\"")>m.find("\"b3\"") ){ ++failures; std::cerr << "statement test FAIL (right join *): columns not in the written order:\n" << m << '\n'; }
      auto u=last_line(run({"SELECT * FROM j1 RIGHT JOIN j2 ON j1.k == j2.k WHERE j2.b == 'b4';"}));
      if( u.find("\"b4\"")==std::string::npos || u.find("\"a")!=std::string::npos ){ ++failures; std::cerr << "statement test FAIL (right join * unmatched):\n" << u << '\n'; }
    }
    // a hash on one term of a conjunction: hash, substituted and scan must give the same rows, for JOIN and LEFT JOIN
    {
      for( const char *q : {
             "SELECT j1.a, j2.b FROM j1 JOIN j2 ON j1.k == j2.k && j2.b != 'b2';",
             "SELECT j1.a, j2.b FROM j1 JOIN j2 ON j2.b == 'b2b' && j2.k == j1.k;",
             "SELECT j1.a, j2.b FROM j1 JOIN j2 ON j1.a != 'a2' && j1.k == j2.k && j2.b != 'b3';",
             "SELECT j1.a, j2.b FROM j1 LEFT JOIN j2 ON j1.k == j2.k && j2.b == 'b2b';",
             "SELECT j1.a, j2.b FROM j1 LEFT JOIN j2 ON j1.k == j2.k && j1.a == 'a2';",
             "SELECT j1.a FROM j1 LEFT JOIN j2 ON j2.k == j1.k && j2.b == 'b2b' WHERE ISNULL(j2.b);" } ){
        std::multiset<std::string> r[3];
        for( int mode=0; mode<3; ++mode ){ qtl::join_probe=(mode==0); qtl::join_substitute=(mode<2); qtl::join_substitute_min_rows=0; r[mode]=lines(q); }
        qtl::join_probe=true; qtl::join_substitute=true; qtl::join_substitute_min_rows=2000;
        if( r[0]!=r[2] || r[1]!=r[2] || r[2].empty() ){ ++failures; std::cerr << "statement test FAIL (join, hash on a conjunct): " << q << " hash " << r[0].size() << ", substituted " << r[1].size() << ", scan " << r[2].size() << '\n'; }
      }
    }
    // an empty table on either side
    expect("join with an empty table", run({"SELECT j1.a, j3.k FROM j1 JOIN j3 ON j1.k == j3.k;"}), "_s,", 0);
    expect("join, empty left", run({"SELECT j3.k, j1.a FROM j3 JOIN j1 ON j3.k == j1.k;"}), "_s,", 0);
    // SELECT * prints both rows
    expect("join *", run({"SELECT * FROM j1 JOIN j2 ON j1.k == j2.k WHERE j2.b == 'b3';"}), "\"a3\"", 1);
  }
  // a string with a NUL byte is one value
  run({"INSERT INTO s8 VALUES 'a\\0b';"});
  expect("NUL in a selected string", run({"SELECT * FROM s8;"}), "\"a\\0b\"", 1);
  run({"DELETE FROM s8 WHERE col1 == 'a\\0b';"});
  expect("delete by a string with a NUL", run({"SELECT * FROM s8;"}), "_s", 0);
  // a row holds single values: a wider range is refused, a one-point range is its value
  run({"INSERT INTO s6 VALUES 5<x::x<9;"});
  run({"INSERT INTO s6 VALUES 'a', x::x<9;"});
  expect("ranges are not stored", run({"SELECT * FROM s6;"}), "_s", 0);
  // 1/0 is the point at infinity, which the range code writes as the empty value: a single
  // value, so it is stored as that (the same bytes as the empty string)
  run({"INSERT INTO s6 VALUES 1/0;"});
  expect("1/0 is a value, not a range", run({"SELECT * FROM s6;"}), "_s", 1);
  run({"INSERT INTO s7 VALUES x::x=='one';"});
  run({"INSERT INTO s7 VALUES '';"});
  expect("a point is stored", run({"SELECT * FROM s7;"}), "\"one\"", 1);
  expect("the empty string is stored", run({"SELECT * FROM s7;"}), "\"\"_s", 1);

  // numeric literals are read as decimal text, not through a double: a value beyond the range of a
  // double is stored. One beyond what storage holds (exponent above 6144, or nonzero and too small to
  // keep) is refused, because it would be stored as the overflow code or as 0, a different number.
  run({"INSERT INTO s9 VALUES 5;","INSERT INTO s9 VALUES 12;","INSERT INTO s9 VALUES 1e308;","INSERT INTO s9 VALUES 1E1000;",
       "INSERT INTO s9 VALUES 1E6144;","INSERT INTO s9 VALUES -1E1000;"});
  expect("six numbers stored", run({"SELECT col1 FROM s9;"}), "_s,", 6);
  expect("above 1E1000", run({"SELECT col1 FROM s9 WHERE col1 > 1E1000;"}), "_s,", 1);
  expect("above 1e308", run({"SELECT col1 FROM s9 WHERE col1 > 1e308;"}), "_s,", 2);
  expect("below 5", run({"SELECT col1 FROM s9 WHERE col1 < 5;"}), "_s,", 1);
  expect("between 5 and 1E1000", run({"SELECT col1 FROM s9 WHERE col1 > 5 AND col1 < 1E1000;"}), "_s,", 2);
  expect("1E1000 is found by equality", run({"SELECT col1 FROM s9 WHERE col1 == 1E1000;"}), "_s,", 1);
  for( const char *big : {"1E6145","1E7000","-1E7000","123e999999"} ){
    expect(big, run({std::string("INSERT INTO s9 VALUES ")+big+";"}), "number out of range", 1);
  }
  for( const char *tiny : {"1E-7000","-1E-7000","1e-99999"} ){
    expect(tiny, run({std::string("INSERT INTO s9 VALUES ")+tiny+";"}), "number out of range", 1);
  }
  expect("out-of-range literals insert nothing", run({"SELECT col1 FROM s9;"}), "_s,", 6);
  run({"INSERT INTO s9 VALUES 1E-6144;"});
  expect("the smallest kept magnitude is stored", run({"SELECT col1 FROM s9 WHERE col1 > 0 AND col1 < 1;"}), "_s,", 1);
  expect("0 and 0.0 are in range", run({"INSERT INTO s9 VALUES 0;","INSERT INTO s9 VALUES 0.0e5;"}), "number out of range", 0);

  // aggregates and GROUP BY over a join (the tables j1 and j2 of the join tests): folded over the joined rows that satisfy WHERE, as for a table.
  // The inner join on k pairs k=2 four times (a2, a2b with b2, b2b), k=3 and k=5 once: 6 pairs; the left join adds a1, which has no partner.
  {
    using I=qtl::interval;
    auto result=[&](const std::string &q){ std::vector<std::string> out; std::istringstream in(run({q}));
      for( std::string l; std::getline(in,l); ){ if( !l.empty() && l.back()==',' ){ out.push_back(l); } } return out; };
    auto is=[&](const std::string &q,std::vector<std::vector<I>> want){ std::vector<std::string> w;
      for( auto &r : want ){ std::ostringstream o; for( auto const &x : r ){ o << x << ','; } w.push_back(o.str()); } return result(q)==w; };
    auto S=[](const char *t){ return I(lex::scalar(std::string(t))); };
    const std::string inner=" FROM j1 JOIN j2 ON j1.k == j2.k", left=" FROM j1 LEFT JOIN j2 ON j1.k == j2.k";
    std::vector<std::pair<std::string,bool>> js={
      {"COUNT(*) of the pairs",is("SELECT COUNT(*)"+inner+";",{{I(6.0)}})},
      {"a count per key",is("SELECT j1.k, COUNT(*)"+inner+" GROUP BY j1.k;",{{I(2.0),I(4.0)},{I(3.0),I(1.0)},{I(5.0),I(1.0)}})},
      {"only aggregates with GROUP BY: one row per key",is("SELECT COUNT(*)"+inner+" GROUP BY j1.k;",{{I(4.0)},{I(1.0)},{I(1.0)}})},
      {"a left join: the row with no partner counts as a row, not as a value of the other table",
         is("SELECT COUNT(*), COUNT(j2.b)"+left+";",{{I(7.0),I(6.0)}}) && is("SELECT j1.k, COUNT(j2.b)"+left+" GROUP BY j1.k;",{{I(1.0),I(0.0)},{I(2.0),I(4.0)},{I(3.0),I(1.0)},{I(5.0),I(1.0)}})},
      {"MIN and MAX of the other table's column",is("SELECT MIN(j2.b), MAX(j2.b)"+inner+";",{{S("b2"),S("b5")}})},
      {"MIN of a table's column that has no partner row: nothing, then the projective infinity",is("SELECT MIN(j2.b)"+left+" WHERE j1.k == 1;",{{I::infinity()}})},
      {"SUM and AVG",is("SELECT SUM(j1.k), AVG(j1.k)"+inner+";",{{I(16.0),I(16.0)/I(6.0)}})},
      {"WHERE",is("SELECT COUNT(*)"+inner+" WHERE j2.b != 'b2';",{{I(4.0)}})},
      {"GROUP BY on a key of the second table",is("SELECT j2.b, COUNT(*)"+inner+" GROUP BY j2.b;",{{S("b2"),I(2.0)},{S("b2b"),I(2.0)},{S("b3"),I(1.0)},{S("b5"),I(1.0)}})},
      {"no GROUP BY, nothing selected: one row of the identities",is("SELECT COUNT(*), SUM(j1.k)"+inner+" WHERE j1.k > 100;",{{I(0.0),I(0.0)}})},
      {"GROUP BY, nothing selected: no row",result("SELECT j1.k, COUNT(*)"+inner+" WHERE j1.k > 100 GROUP BY j1.k;").empty()},
      // DISTINCT over a join is GROUP BY every item: the different rows of the list, in key order, a pair that repeats once
      {"DISTINCT of one column: 6 pairs, 3 keys",is("SELECT DISTINCT j1.k"+inner+";",{{I(2.0)},{I(3.0)},{I(5.0)}})},
      {"DISTINCT of two columns",is("SELECT DISTINCT j1.k, j2.b"+inner+";",{{I(2.0),S("b2")},{I(2.0),S("b2b")},{I(3.0),S("b3")},{I(5.0),S("b5")}})},
      {"DISTINCT of the other table's column",is("SELECT DISTINCT j2.b"+inner+";",{{S("b2")},{S("b2b")},{S("b3")},{S("b5")}})},
      {"DISTINCT over a left join keeps the row with no partner",is("SELECT DISTINCT j1.k"+left+";",{{I(1.0)},{I(2.0)},{I(3.0)},{I(5.0)}})},
      {"DISTINCT with WHERE",is("SELECT DISTINCT j1.k"+inner+" WHERE j2.b != 'b2';",{{I(2.0)},{I(3.0)},{I(5.0)}})},
      {"DISTINCT of an expression",is("SELECT DISTINCT j1.k + 1"+inner+";",{{I(3.0)},{I(4.0)},{I(6.0)}})},
      {"SELECT DISTINCT over a join is the same as the table's DISTINCT over a join of one",
         result("SELECT DISTINCT j1.k"+inner+";")==result("SELECT j1.k"+inner+" GROUP BY j1.k;")},
    };
    for( auto const &c : js ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: join aggregates: " << c.first << "\n"; } }
    expect("a plain item next to an aggregate in a join",run({"SELECT j1.k, COUNT(*)"+inner+";"}),"error: an aggregate cannot be mixed",1);
    expect("a plain item that is not a key in a join",run({"SELECT j1.a, COUNT(*)"+inner+" GROUP BY j1.k;"}),"is neither an aggregate nor in GROUP BY",1);
    expect("DISTINCT with an aggregate in a join",run({"SELECT DISTINCT j1.k, COUNT(*)"+inner+";"}),"error: DISTINCT cannot be used with an aggregate",1);
    expect("DISTINCT * in a join",run({"SELECT DISTINCT *"+inner+";"}),"error: * cannot be used with DISTINCT",1);
    expect("* with GROUP BY in a join",run({"SELECT *"+inner+" GROUP BY j1.k;"}),"error: * cannot be used with GROUP BY",1);
  }
  // the lint (DESIGN_NOTES section 63, stage 1): findings are read from lint::report; evaluation must not change with it on or off
  {
    namespace L=qtl::lint;
    auto codes=[&](const std::string &q){ L::clear_report(); run({q}); std::string c; for( auto const &d : L::report ){ c += d.code + " "; } return c; };
    L::enabled=true; L::clear_report();
    run({"CREATE TABLE ln1 ( n double, s varchare text, w double nominal, q varchare NOT arithmetic, d dubble, e double bogus, r varchare raw );"});
    std::string declared; for( auto const &d : L::report ){ declared += d.code + " "; }
    run({"INSERT INTO ln1 VALUES 1,'a',3,'x',5,6;","INSERT INTO ln1 VALUES 2,'b',4,'y',7,8;"});
    std::vector<std::pair<std::string,bool>> ls={
      {"CREATE TABLE: an unknown type is L5 and an unknown word is L7, a known word is silent",declared=="L5 L7 "},
      {"an unknown type is no longer added to is_numeric",qtl::is_numeric.count("dubble")==0 && qtl::is_numeric.size()==2},
      {"a number column plus 1 is silent",codes("SELECT n + 1 FROM ln1;")==""},
      {"a string column plus 1 is L2",codes("SELECT s + 1 FROM ln1;")=="L2 "},
      {"a string column in WHERE arithmetic is L2",codes("SELECT n FROM ln1 WHERE s * 2 > 3;")=="L2 "},
      {"a string column in GROUP BY arithmetic is L2",codes("SELECT COUNT(*) FROM ln1 GROUP BY s + 1;")=="L2 "},
      {"a quoted literal under + is L1",codes("SELECT '12' + 1 FROM ln1;")=="L1 "},
      {"a literal written as a number is silent",codes("SELECT 12 + 1 FROM ln1;")==""},
      {"unary minus on a string column is L2",codes("SELECT -s FROM ln1;")=="L2 "},
      {"a function that returns a string is a string",codes("SELECT NUMERIC_TO_STRING(n) + 1 FROM ln1;")=="L2 "},
      {"a function that returns a number is a number",codes("SELECT ROUND(n) + 1 FROM ln1;")==""},
      {"DELETE ... WHERE is read too",codes("DELETE FROM ln1 WHERE s + 1 > 99;")=="L2 "},
      {"a comparison with a quoted literal is not arithmetic",codes("SELECT n FROM ln1 WHERE s == 'a';")==""},
      {"an operand of unknown kind (the dubble column) is not reported",codes("SELECT n + d FROM ln1;")==""},
      {"a value taken from SET is a literal of unknown form: not reported",(run({"SET lv = 7;"}),codes("SELECT n + lv FROM ln1;")=="")},
      {"a varchare column declared raw holds any bytes: arithmetic on it is silent",codes("SELECT r + 1 FROM ln1;")==""},
      {"a varchare column with no word says nothing about its values: silent",codes("SELECT q + 1 FROM ln1;")==""},
      {"a varchare column declared text is characters: L2",codes("SELECT s + 1 FROM ln1;")=="L2 "},
      {"two findings in one expression are two reports",codes("SELECT s + s FROM ln1;")=="L2 L2 "},
    };
    // joins: the tables' declarations are laid side by side (table k's column c is column offset(k)+c). lt1 has two columns and lt2 two, so a
    // wrong offset reads the wrong table's declaration: lt2.note (wide column 3) would be lt1's number column 1... or past the end
    run({"CREATE TABLE lt1 ( id double, name varchare text );","CREATE TABLE lt2 ( note varchare text, v double );","CREATE TABLE lt3 ( z varchare raw, y varchare );",
         "INSERT INTO lt1 VALUES 1,'a';","INSERT INTO lt2 VALUES 'p',1;","INSERT INTO lt3 VALUES 'q',2;"});
    const std::string jn=" FROM lt1 JOIN lt2 ON lt1.id == lt2.v";
    ls.push_back({"join: a text column of the first table plus 1 is L2",codes("SELECT lt1.name + 1"+jn+";")=="L2 "});
    ls.push_back({"join: a text column of the SECOND table plus 1 is L2 (offset)",codes("SELECT lt2.note + 1"+jn+";")=="L2 "});
    ls.push_back({"join: a number column of the second table plus 1 is silent (offset)",codes("SELECT lt2.v + 1"+jn+";")==""});
    ls.push_back({"join: a number column of the first table plus 1 is silent",codes("SELECT lt1.id + 1"+jn+";")==""});
    ls.push_back({"join: WHERE is read",codes("SELECT lt1.id"+jn+" WHERE lt2.note * 2 > 3;")=="L2 "});
    ls.push_back({"join: ON is read",codes("SELECT lt1.id FROM lt1 JOIN lt2 ON lt1.name + 1 == lt2.v;")=="L2 "});
    ls.push_back({"join: GROUP BY is read",codes("SELECT COUNT(*)"+jn+" GROUP BY lt2.note + 1;")=="L2 "});
    ls.push_back({"join: a self join reads the same declarations at both offsets",codes("SELECT x.name + 1, y.name + 1 FROM lt1 x JOIN lt1 y ON x.id == y.id;")=="L2 L2 "});
    ls.push_back({"join: raw and a bare varchare are silent",codes("SELECT lt3.z + 1, lt3.y + 1 FROM lt3 JOIN lt1 ON lt3.y == lt1.id;")==""});
    ls.push_back({"join: the message reads as written",(codes("SELECT lt1.name + 1"+jn+";"), L::report.size()==1 && L::report[0].text=="lt1.name+1")});
    // printing as written: a literal the program built (a value taken from SET) takes its form from where it sits
    {
      using qtl::op; using E=qtl::expr;
      auto col=[](const char *i){ return E(op::column,std::string(i)); };
      auto built=[](const qtl::interval &v){ return E(op::lit,v); };
      const std::string under_plus=L::natural_text(E(op::plus,{col("1"),built(qtl::interval(7.0))}),"ln1");
      const std::string beside_text=L::natural_text(E(op::equal_to,{col("2"),built(qtl::interval(lex::string(std::string("ab"))))}),"ln1");
      const std::string beside_unknown=L::natural_text(E(op::equal_to,{col("3"),built(qtl::interval(7.0))}),"ln1");     // column 3 is `w double nominal`: a number
      const std::string beside_nothing=L::natural_text(E(op::equal_to,{col("9"),built(qtl::interval(7.0))}),"ln1");     // no such column: unknown, so bytes
      ls.push_back({"a built literal under + prints as a number",under_plus=="1_col+7"});
      ls.push_back({"a built literal beside a column declared text prints as a string",beside_text=="2_col=='ab'"});
      ls.push_back({"a built literal beside a number column prints as a number",beside_unknown=="3_col==7"});
      ls.push_back({"a built literal beside a column of unknown kind prints as bytes, as it always did",beside_nothing==E(op::equal_to,{col("9"),built(qtl::interval(7.0))}).stringify()});
    }
    // the operands that could not be checked are counted
    L::clear_report(); run({"SELECT n + d, n + lv FROM ln1;"});
    ls.push_back({"unchecked operands are counted, not passed",L::unchecked==2 && L::checked==2 && L::report.empty()});
    // results do not depend on the lint
    L::enabled=false; L::clear_report();
    const std::string off=run({"SELECT n, s, n + 1 FROM ln1 WHERE n > 0;"}), off_codes=codes("SELECT s + 1 FROM ln1;");
    L::enabled=true; L::clear_report();
    const std::string on=run({"SELECT n, s, n + 1 FROM ln1 WHERE n > 0;"});
    ls.push_back({"with the lint off nothing is reported",off_codes==""});
    ls.push_back({"a query gives the same output with the lint on and off",on==off && !on.empty()});
    // SET LINT = 1 / 0
    L::enabled=false; run({"SET LINT = 1;"}); const bool turned_on=L::enabled; run({"SET LINT = 0;"}); const bool turned_off=!L::enabled;
    ls.push_back({"SET LINT = 1 turns the lint on and SET LINT = 0 off",turned_on && turned_off});
    for( auto const &c : ls ){ if( !c.second ){ ++failures; std::cerr << "statement test FAIL: lint: " << c.first << "\n"; } }
    L::enabled=false; L::clear_report(); L::tables.clear();
  }
  qtl::store::root.clear();
  qtl::symtab=symtab0;
  qtl::valtab=valtab0;
  assert(failures==0);
  std::cerr << "statement tests PASSED\n";
}
int main(int argc, char *argv[]){
  // DTREE_NO_SELFTEST (set by the makefile for the corpus generation and the corpus replay, which run this binary a second and third time): the self-test above runs in the plain run; repeating it is 5 minutes each
  if( !std::getenv("DTREE_NO_SELFTEST") ){ statement_tests(); }
if( argc==1 || argv [1][0] == '<' ){
  std::ifstream in;
  std::streambuf *cinbuf;
  if( argc>1 && argv[1][0] == '<' ){
    in = std::ifstream(argv[1][1]?argv[1]+1:argv[2]);
    cinbuf = std::cin.rdbuf(); 
    std::cin.rdbuf(in.rdbuf()); //redirect std::cin
  }
  qtl::file.get("sql.dat");
  int tellg=0; 
 std::string i;
 while( std::cin.good() /* && tellg<1000*/ ){
   std::getline(std::cin, i);
   TRACE( std::cout << i << '\n'; )
     i += '\n';
   parse_test(i);
   //   qtl::store::root.save("sql.test.dat");
  }
 qtl::file.save("sql.dat");
  std::cout << "test passed\n";
  //  qtl::dictionary.clear();
  qtl::valtab.clear();
  exit(0);
 }
 if( std::strcmp(argv[1],"dict")==0 ){
   //std::cout << "\"++\"\n";
   //std::cout << "\"--\"\n";
   exit(0);
 }
 // std::cout << "SET a=1,b=2,c=a+b;\n";
 // std::cout << "SELECT a,b FROM table WHERE x<3\n";
 // std::cout << " INSERT INTO  bar VALUES 1,2,3,'foo' ; SET a=1,b=2; DELETE FROM table WHERE a==b;  SELECT * FROM X ;\n";
  std::cout << "INSERT INTO  bar VALUES 3,2,1,'foo' ; "
            << "SET a=1,b=2,c=a+b; "
            << "INSERT INTO  bar VALUES a,b,c,'abc' ; "
            << "INSERT INTO  bar VALUES 2,4,8,'del' ; "
            << " SELECT col1+col2, col4  FROM bar WHERE col1+col2<=col3 ;"
            << "DELETE  FROM bar WHERE col4='del' ;"
            << " SELECT col1+col2, col4  FROM bar WHERE col1+col2<=col3 ;"
            << "\n";

 }
#endif

