 #include "interval.h"
#include "tree.h"
#define BOOST_SPIRIT_X3_DEBUG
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

namespace qtl{
  namespace x3 = boost::spirit::x3;
  using x3::int_;
  using x3::long_;
  using x3::char_;
  using x3::lit;
  using x3::double_;
  using x3::_pass;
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

  //  x3::rule<struct _, 
  //    std::tuple<std::string, int>
  //   >
	static const auto digit=char_('0','9');
	static const auto digitx=char_("0123456789abcdefABCDEF");
	static const auto digito=char_('0','7');
	static const auto digitb=char_('0','1');
        static const auto digits =+(digit  >> *( char('\'') >> *digit ) );
        static const auto digitsx=+(digitx >> *( char('\'') >> *digitx ) );
        static const auto digitso=+(digito >> *( char('\'') >> *digito ) );
        static const auto digitsb=+(digitb >> *( char('\'') >> *digitb ) );
	static const auto d_num=(char_('.') >> digits) | (digits >> -( char_('.') >> -digits ) );
	//	static const auto e_num=d_num >> -( char_("eE") >> -char_("+-") >>  digits );
	// must start like a number: double_ alone also reads "inf" and "nan", which
	// split names such as info or nancy
	// The text of a decimal literal is converted exactly by number::sem, so this only has to
	// recognise it; double_ also rejected anything outside the range of a double (1e309), which the
	// number type holds up to 1e6144 and above that as the overflow code.
	static const auto e_digits=+digit;
	static const auto e_mantissa=(char_('.') >> e_digits) | (e_digits >> -(char_('.') >> *digit));
	static const auto e_num=&(-char_("+-") >> char_("0-9.")) >> -char_("+-") >> e_mantissa >> -(char_("eE") >> -char_("+-") >> e_digits);
	//	static const auto x_num=char_('0')>>char_("xX")>>digitsx;
	static const auto x_num=(char_('0')>>char_("xX"))>hex;
	//	static const auto o_num=char_('0')>>             digitso;
	static const auto o_num=char_('0')>>             oct;
	//	static const auto b_num=char_('0')>>char_("bB")>digitsb;
	static const auto b_num=(char_('0')>>char_("bB"))>bin;
	static const auto to_string=[](auto& ctx){ _val(ctx)=std::string(_attr(ctx).begin(),_attr(ctx).end()); };
	static const auto copy_attr=[](auto& ctx){ _val(ctx)=_attr(ctx); };

#define as_string( p ) 	( x3::rule<struct as_string, std::string>{}= ( raw[ p ] [ to_string ] ) )
//#define copy_expr( p ) 	( x3::rule<struct _, qtl::expr>{}= ( p [ copy_attr ] ) )
#define copy_expr( p ) 	( p [ copy_attr ] )
#define TYPENAME(t) boost::core::demangle(std::string(typeid(t).name()).c_str())

using expr_rule_t = x3::rule<struct expr_rule, qtl::expr>;
static auto const num_rule=x3::rule<struct num_rule, qtl::expr>{} = 
	 (x3::rule<struct int_rule,  boost::fusion::deque<std::string, int>>{}=
        (as_string( x_num ) >> attr(16))
      | (as_string( b_num ) >> attr( 2))
      | (as_string( o_num ) >> attr( 8))
      | (as_string( e_num ) >> attr( 0))
	) [ ([](auto& ctx){
	       NOTRACE(	  std::cerr << "num_rule "<< __PRETTY_FUNCTION__ << "\n"; )
	       //	  std::cout << "type(ctx): " << qtl::type_name<decltype(ctx)>() << "\n";
	       NOTRACE( std::cout << "type(_attr): " <<  qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	       NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	       //    	  std::cout << "_where:" <<  _where(ctx) << "\n";
	       //    	  std::cout << "_attr:" <<  _attr(ctx) << "\n";
	       //	  _val(ctx)=lex::number(lex::number::sem(std::string( boost::fusion::at_c<0>(_attr(ctx)).begin(),boost::fusion::at_c<0>(_attr(ctx)).end())));
	       NOTRACE( std::cerr << "string=" << std::string( boost::fusion::at_c<0>(_attr(ctx)).begin(),boost::fusion::at_c<0>(_attr(ctx)).end()) << '\n'; )
	       NOTRACE( std::cerr << "sem=" << lex::number::sem(std::string( boost::fusion::at_c<0>(_attr(ctx)).begin(),boost::fusion::at_c<0>(_attr(ctx)).end())) << "\n"; )
	       NOTRACE({
		   //		   auto e=qtl::expr(qtl::operation(qtl::op::lit,qtl::interval(lex::number::sem(std::string( boost::fusion::at_c<0>(_attr(ctx)).begin(),boost::fusion::at_c<0>(_attr(ctx)).end())))));
		   // error: no matching conversion for functional-style cast from 'qtl::operation<basic_interval<number, void> >' (aka 'qtl::operation<qtl::basic_interval<lex::number, void> >') to 'qtl::expr' (aka 'tree<operation<basic_interval<lex::number> > >')
		   qtl::expr e;
		   std::cerr << "expr=" << e << "\n";
		   _val(ctx)=e;
		   std::cerr << __LINE__ << "\n";
                   NOTRACE( std::cerr << "_val=" << _val(ctx) << "\n"; )
		 })
	       {
	         const std::string text(boost::fusion::at_c<0>(_attr(ctx)).begin(),boost::fusion::at_c<0>(_attr(ctx)).end());
	         const lex::number::sem value(text);
	         // storage holds exponents from about -6175 to 6144; beyond them a literal would be stored
	         // as the overflow code or as 0, which is a different number: reject it
	         if( !value.fits() ){
	           std::cout << "error: number out of range: " << text << "\n";
	           _pass(ctx)=false;
	           return;
	         }
	       }
	       _val(ctx)=qtl::expr(
                           qtl::operation(
                             qtl::op::lit,
                             qtl::interval(
                                lex::number::sem(
                                  std::string(
                                    boost::fusion::at_c<0>(_attr(ctx)).begin(),boost::fusion::at_c<0>(_attr(ctx)).end()
                                  )
                                )
                             )
                          )
                );
		_val(ctx).written_form=1;                 // written as a number (the lint reads it)
		NOTRACE( std::cerr << "_val=" << _val(ctx) << "\n"; )
	 }) ] ;

	  static auto qchar_rule=x3::rule<struct as_string, std::string>{}=( as_string( (!char_("\\'")>>char_) | (char('\\') >> char_) ) )[
     ([](auto& ctx){
       NOTRACE(  std::cerr << "qchar_rule "<< "\n"; )
       //TRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
       NOTRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
    // boost::variant<boost::detail::variant::over_sequence<boost::mpl::l_item<mpl_::long_<2l>, char, boost::mpl::l_item<mpl_::long_<1l>, char, boost::mpl::l_end> > > >
       NOTRACE( std::cout << std::string(_attr(ctx).begin(),_attr(ctx).end()) << '\n'; );

#if 0
       TRACE( std::cerr << "which(): " << _attr(ctx).which() << "\n"; )
       TRACE( std::cerr << "type(get<>()): " <<
        qtl::type_name<decltype(
          boost::get< 
               boost::detail::variant::over_sequence<boost::mpl::l_item<mpl_::long_<2l>, char, boost::mpl::l_item<mpl_::long_<1l>, char, boost::mpl::l_end>  > >
          >(_attr(ctx)) 
        )>() << '\n'; )
	//      boost::detail::variant::over_sequence<boost::mpl::l_item<mpl_::long_<2l>, char, boost::mpl::l_item<mpl_::long_<1l>, char, boost::mpl::l_end> > >
#else
       NOTRACE( std::cout << std::string(_attr(ctx).begin(),_attr(ctx).end()) << '\n'; );
#endif
        if( _attr(ctx).size()>1 ){
          using namespace std::string_literals;
	  switch(  _attr(ctx)[1] ){
	    case '0':{  _val(ctx)="\0"s; };break;
	    case 'Z':{  _val(ctx)="\032"s; };break;
	    case 'b':{  _val(ctx)="\b"s; };break;
	    case 'n':{  _val(ctx)="\n"s; };break;
	    case 'r':{  _val(ctx)="\r"s; };break;
	    case 't':{  _val(ctx)="\t"s; };break;
	    case '%':case '_':{  _val(ctx)=_attr(ctx); };break;
	    default:{ _val(ctx)=_attr(ctx)[1]; };break;
          }
        }else{
	  _val(ctx)=std::string(1,_attr(ctx)[0]);
        }
})];
 
	  static auto const quoted_lit_rule=expr_rule_t{}=
    (+( lexeme[lit("'") > *qchar_rule > lit("'")] ) )[
 ([](auto& ctx){
       NOTRACE( std::cerr << "quoted_lit_rule "<< "\n"; )
       NOTRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
       NOTRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
       std::string s;
       for( auto v:_attr(ctx) ){
	 for( auto x:v ){ 
	 	 s += x;
         }
       }
       NOTRACE( std::cerr << "s=" << qtl::visible(s) << '\n'; )
       NOTRACE( std::cerr << "lex::string=" << lex::string(s) << '\n'; )
       NOTRACE( std::cerr << "(std::string) lex::string=" << qtl::visible((std::string)lex::string(s)) << '\n'; )
       NOTRACE( std::cerr << "number(lex::string).raw=" << lex::number(lex::string(s)).raw() << '\n'; )
       NOTRACE( std::cerr << "(std::string)number(lex::string).raw=" << qtl::visible((std::string)lex::number(lex::string(s)).raw()) << '\n'; )
       _val(ctx)=expr(op::lit,interval(lex::string(s)));
       _val(ctx).written_form=2;                     // written in quotes (the lint reads it)
       NOTRACE( std::cerr << "_val(ctx)=" << _val(ctx) << '\n'; )
  })
   ]
 ;
      // "..."_s: a double-quoted C++ string of ENCODED bytes (what stringify() and stringify_portable() print). The suffix is required: a double-quoted word without it is a name, as before. The escapes are C++'s
      // (\\ \" \n ... octal of up to three digits, \xHH...).
      static auto const dq_lit_rule=expr_rule_t{}=
        ( x3::raw[ x3::lexeme[ x3::lit('"') >> *( (x3::lit('\\') >> x3::char_) | (x3::char_ - x3::char_("\"\\")) ) >> x3::lit('"') ] ] >> x3::lit("_s") )[ ([](auto& ctx){
            std::string raw(_attr(ctx).begin(), _attr(ctx).end()); std::string out;
            for( std::size_t i = 1; i + 1 < raw.size(); ++i ){
              if( raw[i] != '\\' ){ out += raw[i]; continue; }
              const char c = raw[++i];
              switch( c ){
              case 'n': out += '\n'; break; case 't': out += '\t'; break; case 'r': out += '\r'; break; case 'a': out += '\a'; break; case 'b': out += '\b'; break;
              case 'f': out += '\f'; break; case 'v': out += '\v'; break;
              case 'x':{ unsigned v = 0; while( i + 1 < raw.size() - 1 && std::isxdigit((unsigned char)raw[i + 1]) ){ const char h = raw[++i]; v = v * 16 + (h <= '9' ? h - '0' : (h | 32) - 'a' + 10); } out += (char)v; } break;
              default:
                if( c >= '0' && c <= '7' ){ unsigned v = c - '0'; int n = 1; while( n < 3 && i + 1 < raw.size() - 1 && raw[i + 1] >= '0' && raw[i + 1] <= '7' ){ v = v * 8 + (raw[++i] - '0'); ++n; } out += (char)v; }
                else{ out += c; }
              }
            }
            _val(ctx) = expr(op::lit, interval(lex::scalar(lex::raw(out))));
        } ) ];
      // N_column: the column N (the C++ literal qtl::literals::operator""_column, and what stringify_portable() prints)
      static auto const ucol_rule=expr_rule_t{}=
        ( x3::lexeme[ +x3::char_("0-9") >> x3::lit("_column") >> !(x3::alnum | x3::char_("_.")) ] )[ ([](auto& ctx){ _val(ctx) = qtl::expr(op::column, std::string(_attr(ctx).begin(), _attr(ctx).end())); } ) ];
      static auto const lit_rule=expr_rule_t{} = ((dq_lit_rule|num_rule|quoted_lit_rule)/**/>>-(lit("_s")|lit("_d"))/**/)
#if 0
      [([](auto& ctx){
	TRACE( std::cerr << "lit_rule "<< "\n"; )
	TRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	TRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 _val(ctx)= boost::get<
	 qtl::expr
	 >(_attr(ctx));
	  })]
#endif
    ;

 static auto const id_char= (alnum|char_("_.") );

 //static x3::rule<struct _, qtl::expr> const expr_rule;
 static expr_rule_t const expr_rule;

#if 0
#else
 static auto const list_rule=
   x3::rule<struct list_rule, std::vector<qtl::expr>>{}=
   (-(expr_rule % lit(",")))
     [ ([](auto& ctx){
		NOTRACE(	  std::cerr << "list_rule " << "\n"; )
		NOTRACE( std::cout << "type(_attr): " <<  qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
		NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
		//TRACE(  std::cout << "_val=" << _val(ctx) << '\n'; )
		//		TRACE(  std::cout << "_attr=" << _attr(ctx) << '\n'; )
		if( _attr(ctx) ){
  		  _val(ctx)=*_attr(ctx);
                }else{ 
		  _val(ctx)={};
                }
		// TRACE(  std::cout << "_val=" << _val(ctx) << '\n'; )
     })]
   ;

 // the arguments of a call: a list, or a lone * (COUNT(*)), which is the empty list: the call has no argument
 static auto const args_rule=
   x3::rule<struct args_rule, std::vector<qtl::expr>>{}=
   ( (lit("*") >> x3::attr(std::vector<qtl::expr>{})) | list_rule );

 static auto const name_rule=
   as_string( lexeme[(lit("x::x")>>!id_char) | lit("?") | (alpha >> *id_char) | (char_('"') > *(char_ - char_('"')) > char_('"'))]  );

 static auto const col_rule=expr_rule_t{} = 
   (lit("column") >> lit("(") >> digits >> lit(")") )[ ([](auto& ctx){ 
       using boost::fusion::at_c;
	 NOTRACE( std::cerr << "col_rule " << "\n"; )
  	 NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
         NOTRACE( std::cout << "type(_attr): " <<  qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	 NOTRACE( std::cerr << _attr(ctx).size() << "\n"; )
       std::string c;
         NOTRACE( std::cout << "at_c<0>(_attr[0])=" << at_c<0>(_attr(ctx)[0]) << "\n"; )
       for( auto x:_attr(ctx) ){
         NOTRACE( std::cout << qtl::type_name<decltype(x)>()  << "\n"; )
	 NOTRACE( std::cout << qtl::type_name<decltype(at_c<0>(x))>()  << "\n"; )
	 NOTRACE( std::cout << at_c<0>(x) << "\n"; )
         c.push_back(at_c<0>(x));
       }
         _val(ctx)=qtl::expr(op::column,c);
	 NOTRACE( std::cerr << "_val=" << _val(ctx) << "\n"; )
   }) ];

        static inline struct {
	   std::set<std::string> symbols;
	   std::string name;
         } name_space;

 static auto const id_rule=expr_rule_t{} = 
   //   (name_rule >> -( lit("(") >>  expr_rule  /* >> (expr_rule % lit(",")) */ >> lit(")") ) )[ ([](auto& ctx){ 
     (name_rule >> -( lit("(") >  args_rule >  lit(")") ) )[ ([](auto& ctx){ 
       using boost::fusion::at_c;
		TRACE(	  std::cerr << "id_rule " << "\n"; )
		NOTRACE( std::cout << "type(_attr): " <<  qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
		NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
                NOTRACE( std::cout << "at_c<0>:" << qtl::type_name<decltype( at_c<0>(_attr(ctx)) )>() << "\n"; )
           	NOTRACE( std::cout << "at_c<1>:" << qtl::type_name<decltype( at_c<1>(_attr(ctx)) )>() << "\n"; )
       if(  at_c<1>(_attr(ctx)) ){
	 NOTRACE( std::cout << "type(*at_c<1>) " << qtl::type_name<decltype( *at_c<1>(_attr(ctx)) )>() << "\n"; )
         NOTRACE( std::cout << "at_c<1>.size()=" <<  at_c<1>(_attr(ctx))->size() << "\n"; )
	   _val(ctx)=qtl::expr(qtl::operation(qtl::op::function,at_c<0>(_attr(ctx))),*at_c<1>(_attr(ctx)));
       }else{
          _val(ctx)=qtl::expr(qtl::op::name,at_c<0>(_attr(ctx)));
       }
       NOTRACE( std::cerr << "_val=" << _val(ctx) << "\n"; )
	}) ];
#endif

#if 1
 static auto const atom_rule=
   expr_rule_t{}=
   (col_rule | ucol_rule | lit_rule | id_rule | '(' > expr_rule > ')')
#if 0
  [ ([](auto& ctx){
	 NOTRACE( std::cerr << "atom_rule " << __LINE__ << "\n"; )
	 NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	  using boost::fusion::at_c;
	 //	 TRACE( std::cout << "at_c<0>:" << qtl::type_name<decltype( at_c<0>(_attr(ctx)) )>() << "\n"; )
	 //	TRACE( std::cout << "at_c<1>:" << qtl::type_name<decltype( at_c<1>(_attr(ctx)) )>() << "\n"; )
#if 1
	 _val(ctx)= boost::get<
	 qtl::expr
	 >(_attr(ctx));
#endif
	 
	}) ]
#endif
   ;
#endif

static expr fold(enum op o, const std::vector<expr> &v){
       expr e(o,v);
       for( auto x:v ){
         if( !x.cachevalue ){ return e; }
       }
       NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << (int)o << ")\n"; )
	 return expr(o,e.eval(),v);
}

 static x3::rule<struct fact_rule, qtl::expr> const fact_rule;
 static auto const fact_def=
   fact_rule=atom_rule >> (lit('!')[ ([](auto& ctx){
       //             _val(ctx)=qtl::expr(qtl::op::fact,_attr(ctx));
	 }) ]);

#if 0
 static auto const neg_rule=expr_rule_t{}=atom_rule[ 
	    ([](auto& ctx){
	      //    _val(ctx)=_attr(ctx);
	      //	     _val(ctx)=(qtl::expr)_attr(ctx);
	 NOTRACE( std::cerr << "neg_rule::atom " << __LINE__ << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cerr << "attr=" << _attr(ctx)<< "\n"; )
	 NOTRACE( std::cerr << "val=" << _val(ctx)<< "\n"; )
	 _val(ctx)=_attr(ctx);
      } ) ]
        | (lit('-') >> atom_rule)[ 
//      | (lit('-') >> neg_rule)[ 
      ([](auto& ctx){
		      NOTRACE( std::cerr << "neg_rule::- " << __LINE__ << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
			  NOTRACE( std::cerr << "attr=" << _attr(ctx)<< "\n"; )
			  NOTRACE( std::cerr << "val=" << _val(ctx)<< "\n"; )
		      //		     qtl::expr a=_attr(ctx);
		      //    	                 TRACE( std::cerr << "a=" << a << "\n"; )
		      qtl::expr v=_attr(ctx);
		       NOTRACE( std::cerr << "v=" << v << "\n"; )
//		      qtl::expr n=qtl::expr(qtl::op::negate,{{v}});
//		      _val(ctx)=n;
                      _val(ctx)= fold(qtl::op::negate,{{v}});
		      NOTRACE( std::cerr << "val=" << _val(ctx)<< "\n"; )
		      //		     _val(ctx)=_attr(ctx);
		      //  TRACE( std::cerr << "val=" << _val(ctx)<< "\n"; )
      } ) ]
 ;
#else
 static auto const neg_count=x3::rule<struct neg_count, int>{}=
   (*char_('-'))[
	       ([](auto& ctx){
         NOTRACE( std::cerr << "neg_count " << __LINE__ << "\n"; )
        NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	NOTRACE( std::cout << "_attr=" << _attr(ctx) << "\n"; )
	 NOTRACE( std::cout << "_attr.size=" << _attr(ctx).size() << "\n"; )
	 //	 _val(ctx)=expr(op::lit,_attr(ctx).size());
	  _val(ctx)=_attr(ctx).size();
		})
	       ];
   static auto const plus_count=x3::rule<struct plus_count, std::pair<char,int>>{}=
   (+char_('+'))[
	       ([](auto& ctx){
         NOTRACE( std::cerr << "neg_count " << __LINE__ << "\n"; )
        NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	NOTRACE( std::cout << "_attr=" << _attr(ctx) << "\n"; )
	 NOTRACE( std::cout << "_attr.size=" << _attr(ctx).size() << "\n"; )
	 //	 _val(ctx)=expr(op::lit,_attr(ctx).size());
	 _val(ctx)={_attr(ctx).size(),'+'};
		})
	       ];
#undef PRE_PAIR
#ifdef PRE_PAIR
   static auto const minus_count=x3::rule<struct minus_count, std::pair<int,char>>{}=
#else
   static auto const minus_count=x3::rule<struct minus_count, int>{}=
#endif
   (+char_('-'))[
	       ([](auto& ctx){
         NOTRACE( std::cerr << "neg_count " << __LINE__ << "\n"; )
        NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	NOTRACE( std::cout << "_attr=" << _attr(ctx) << "\n"; )
	 NOTRACE( std::cout << "_attr.size=" << _attr(ctx).size() << "\n"; )
	 //	 _val(ctx)=expr(op::lit,_attr(ctx).size());
#ifdef PRE_PAIR	 
	 _val(ctx)={_attr(ctx).size(),'-'};
#else
	 _val(ctx)=attr(ctx).size();
#endif
		})
	       ];

template<char C>
#ifdef PRE_PAIR
  //  static auto const char_count=x3::rule<struct minus_count, std::pair<int,char>>{}=
  static auto const char_count=x3::rule<struct minus_count, std::pair<char,int>>{}=
#else
   static auto const char_count=x3::rule<struct minus_count, int>{}=
#endif
   (+char_(C))[
	       ([](auto& ctx){
         NOTRACE( std::cerr << "neg_count " << __LINE__ << "\n"; )
        NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	NOTRACE( std::cout << "_attr=" << _attr(ctx) << "\n"; )
	 NOTRACE( std::cout << "_attr.size=" << _attr(ctx).size() << "\n"; )
	 //	 _val(ctx)=expr(op::lit,_attr(ctx).size());
#ifdef PRE_PAIR	 
	 //	 _val(ctx)={_attr(ctx).size(),C};
	 _val(ctx)={C,_attr(ctx).size()};
#else
	 _val(ctx)=_attr(ctx).size();
#endif
		})
	       ];


   static auto const pre_count=//x3::rule<struct pre_count, std::vector<std::pair<int,char>>>{}=
	//   static auto const pre_count=x3::rule<struct pre_count, std::vector<std::pair<char,int>>>{}=
#ifdef PRE_PAIR
     (*(plus_count|minus_count))
#else
     (*( (char_count<'-'> >> attr('-')) | (char_count<'+'> >> attr('+')) ) )
       //     (*( (attr('-') >> char_count<'-'>) | ( attr('+') >>char_count<'+'>) ) )
#endif
;

   static auto const pre_rule=expr_rule_t{}=(
   (
#if 0
    neg_count >> atom_rule
#else
    pre_count >> atom_rule
#endif
   )[ 
     ([](auto& ctx){
       using boost::fusion::at_c;
        NOTRACE( std::cerr << "pre_rule " << __LINE__ << "\n"; )
        NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
#if 0
       if( at_c<0>(_attr(ctx))&1 ){
         _val(ctx)=fold(op::negate,{{at_c<1>(_attr(ctx))}});
       }else{
         _val(ctx)=at_c<1>(_attr(ctx));
       }
#else
       NOTRACE( std::cerr << "at_c<0>(_attr).size()=" << at_c<0>(_attr(ctx)).size() << "\n"; )
       if( at_c<0>(_attr(ctx)).size()==0 ){
         _val(ctx)=at_c<1>(_attr(ctx));
       }else{
	 expr e=at_c<1>(_attr(ctx));
	 for (auto i : boost::adaptors::reverse(at_c<0>(_attr(ctx))) ){
	   NOTRACE( std::cout << "type(i): " <<  qtl::type_name<decltype(i)>() << '\n'; )
	   NOTRACE( std::cout << "type(i): " <<  qtl::type_name<decltype(i)>() << '\n'; )
	   NOTRACE( std::cout <<  qtl::type_name<decltype(  boost::get<boost::fusion::deque<int, char>>(i) )>() <<'\n'; )
	   NOTRACE( std::cout <<  qtl::type_name<decltype(  at_c<0>(boost::get<boost::fusion::deque<int, char>>(i)) )>() <<'\n'; )
	   NOTRACE( std::cout <<  at_c<0>(boost::get<boost::fusion::deque<int, char>>(i))  <<'\n'; )
	   NOTRACE( std::cout <<  qtl::type_name<decltype(  at_c<1>(boost::get<boost::fusion::deque<int, char>>(i)) )>() <<'\n'; )
	   NOTRACE( std::cout <<   at_c<1>(boost::get<boost::fusion::deque<int, char>>(i)) <<'\n'; )
	   switch(  at_c<1>(boost::get<boost::fusion::deque<int, char>>(i))){
           case '-':{ 
	     if( at_c<0>(boost::get<boost::fusion::deque<int, char>>(i))&1 ){
                    e=fold(op::negate,{{e}});
	     }
	   };break;
           case '+':{};break;
	     //	   devault:{ std::cerr << "unknown prefix" << i.second << '\n'; }
	   }
	 }
	 _val(ctx)=e;
       }
#endif
  } ) ]
);

   //   static const auto neg_count_atom_rule= x3::rule<struct neg_atom, std::tuple<int,expr>>()=  neg_count >> atom_rule;

   static auto const neg_rule=expr_rule_t{}=(
   (
    neg_count >> atom_rule
   )[ 
     ([](auto& ctx){
       using boost::fusion::at_c;

       if( at_c<0>(_attr(ctx))&1 ){
         _val(ctx)=fold(op::negate,{{at_c<1>(_attr(ctx))}});
       }else{
         _val(ctx)=at_c<1>(_attr(ctx));
       }
  } ) ]
);
#endif

 // `a ^ b`: exponentiation (the table's pow row: right associative, tighter than * and /, looser than a prefix minus, so -a^b is (-a)^b). It had no syntax before 2027-01-01; only POW(a,b) (DESIGN_NOTES 77).
 static auto const pow_rule=expr_rule_t{}=
   (pre_rule > *( x3::lit('^') > pre_rule ))
     [ ([](auto& ctx){
       using boost::fusion::at_c;
       auto const &rest = at_c<1>(_attr(ctx));
       if( rest.empty() ){ _val(ctx) = at_c<0>(_attr(ctx)); return; }
       std::vector<qtl::expr> v; v.push_back(at_c<0>(_attr(ctx))); for( auto const &x : rest ){ v.push_back(x); }
       qtl::expr e = v.back(); for( std::size_t i = v.size() - 1; i-- > 0; ){ e = qtl::expr(op::pow, {v[i], e}); }      // right associative: a^b^c is a^(b^c)
       _val(ctx) = e;
     } ) ];

 static auto const product_rule=expr_rule_t{}=
   //   (pre_rule >> *(char_("*/")>> pre_rule))
      (pow_rule > *(char_("*/")> pow_rule))
     [ ([](auto& ctx){ 	
     using boost::fusion::at_c;
	NOTRACE( std::cerr << "product_rule: " << __LINE__ << "\n"; )
      NOTRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
       NOTRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
     NOTRACE( std::cerr << "type(at<0>_attr): " << qtl::type_name<decltype(at_c<0>(_attr(ctx)))>() << "\n"; )
     NOTRACE( std::cerr << "type(at<1>_attr): " << qtl::type_name<decltype(at_c<1>(_attr(ctx)))>() << "\n"; )
     NOTRACE( std::cerr << "type((at<1>_attr)[0]): " << qtl::type_name<decltype((at_c<1>(_attr(ctx)))[0])>() << "\n"; )
     NOTRACE( std::cerr << "at<0>_attr= " << at_c<0>(_attr(ctx)) << "\n"; )
     NOTRACE( std::cerr << "at<1>_attr.size=" << at_c<1>(_attr(ctx)).size() << "\n"; )
	if( at_c<1>(_attr(ctx)).size() ){
	        qtl::expr e;
    	        std::vector<qtl::expr> a;
		a.reserve(  at_c<1>(_attr(ctx)).size()+1 );
		a.push_back( at_c<0>(_attr(ctx)));
		char o=at_c<0>(at_c<1>(_attr(ctx))[0]);
         	for( auto i: at_c<1>(_attr(ctx)) ){
		  if( at_c<0>(i) != o ){
//		    e=qtl::expr(o=='*'?op::multiplies:op::divides,a);
		    e=fold(o=='*'?op::multiplies:op::divides,a);
		    a={e};
		    o=at_c<0>(i);
		  }
		  a.push_back( at_c<1>(i) );
		}
//		_val(ctx)=qtl::expr(o=='*'?op::multiplies:op::divides,a);  
		_val(ctx)=fold(o=='*'?op::multiplies:op::divides,a);  
	}else{
	    _val(ctx) =  boost::fusion::at_c<0>(_attr(ctx));
	}
     NOTRACE( std::cerr << "_val=" <<  _val(ctx)  << '\n'; );
      } ) ]
     ;
 static auto const sum_rule=expr_rule_t{}=
   //   (product_rule >> *(char_("+-")>> product_rule))
      (product_rule > *( char_("+-")> product_rule) )
     [ ([](auto& ctx){ 	
     using boost::fusion::at_c;
	NOTRACE( std::cerr << "sum_rule: " << __LINE__ << "\n"; )
      NOTRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
       NOTRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
     NOTRACE( std::cerr << "type(at<0>_attr): " << qtl::type_name<decltype(at_c<0>(_attr(ctx)))>() << "\n"; )
     NOTRACE( std::cerr << "type(at<1>_attr): " << qtl::type_name<decltype(at_c<1>(_attr(ctx)))>() << "\n"; )
     NOTRACE( std::cerr << "type((at<1>_attr)[0]): " << qtl::type_name<decltype((at_c<1>(_attr(ctx)))[0])>() << "\n"; )
     NOTRACE( std::cerr << "at<0>_attr= " << at_c<0>(_attr(ctx)) << "\n"; )
     NOTRACE( std::cerr << "at<1>_attr.size=" << at_c<1>(_attr(ctx)).size() << "\n"; )
	if( at_c<1>(_attr(ctx)).size() ){
	        qtl::expr e;
    	        std::vector<qtl::expr> a;
		a.reserve(  at_c<1>(_attr(ctx)).size()+1 );
		a.push_back( at_c<0>(_attr(ctx)));
		char o=at_c<0>(at_c<1>(_attr(ctx))[0]);
         	for( auto i: at_c<1>(_attr(ctx)) ){
		  if( at_c<0>(i) != o ){
		    e = fold(o=='+'?op::plus:op::minus,a);
		    //e=qtl::expr(o=='+'?op::plus:op::minus,a);
		    a={e};
		    o=at_c<0>(i);
		  }
		  a.push_back( at_c<1>(i) );
		}
		//_val(ctx)=qtl::expr(o=='+'?op::plus:op::minus,a);  
                _val(ctx)=fold(o=='+'?op::plus:op::minus,a);  
	}else{
	    _val(ctx) =  boost::fusion::at_c<0>(_attr(ctx));
	}
     NOTRACE( std::cerr << "_val=" <<  _val(ctx)  << '\n'; );
      } ) ]
     ;


#define CMP_TABLE \
  X0("<=",less_equal) \
  X("<>",not_equal_to) \
  X("!=",not_equal_to) \
  X("=",equal_to) \
  X("==",equal_to) \
  X(">=",greater_equal) \
  X("<",less) \
  X(">",greater) \
//
static struct cmp_sym_ : x3::symbols<unsigned>
   {
     cmp_sym_()
       {
        add
#define X0(o,n) (o,(int)op::n)
#define X(o,n) X0(o,n)
 CMP_TABLE
#undef X0
#undef X
	  ;
       }

   }cmp_sym ;
using namespace std::string_literals;
#if 0
 static auto const cmp_op=
   ///*as_string*/
   // x3::rule<struct cmp_op,  boost::fusion::deque<std::string, enum op>>{}=
 (
#if 0
#define X0(o,n) (raw[lit(o)] >> attr(op::n))
#define X0(o,n) (as_string(lit(o)) >> attr(op::n))
#else
#define X0(o,n) (string(o) /* >> attr(op::n) */)
#endif
#define X(o,n) |X0(o,n)
CMP_TABLE
#undef X0
#undef X
  );
#else
 // Keyword comparison operators (SQL-style), table-driven like CMP_TABLE.
 // no_case[] requires the table entries to be lowercase.
 static struct kw_cmp_sym_ : x3::symbols<unsigned>
   {
     kw_cmp_sym_()
       {
        add
          ("search",(unsigned)(int)op::search)
          ("match",(unsigned)(int)op::match)
	  ;
       }
   }kw_cmp_sym ;
 // cmp_op keeps an explicit attribute type: X3 does not deduplicate identical
 // types in an alternative's attribute, so cmp_sym | keyword-table would
 // otherwise expose variant<unsigned,unsigned>; parsing into the rule's
 // declared unsigned collapses it.  lexeme[] keeps the phrase skipper from
 // running between the keyword and its word-boundary check, so
 // `col1 MATCH 123` parses while `MATCHES` stays an identifier.
 static x3::rule<struct cmp_op_tag, unsigned> const cmp_op{"cmp_op"};
 static auto const cmp_op_def =
     cmp_sym
   | x3::lexeme[ x3::no_case[kw_cmp_sym] >> !(alnum|lit('_')) ];
 BOOST_SPIRIT_DEFINE(cmp_op)
#endif
static auto const cmp_rule=expr_rule_t{}=
  ( 
   //   sum_rule >>
      sum_rule >
   -  
   *  
   (
     (
      cmp_op
     )
     > sum_rule
   )
 )
     [ ([](auto& ctx){ 	
     using boost::fusion::at_c;
       NOTRACE( std::cerr << "cmp_rule: " << __LINE__ << "\n"; )
      NOTRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
      NOTRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
     NOTRACE( std::cerr << "type(at<0>_attr): " << qtl::type_name<decltype(at_c<0>(_attr(ctx)))>() << "\n"; )
     NOTRACE( std::cerr << "type(at<1>_attr): " << qtl::type_name<decltype(at_c<1>(_attr(ctx)))>() << "\n"; )
     NOTRACE(  std::cerr << "at<1>(_attr).size()" << at_c<1>(_attr(ctx))->size() << "\n"; )
     NOTRACE(
        if( at_c<1>(_attr(ctx))->size()==2 ){
	  std::cerr << "(at_c<1>((*at_c<1>(_attr(ctx)))[0]))=" << at_c<1>((*at_c<1>(_attr(ctx)))[0]) << '\n';
	  std::cerr << "(at_c<1>((*at_c<1>(_attr(ctx)))[1]))=" << at_c<1>((*at_c<1>(_attr(ctx)))[1]) << '\n';
	  std::cerr << "(at_c<1>((*at_c<1>(_attr(ctx)))[0])).o=" << (int) at_c<1>((*at_c<1>(_attr(ctx)))[0]).o << '\n';
	  std::cerr << "(at_c<1>((*at_c<1>(_attr(ctx)))[0])).identifier=" <<  (bool)at_c<1>((*at_c<1>(_attr(ctx)))[0]).identifier << '\n';
 	  std::cerr << "*(at_c<1>((*at_c<1>(_attr(ctx)))[0])).identifier="     <<  *at_c<1>((*at_c<1>(_attr(ctx)))[0]).identifier << '\n';
	  std::cerr << "(at_c<1>((*at_c<1>(_attr(ctx)))[0])).identifier==x::x" << (*at_c<1>((*at_c<1>(_attr(ctx)))[0]).identifier=="x::x") << '\n';
	}
	  )
     static auto make_cmp_interval=[](auto &ctx,const interval &l,enum op cl, enum op cu, const interval &u){
	  NOTRACE( std::cerr << __LINE__ << '\n'; )
	  NOTRACE( std::cerr << (void*)&ctx << '\n'; )
	  NOTRACE(  std::cerr << "_val(ctx)=" << _val(ctx) << '\n'; )
		 boundary<lex::number> lb,ub;
		 if( cl == op::less ){
		   lb={l.u().value(),1};
		 }else if( cl == op::less_equal ){
		   lb={l.l().value(),-1};
                 }else{
		   std::cerr << "lower bound must be < or <=\n";
                 }
		 if( cu == op::less ){
		   ub={u.l().value(),-1};
		 }else if( cu == op::less_equal ){
		   ub={u.u().value(),1};
                 }else{
		   std::cerr << "upper bound must be < or <=\n";
                 }
	  NOTRACE( std::cerr << __LINE__ << '\n'; )
	  NOTRACE(  std::cerr << "lb=" << lb << '\n'; )
	  NOTRACE(  std::cerr << "ub=" << ub << '\n'; )
	  NOTRACE(  std::cerr << "interval=" << interval(lb,ub) << '\n'; )
	  NOTRACE(  std::cerr << "expr=" <<  expr(op::lit,interval(lb,ub)) << '\n'; )
	  NOTRACE(  std::cerr << "_val(ctx)=" << _val(ctx) << '\n'; )

  	  _val(ctx) =  expr(op::lit,interval(lb,ub));
	  NOTRACE(  std::cerr << "_val(ctx)=" << _val(ctx) << '\n'; ) // (x::x<1) && (x::x<=3)
	  NOTRACE( std::cerr << __LINE__ << '\n'; )
   };
	     if(  at_c<1>(_attr(ctx))->size()==0 ){
	       _val(ctx) = at_c<0>(_attr(ctx));
	     }else if( at_c<1>(_attr(ctx))->size()==2
		       && at_c<1>((*at_c<1>(_attr(ctx)))[0]).o==op::name
		       && at_c<1>((*at_c<1>(_attr(ctx)))[0]).identifier
                       && (*at_c<1>((*at_c<1>(_attr(ctx)))[0]).identifier=="x::x" || *at_c<1>((*at_c<1>(_attr(ctx)))[0]).identifier=="?" )
             ){ // () <? x::x <? () 
	       NOTRACE( std::cerr <<  __LINE__ << "\n"; )
#if 1
   	       if(  /* at_c<0>(_attr(ctx)).o==op::lit &&*/  at_c<0>(_attr(ctx)).cachevalue 
		    && /* at_c<1>((*at_c<1>(_attr(ctx)))[1]).o==op::lit && */  at_c<1>((*at_c<1>(_attr(ctx)))[1]).cachevalue
	       ){
	         make_cmp_interval(ctx, *at_c<0>(_attr(ctx)).cachevalue, (enum op)at_c<0>((*at_c<1>(_attr(ctx)))[0]),  (enum op)at_c<0>((*at_c<1>(_attr(ctx)))[1]),  *at_c<1>((*at_c<1>(_attr(ctx)))[1]).cachevalue );
               }else{
		 auto a=at_c<0>(_attr(ctx));
		 auto b=at_c<1>((*at_c<1>(_attr(ctx)))[1]);
		 switch( (enum op)at_c<0>((*at_c<1>(_attr(ctx)))[0]) ){
		 case op::less_equal: {};break;
		 case op::less: { 
		    if( /* a.o==op::lit  && */ a.cachevalue ){
		      a.cachevalue = interval(a.cachevalue->l(),a.cachevalue->l());
                    }else{
		      a = expr(op::complement,{{at_c<0>(_attr(ctx))}});
                    }
                 };break;
		 default: {
                      std::cerr << "lower bound must be < or <=\n";
                 };break;
		 }

		 switch( (enum op)at_c<0>((*at_c<1>(_attr(ctx)))[1]) ){
		 case op::less: {};break;
		 case op::less_equal: { 
		    if( /* b.o==op::lit  && */  b.cachevalue ){
		      b.cachevalue = {b.cachevalue->u(),b.cachevalue->u()};
                    }else{
		      b = expr(op::complement,{{b}});
                    }
                 };break;
		 default: {
                      std::cerr << "upper bound must be < or <=\n";
                 };break;
		 }
		 _val(ctx) = expr(op::interval,{a,b});
		 NOTRACE( std::cout << __LINE__ << '\n'; )
               }
#else
	       auto a=at_c<0>(_attr(ctx)).eval();
	       auto b=at_c<1>((*at_c<1>(_attr(ctx)))[1]).eval();
	       NOTRACE( std::cout << "a=" << a << '\n'; )
	       NOTRACE( std::cout << "b=" << b << '\n'; )
	       make_cmp_interval(ctx, a, (enum op)at_c<0>((*at_c<1>(_attr(ctx)))[0]),  (enum op)at_c<0>((*at_c<1>(_attr(ctx)))[1]),  b );
#endif
	     }else if(  at_c<1>(_attr(ctx))->size()==1 ){
	       if( at_c<0>(_attr(ctx)).o==op::name && at_c<0>(_attr(ctx)).identifier
		   && (at_c<0>(_attr(ctx)).identifier=="x::x" ||at_c<0>(_attr(ctx)).identifier=="?")
               ){  // x::x <? (expr)
  	         NOTRACE( std::cerr <<  __LINE__ << "\n"; )
		 if( at_c<1>((*at_c<1>(_attr(ctx)))[0]).cachevalue ){ }
		 auto a=at_c<1>((*at_c<1>(_attr(ctx)))[0]).eval();
		 NOTRACE( std::cerr <<  __LINE__ << "\n"; )
		   switch( at_c<0>((*at_c<1>(_attr(ctx)))[0]) ){
		   case (int)op::equal_to:{ _val(ctx) = expr(op::lit,a); };break;
		   case (int)op::not_equal_to:{
		     _val(ctx) = expr(op::lit,interval(a.u(),a.l()));
                   };break;
		   // x::x > a, x::x >= a: a is the LOWER bound
		   case (int)op::greater:{ make_cmp_interval(ctx, a, op::less, op::less, interval()); };break;
		   case (int)op::greater_equal:{ make_cmp_interval(ctx, a, op::less_equal, op::less, interval()); };break;
		   default:{ 
  	            NOTRACE( std::cerr <<  __LINE__ << "\n"; )
    	            NOTRACE( std::cerr << (void*)&ctx << '\n'; )
 	            NOTRACE(  std::cerr << "_val(ctx)=" << _val(ctx) << '\n'; )
		      //		      make_cmp_interval(ctx, interval(), op::less_equal, (enum op)at_c<0>((*at_c<1>(_attr(ctx)))[0]), *at_c<1>((*at_c<1>(_attr(ctx)))[0]).cachevalue );
		      make_cmp_interval(ctx, interval(), op::less_equal, (enum op)at_c<0>((*at_c<1>(_attr(ctx)))[0]), a );
       	            NOTRACE(  std::cerr << "_val(ctx)=" << _val(ctx) << '\n'; )
                   };break;
		   }
  	         NOTRACE( std::cerr <<  __LINE__ << "\n"; )
	       }else if( 
                  at_c<1>((*at_c<1>(_attr(ctx)))[0]).o==op::name && at_c<1>((*at_c<1>(_attr(ctx)))[0]).identifier
                  && (at_c<1>((*at_c<1>(_attr(ctx)))[0]).identifier=="x::x" || at_c<1>((*at_c<1>(_attr(ctx)))[0]).identifier=="?")
               ){  // (expr) <? x::x 
 		 auto a=at_c<0>(_attr(ctx)).eval();
		   switch( at_c<0>((*at_c<1>(_attr(ctx)))[0]) ){
		   case (int)op::equal_to:{ _val(ctx) = expr(op::lit,a); };break;
		   case (int)op::not_equal_to:{
		     _val(ctx) = expr(op::lit,interval( a.u(),a.l()));
                   };break;
		   // a > x::x, a >= x::x: a is the UPPER bound
		   case (int)op::greater:{ make_cmp_interval(ctx, interval(), op::less_equal, op::less, a); };break;
		   case (int)op::greater_equal:{ make_cmp_interval(ctx, interval(), op::less_equal, op::less_equal, a); };break;
		   default:{ 
  	            NOTRACE( std::cerr <<  __LINE__ << "\n"; )
    	            NOTRACE( std::cerr << (void*)&ctx << '\n'; )
 	            NOTRACE(  std::cerr << "_val(ctx)=" << _val(ctx) << '\n'; )
		      //		      make_cmp_interval(ctx, *at_c<0>(_attr(ctx)).cachevalue, (enum op)at_c<0>((*at_c<1>(_attr(ctx)))[0]), op::less, interval());
		      make_cmp_interval(ctx, a, (enum op)at_c<0>((*at_c<1>(_attr(ctx)))[0]), op::less, interval());
       	            NOTRACE(  std::cerr << "_val(ctx)=" << _val(ctx) << '\n'; )
                   };break;
		   }
  	         NOTRACE( std::cerr <<  __LINE__ << "\n"; )
               }else{

  	         NOTRACE( std::cerr <<  __LINE__ << "\n"; )
 	         NOTRACE( std::cerr << (void*)&ctx << '\n'; )
	         _val(ctx) = expr((enum op)at_c<0>((*at_c<1>(_attr(ctx)))[0]), {at_c<0>(_attr(ctx)),at_c<1>((*at_c<1>(_attr(ctx)))[0])} );
	       }
             }else{
	       // () <? () <? () ... 
	       expr l=at_c<0>(_attr(ctx));
               std::vector<qtl::expr> a;
	       for( auto i:*at_c<1>(_attr(ctx)) ){
		 a.push_back( expr((enum op)at_c<0>(i),{l,at_c<1>(i)}) );
		 l=at_c<1>(i);
	       }
//	       _val(ctx) = expr(op::logical_and,a);
	       _val(ctx) = fold(op::logical_and,a);
             }
             NOTRACE( std::cerr << __LINE__ <<  " _val=" <<  _val(ctx)  << '\n'; );
	 } ) ]
    ;

#if 1
 // The prefix of a NOT-level expression (looser than a comparison, as the table says of complement and logical_not): the keyword NOT and `~` both build complement, `!` builds logical_not (a truth negation: on a
 // true or false operand the two agree; on a non-boolean one complement is the set "everything else" and logical_not is null; DESIGN_NOTES 77). `!=` is a comparison, not a prefix.
 static auto const not_prefix=x3::rule<struct not_prefix, std::vector<char>>{}=
   *(  (x3::lexeme[x3::no_case[x3::lit("not")] >> !id_char] >> x3::attr('N'))
     | (x3::lit('~') >> x3::attr('N'))
     | (x3::lit('!') >> !x3::lit('=') >> x3::attr('!')) );
 static auto const not_count=x3::rule<struct not_count, int>{}=
   (*lexeme[x3::no_case[x3::string("not")] >> !id_char])[
	       ([](auto& ctx){
         NOTRACE( std::cerr << "NOT_count " << __LINE__ << "\n"; )
        NOTRACE( std::cout << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
	 NOTRACE( std::cout << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
	 //TRACE( std::cout << "_attr=" << _attr(ctx) << "\n"; )
	 NOTRACE( std::cout << "_attr.size=" << _attr(ctx).size() << "\n"; )
	 //	 _val(ctx)=expr(op::lit,_attr(ctx).size());
	  _val(ctx)=_attr(ctx).size();
		})
	       ];

  static auto const not_rule=
 expr_rule_t{}=
    (
     (  not_prefix  >> cmp_rule  )
  [
   ([](auto& ctx){
     using boost::fusion::at_c;
     NOTRACE( std::cerr << "not_rule\n"; )
      NOTRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
      NOTRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
#if 0
     //  (  ( *(lit("NOT")>>attr(expr())) ) >> cmp_rule  )
     //  boost::fusion::deque<std::__1::vector<qtl::optree<qtl::basic_interval<lex::number, void> >>, qtl::optree<qtl::basic_interval<lex::number, void> > >
#endif
#if 0
     //     (  ( *(lit("NOT")>>attr(1)) ) >> cmp_rule  )
     //   boost::fusion::deque<qtl::optree<qtl::basic_interval<lex::number, void> >, std::__1::vector<boost::fusion::deque<char, qtl::optree<qtl::basic_interval<lex::number, void> > >> >
     type(at<0>_attr): qtl::optree<qtl::basic_interval<lex::number, void> >
     type(at<1>_attr): std::__1::vector<boost::fusion::deque<char, qtl::optree<qtl::basic_interval<lex::number, void> > >>
#endif
#if 0
     // (  not_count  >> cmp_rule  )
     //     type(_attr): boost::fusion::deque<int, qtl::optree<qtl::basic_interval<lex::number, void> > >
     //     type(at<0>_attr): int
     //type(at<1>_attr): qtl::optree<qtl::basic_interval<lex::number, void> >
#endif
     NOTRACE( std::cerr << "type(at<0>_attr): " << qtl::type_name<decltype(at_c<0>(_attr(ctx)))>() << "\n"; )
     NOTRACE( std::cerr << "type(at<1>_attr): " << qtl::type_name<decltype(at_c<1>(_attr(ctx)))>() << "\n"; )
     NOTRACE( std::cerr << "at<0>_attr= " << at_c<0>(_attr(ctx)) << "\n"; )
     {
       // the prefix, read from the right: each `!` is logical_not; a run of NOT and `~` is complement, and an even run cancels (NOT NOT a is a, as before 2027-01-01)
       const std::vector<char> &t = at_c<0>(_attr(ctx)); qtl::expr e = at_c<1>(_attr(ctx));
       for( std::size_t i = t.size(); i > 0; ){
         if( t[i - 1] == '!' ){ e = fold(op::logical_not, {{e}}); --i; }
         else{ std::size_t k = 0; while( i > 0 && t[i - 1] == 'N' ){ ++k; --i; } if( k & 1 ){ e = fold(op::complement, {{e}}); } }
       }
       _val(ctx) = e;
     }
   })
  ]
     )
  ;
#endif
static auto const and_rule=expr_rule_t{}=
  //    (cmp_rule >> *((lit("AND")|lit("&&")) >> cmp_rule))
    (not_rule >> *((lexeme[x3::no_case[lit("and")] >> !(alnum|lit('_'))]|lit("&&")) > not_rule))
     [ ([](auto& ctx){ 	
     using boost::fusion::at_c;
      NOTRACE( std::cerr << "and_rule: " << __LINE__ << "\n"; )
      NOTRACE( std::cerr << "type(_val): " << qtl::type_name<decltype(_val(ctx))>() << "\n"; )
      NOTRACE( std::cerr << "type(_attr): " << qtl::type_name<decltype(_attr(ctx))>() << "\n"; )
     NOTRACE( std::cerr << "type(at<0>_attr): " << qtl::type_name<decltype(at_c<0>(_attr(ctx)))>() << "\n"; )
     NOTRACE( std::cerr << "type(at<1>_attr): " << qtl::type_name<decltype(at_c<1>(_attr(ctx)))>() << "\n"; )
     NOTRACE( std::cerr << "type((at<1>_attr)[0]): " << qtl::type_name<decltype((at_c<1>(_attr(ctx)))[0])>() << "\n"; )
     NOTRACE( std::cerr << "at<0>_attr= " << at_c<0>(_attr(ctx)) << "\n"; )
     NOTRACE( std::cerr << "at<1>_attr.size=" << at_c<1>(_attr(ctx)).size() << "\n"; )
	if( at_c<1>(_attr(ctx)).size() ){
	        qtl::expr e;
    	        std::vector<qtl::expr> a;
		a.reserve(  at_c<1>(_attr(ctx)).size()+1 );
		a.push_back( at_c<0>(_attr(ctx)));
         	for( auto i: at_c<1>(_attr(ctx)) ){
		  NOTRACE( std::cerr << "type(i): " << qtl::type_name<decltype(i)>() << "\n"; )
		    NOTRACE( std::cerr << "type(get<>(i)): " << qtl::type_name<decltype(boost::get<qtl::expr>(i))>() << "\n"; )
		    NOTRACE( std::cerr << "a.push_back(" <<  boost::get<qtl::expr>(i) << ")\n"; )
		    a.push_back( boost::get<qtl::expr>(i) );
		}
//		_val(ctx)=qtl::expr(op::logical_and,a);  
		_val(ctx)=fold(op::logical_and,a);  
		NOTRACE( std::cout << __LINE__ << " val(ctx)=" << _val(ctx) << '\n' ; );
	}else{
	    _val(ctx) =  boost::fusion::at_c<0>(_attr(ctx));
	}
     NOTRACE( std::cerr << "_val=" <<  _val(ctx)  << '\n'; );
    } ) ]
   ;

static auto const or_rule=expr_rule_t{}=
  (and_rule >> *((lexeme[x3::no_case[lit("or")] >> !(alnum|lit('_'))]|lit("||")) >and_rule))
     [ ([](auto& ctx){ 	
     using boost::fusion::at_c;
	NOTRACE( std::cerr << "or_rule: " << __LINE__ << "\n"; )
	if( at_c<1>(_attr(ctx)).size() ){
	        qtl::expr e;
    	        std::vector<qtl::expr> a;
		a.reserve(  at_c<1>(_attr(ctx)).size()+1 );
		a.push_back( at_c<0>(_attr(ctx)));
         	for( auto i: at_c<1>(_attr(ctx)) ){
		  NOTRACE( std::cerr << "type(i): " << qtl::type_name<decltype(i)>() << "\n"; )
		    NOTRACE( std::cerr << "type(get<>(i)): " << qtl::type_name<decltype(boost::get<qtl::expr>(i))>() << "\n"; )
		    NOTRACE( std::cerr << "a.push_back(" <<  boost::get<qtl::expr>(i) << ")\n"; )
		    a.push_back( boost::get<qtl::expr>(i) );
		}
//		_val(ctx)=qtl::expr(op::logical_or,a);  
		_val(ctx)=fold(op::logical_or,a);  
	}else{
	    _val(ctx) =  boost::fusion::at_c<0>(_attr(ctx));
	}
     NOTRACE( std::cerr << "_val=" <<  _val(ctx)  << '\n'; );
    } ) ]
   ;

#if 1
    auto expr_rule_def = or_rule;

    BOOST_SPIRIT_DEFINE(expr_rule)

      static auto const start_rule= expr_rule_t{}=
      expr_rule;
#else
    //  static auto const start_rule =expr_rule_t{}=expr_rule;

#if 0
 static auto const start_rule =expr_rule_t{}=
    expr_rule=or_rule;
#else
 static auto const parse_expr_rule =expr_rule_t{}=
    expr_rule=or_rule;
 static auto const start_rule= expr_rule_t{}=
   parse_expr_rule;
#endif
#endif
} // end namespace qtl

#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1+defined TEST_H
#include "bounds.h"
#include "row.h"
namespace qtl{

 void parse_test(const std::string &s){
     //        std::tuple<std::string,int> result;
     //     boost::fusion::deque<double, int> result;
	     //	   TRACE( std::cerr << "type(atom_rule)=" <<   qtl::type_name<decltype(atom_rule)>() << "\n"; )
   using namespace lex::literals;
	   qtl::expr result;
	  try{
	    auto b=s.begin();
	    auto e=s.end();
#if 1
	    //	    std::cout <<  qtl::type_name<decltype(b)>() << "\n"; 
	    while( b!=e ){

	     boost::spirit::x3::ascii::space_type space;
             auto p=phrase_parse( b,e, start_rule,space,result );

       // std::cout << "type(result): " << qtl::type_name<decltype(result)>() << "\n";
       //      std::cout << "at<0>" << boost::fusion::at_c<0>(result) << "\n";
      //         std::cout << "at<1>" << boost::fusion::at_c<1>(result) << "\n";
       //		      TRACE( std::cerr << p << "," << "{" << std::get<0>(result) << "," << std::get<1>(result) << "}" << '\n'; )
  	      if( !p ){ break; }
	       std::cout << "result: " << result << '\n';
               std::cout << "stringify: " << result.stringify() << std::endl;
               std::cout << "eval: " << result.eval({{"a",1_s},{"b",2_s},{"c",3_s}}) << std::endl;
	       auto b=result.bind({
		   {"col1",1_column},{"col2",2_column},{"col3",3_column},
		 });
               if( b ){
		 std::cout << "bind: " << ((expr)b) << std::endl;
		 std::cout << "stringify: " << ((expr)b).stringify() << std::endl;
                 std::cout << "eval: " << ((expr)b).eval({},{{1_s<=x::x<2_s,3_s},{}}) << std::endl;
               }
	    }
	    if( b!=e ){
	      std::cout << "parse ended at " << qtl::visible(std::string(b,e)) << '\n';
            }
            std::cout << '\n';
#endif
	  }

	  catch (x3::expectation_failure<std::string::const_iterator> const& e) 
	    { 
	      std::cout << "expectation_failure: " << e.what() << " : " << e.which() << " : " << *e.where() << std::endl; 
	      std::cout << "Expected: " << e.which() << " at '" << std::string(e.where(), s.end()) << "'\n";
	      //	      std::cout << "expected: "; print_info(x.what_);
	      //	      std::cout << "got: \"" << std::string(x.first, x.last) << '"' << std::endl;
	    } 
	  //	  std::cout << '\n';
  }
} // end namespace qtl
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
#if 0
//	std::cout << typeid(type).name() << std::endl;
/*
./qtl/container.h:363:2: error: multiple overloads of 'tuple' instantiate to the same signature 'void ()'
tuple(const T&... t):base_t( (... + string(t,eof(T::depth)) ) ),cache({t...}){
 ^
./qtl/expr.h:953:38: note: in instantiation of template class 'lex::tuple<>' requested here
        std::cout << typeid(type).name() << std::endl;
                                            ^
*/
#else
	std::cout << typeid(type).name() << '\n';
#endif
      }

    template <typename T>
      void display_attribute_of_parser(std::ostream& os, T const &) 
      {
        // Report invalid expression error as early as possible.
        // If you got an error_invalid_expression error message here,
        // then the expression (expr) is not a valid spirit qi expression.
        BOOST_SPIRIT_ASSERT_MATCH(spirit::qi::domain, T);

        typedef typename attribute_of_parser<T>::type type;
	//        os << typeid(type).name() << std::endl;
        os << typeid(type).name() << '\n';
      }
}
#endif
const char *__asan_default_options() {
  return "include_if_exists=asan_options";
}

int main(int argc, char *argv[]){
#if 0
{
auto qp=[](const std::string &s){
#if 1
  {
    auto b=s.begin();
    auto e=s.end();
    boost::spirit::x3::ascii::space_type space;
    qtl::expr result;
    //   
    static auto const start_rule =qtl::expr_rule_t{}=/*qtl::expr_rule=*/  qtl::not_rule;
    //    auto p=phrase_parse( b,e, qtl::not_rule,boost::spirit::x3::ascii::space_type()/*,result*/ );
    auto p=phrase_parse( b,e, start_rule,space,result );
    if( s.begin() != b ){ std::cerr << "parsed " << std::string(s.begin(),b) << '\n' ; }
    if( b!= e ){ std::cerr << "skiped " << std::string(b,e) << '\n' ;  }
    std::cerr << "result: " << result << '\n';
}
#endif
};
using namespace std::string_literals;
//	qp("'abc\\0\\'\\\"\\b\\n\\r\\t\\Z\\\\\\x\\B' 'def' 'ghi'  ;"s);
#if 0
	qp("-1"s);
	qp("--1"s);
	qp("---1"s);
	qp("- 1"s);
	qp("- -1"s);
	qp("- - 1"s);
	qp("- - -1"s);
	qp("1"s);
#endif
#if 1
	qp("NOT 11 xx ##");
	qp("NOT NOT 22 xx ##");
	qp("NOT NOT NOT 33 zz ##");
	qp("10 aa ##");
#endif
#if 0
  qp("1");
  qp("1*2");
  qp("1*2*4");
  qp("1*2*3*4");
#endif

}
#endif

{ // F5 regression: SEARCH/MATCH keyword operators must parse regardless of
  // what the right operand starts with (the old `>> !alnum` boundary ran
  // under the skipper and inspected the operand), must be case-insensitive,
  // and must not fire inside identifiers (MATCHES, searcher).
  struct { const char *in, *want; } f5_cases[] = {
    { "col1 MATCH 123",   "MATCH" },   // alnum-leading operand: was 3 tokens
    { "a SEARCH b",       "SEARCH" },  // identifier operand
    { "col1 MATCH 'x'",   "MATCH" },   // quoted operand (worked before too)
    { "col2 match 'y'",   "MATCH" },   // case-insensitive
    { "MATCHES",          nullptr },   // identifier, not MATCH + ES
    { "searcher < 5",     nullptr },   // identifier, not SEARCH + er
  };
  int f5_failures = 0;
  for( auto const &c : f5_cases ){
    std::string s(c.in);
    qtl::expr r;
    auto b = s.begin();
    boost::spirit::x3::ascii::space_type space_;
    bool p = phrase_parse( b, s.end(), qtl::start_rule, space_, r );
    std::string out = p ? r.stringify() : "";
    bool has_kw = out.find(" MATCH ") != std::string::npos
               || out.find(" SEARCH ") != std::string::npos;
    bool ok = c.want ? (p && has_kw) : !has_kw;
    if( !ok ){
      ++f5_failures;
      std::cerr << "F5 parse test FAIL: \"" << c.in << "\" -> \"" << out << "\"\n";
    }
  }
  if( !f5_failures ){ std::cerr << "F5 parse tests PASSED\n"; }
  assert(f5_failures == 0);
}

{ // literals, keywords and one-sided ranges (spec sections 7.1-7.3)
  auto parsed=[](const std::string &in,qtl::expr &r){
    std::string s(in); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp;
    return phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end();
  };
  int failures=0;
  // each pair must parse completely and evaluate alike
  struct { const char *in, *same_as; } cases[]={
    {"1<2 and 2<3","1<2 AND 2<3"}, {"1<2 Or 3<2","1<2 OR 3<2"}, {"not 1<2","NOT 1<2"}, {"Not not 1<2","1<2"},
    {"x::x > 3","3 < x::x"}, {"x::x >= 3","3 <= x::x"}, {"3 > x::x","x::x < 3"}, {"3 >= x::x","x::x <= 3"},
    {"0b101","5"}, {"0B11","3"}, {"0x1F","31"}, {"017","17"},
  };
  for( auto const &c : cases ){
    qtl::expr a,b;
    std::stringstream sa,sb;
    bool ok=parsed(c.in,a) && parsed(c.same_as,b);
    if( ok ){ sa << a.eval(); sb << b.eval(); ok=sa.str()==sb.str(); }
    if( !ok ){ ++failures; std::cerr << "syntax test FAIL: \"" << c.in << "\" is not \"" << c.same_as << "\"\n"; }
  }
  // a chained comparison is ONE interval whose ends keep their operators (random mutant rand7_5, `cl == op::less` -> `!=`, survived every test until this):
  // the lower bound is open for < and closed for <=, and so is the upper. 1 and 3 are the encoded strings \x82 and \x86.
  struct { const char *in, *want; } chains[]={
    {"1 < x::x < 3",   "( \"\\x82\"_s < x::x < \"\\x86\"_s )"},   {"1 <= x::x < 3",  "( \"\\x82\"_s <= x::x < \"\\x86\"_s )"},
    {"1 < x::x <= 3",  "( \"\\x82\"_s < x::x <= \"\\x86\"_s )"},  {"1 <= x::x <= 3", "( \"\\x82\"_s <= x::x <= \"\\x86\"_s )"},
  };
  for( auto const &c : chains ){
    qtl::expr r; std::stringstream so;
    const bool ok=parsed(c.in,r) && (so << r.eval(), so.str()==c.want);
    if( !ok ){ ++failures; std::cerr << "syntax test FAIL: chained comparison \"" << c.in << "\" evaluates to \"" << so.str() << "\", not \"" << c.want << "\"\n"; }
  }
  // names that merely start with a keyword stay names
  for( const char *in : {"ANDY","orange","notes","a < nota","info+1","nancy==1","infinity","inf_x < 2"} ){
    qtl::expr r;
    if( !parsed(in,r) ){ ++failures; std::cerr << "syntax test FAIL: \"" << in << "\" did not parse\n"; }
  }
  if( !(lex::number("-inf") < lex::number("-1e100")) || !(lex::number("1e100") < lex::number("inf")) ){
    ++failures; std::cerr << "syntax test FAIL: inf strings\n";
  }
  if( !failures ){ std::cerr << "syntax tests PASSED\n"; }
  assert(failures == 0);
}
{ // stringify_natural (DESIGN_NOTES section 63): literals print as they were written, and the printed text parses back to the same tree
  auto text=[](const std::string &in){ std::string s(in); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r;
    bool ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); return std::make_pair(ok,r); };
  int bad=0, n=0, wrote_back=0;
  const std::vector<std::string> cases{ "1", "2.5", "1e10", "0.001", "12345678901234567890", "0.1+0.2", "1+2*3", "ROUND(2.5)+1", "NUMERIC_TO_STRING(7)",
    "'abc'", "'12'", "'it\\'s'", "'a\\\\b'", "'x'=='y'", "col1+'x'", "col1==12", "col1=='12'", "'caf\xc3\xa9'", "'a b'", "''", "-3", "2*-3", "col1>=-0.5" };
  for( auto const &c : cases ){
    auto [ok,r]=text(c); ++n;
    if( !ok ){ ++bad; std::cerr << "stringify_natural FAIL: does not parse: " << c << "\n"; continue; }
    const std::string before=r.stringify(), nat=r.stringify_natural(), after=r.stringify();
    auto [ok2,r2]=text(nat);
    if( before!=after ){ ++bad; std::cerr << "stringify_natural FAIL: the flag leaked into stringify(): " << c << "\n"; }
    else if( !ok2 ){ ++bad; std::cerr << "stringify_natural FAIL: " << c << " printed as " << nat << ", which does not parse\n"; }
    else if( r2.stringify()!=before ){ ++bad; std::cerr << "stringify_natural FAIL: " << c << " printed as " << nat << ", which parses to a different tree\n"; }
    else if( nat.find("_s")!=std::string::npos ){ ++bad; std::cerr << "stringify_natural FAIL: " << c << " still has bytes in " << nat << "\n"; }
    else{ ++wrote_back; }
  }
  // a number and the text with the same bytes are told apart by how they were written
  // (the number 1 is the single byte 0x82; the quoted literal '\x82' is the same bytes, so only the written form says which it is)
  auto num=text("1").second, str=text("'\x82'").second;
  const bool apart= num.stringify()==str.stringify() && num.stringify_natural()=="1" && str.stringify_natural()=="'\x82'";
  if( !apart ){ ++bad; std::cerr << "stringify_natural FAIL: the number 1 and the string of the same byte print as " << num.stringify_natural() << " and " << str.stringify_natural() << " (the same bytes; want 1 and a quoted byte)\n"; }
  // a literal the program built has no written form: it prints as bytes until something says what it is
  qtl::expr built(qtl::op::lit,qtl::interval(5.0));
  if( built.stringify_natural()!=built.stringify() ){ ++bad; std::cerr << "stringify_natural FAIL: a built literal printed differently with no form\n"; }
  built.print_form=1;
  if( built.stringify_natural()!="5" || built.stringify()==built.stringify_natural() ){ ++bad; std::cerr << "stringify_natural FAIL: print_form 1 printed " << built.stringify_natural() << "\n"; }
  std::cerr << "stringify_natural: " << n << " statements, " << wrote_back << " printed as written and parsed back to the same tree, " << bad << " wrong\n";
  if( bad ){ return 1; }
}
{ // OP_TABLE against the parser and the printer (DESIGN_NOTES 77): for EVERY row of the operator table that has a symbol the parser reads, `a SYMBOL b` (or SYMBOL a) parses to that operator at the root, the natural
  // print of it contains the symbol, and the print parses back to the same tree. The table and the parser are written separately (operators.h; CMP_TABLE and the hand-written rules here), so this is what notices when
  // one is changed without the other. The rows it cannot test this way are listed, with the reason, so that a new kind of row does not slip through unnoticed.
  struct oprow{ const char *name; int arity; const char *sym; qtl::op o; };
  std::vector<oprow> rows;
#define X(n,a,o_,f,pr,c) rows.push_back(oprow{#n, (int)(a), #o_, qtl::op::n});
  OP_TABLE
#undef X
  auto text=[](const std::string &in){ std::string s(in); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r;
    bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( ... ){ ok=false; } return std::make_pair(ok,r); };
  int bad=0, checked=0; std::string skipped;
  for( auto const &rw : rows ){
    const std::string sym=rw.sym;
    if( sym.empty() || sym=="col" || sym=="()" || sym.find(' ')!=std::string::npos || rw.arity==0 ){ skipped+=std::string(" ")+rw.name; continue; }   // a leaf, a function call, or the set-builder interval: not an infix or prefix symbol
    const bool keyword=std::isalpha((unsigned char)sym[0]);
    std::string in;
    if( rw.arity==2 ){ in = keyword ? "a "+sym+" 'b'" : "a "+sym+" b"; } else { in = sym+"a"; }
    auto [ok,r]=text(in); ++checked;
    if( !ok ){ ++bad; std::cerr << "operator table FAIL: " << rw.name << ": \"" << in << "\" does not parse\n"; continue; }
    if( r.o!=rw.o ){ ++bad; std::cerr << "operator table FAIL: " << rw.name << ": \"" << in << "\" parses to operator " << (int)r.o << ", the table says " << (int)rw.o << "\n"; continue; }
    const std::string nat=r.stringify_natural(); auto [ok2,r2]=text(nat);
    if( nat.find(sym)==std::string::npos ){ ++bad; std::cerr << "operator table FAIL: " << rw.name << ": printed as " << nat << ", without its symbol " << sym << "\n"; }
    else if( !ok2 || r2.stringify()!=r.stringify() ){ ++bad; std::cerr << "operator table FAIL: " << rw.name << ": printed as " << nat << ", which does not parse back to the same tree\n"; }
  }
  // the aliases the parser takes beyond the table's symbol
  for( auto const &al : std::vector<std::pair<std::string,qtl::op>>{ {"a = b",qtl::op::equal_to}, {"a <> b",qtl::op::not_equal_to}, {"a != b",qtl::op::not_equal_to} } ){
    auto [ok,r]=text(al.first); ++checked;
    if( !ok || r.o!=al.second ){ ++bad; std::cerr << "operator table FAIL: alias " << al.first << "\n"; }
  }
  std::cerr << "operator table: " << checked << " rows and aliases parse to their operator and print back, " << bad << " wrong; not testable this way:" << skipped << "\n";
  if( bad ){ return 1; }
}
{ // the portable print (DESIGN_NOTES 77): a random expression BUILT in code prints in the syntax both the C++ compiler and this parser read (numbers as 9.8_d, other literals as "..."_s of their encoded bytes, columns as N_column);
  // parsing that text and printing it again gives the same text; and the literals keep their bytes (9.8_d is the decimal 9.8, not the double). Control: a literal whose bytes were altered in the printed text is caught by the byte check.
  std::mt19937_64 g(75);
  auto col=[&](){ return qtl::expr(qtl::op::column,std::to_string(g()%4)); };
  const std::vector<std::string> numbers{"0","5","-4","9.8","0.1","1e3","123456789012345678","0.000001","3.25","-0.5","100"};
  const std::vector<std::string> strings{"apple","a\"b","back\\slash","","12","x y","\x01\xff","\x8a","tab\there","q'uote"};
  std::function<qtl::expr(int)> make=[&](int depth)->qtl::expr{
    const unsigned k=(unsigned)(g()%(depth<=0?3:9));
    switch( k ){
    case 0: return col();
    case 1: return qtl::expr(qtl::op::lit,qtl::interval(lex::scalar(lex::number(numbers[g()%numbers.size()]))));
    case 2: return qtl::expr(qtl::op::lit,qtl::interval(lex::scalar(strings[g()%strings.size()])));
    case 3: { static const qtl::op cmp[]={qtl::op::less,qtl::op::greater,qtl::op::less_equal,qtl::op::greater_equal,qtl::op::equal_to,qtl::op::not_equal_to}; return qtl::expr(cmp[g()%6],{make(depth-1),make(depth-1)}); }
    case 4: { static const qtl::op ar[]={qtl::op::plus,qtl::op::minus,qtl::op::multiplies,qtl::op::divides,qtl::op::pow}; return qtl::expr(ar[g()%5],{make(depth-1),make(depth-1)}); }
    case 5: return qtl::expr((g()%2)?qtl::op::logical_and:qtl::op::logical_or,{make(depth-1),make(depth-1)});
    case 6: return qtl::expr(qtl::op::logical_not,{make(depth-1)});
    case 7: return qtl::expr(qtl::op::complement,{make(depth-1)});
    default: return qtl::expr(qtl::op::negate,{make(depth-1)});
    } };
  auto parse=[](const std::string &in){ std::string s(in); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r; bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( ... ){ ok=false; } return std::make_pair(ok,r); };
  int bad=0, n=0;
  for( int i=0;i<3000;++i ){
    qtl::expr e=make(3); const std::string t=e.stringify_portable(); ++n;
    auto [ok,r]=parse(t);
    if( !ok ){ if( ++bad<=5 ){ std::cerr << "portable print FAIL: does not parse: " << t << "\n"; } continue; }
    const std::string t2=r.stringify_portable();
    if( t2!=t ){ if( ++bad<=5 ){ std::cerr << "portable print FAIL: not a fixed point:\n  " << t << "\n  " << t2 << "\n"; } }
  }
  // the decimal is the decimal, not the double
  { auto [ok,r]=parse("a > 9.8_d"); const bool exact = ok && r.stringify_portable()=="a>9.8_d"; if( !exact ){ ++bad; std::cerr << "portable print FAIL: 9.8_d read back as " << (ok ? r.stringify_portable() : std::string("nothing")) << "\n"; } }
  // the literals' bytes: a string of awkward bytes survives a trip through the text
  { const std::string raw("a\"\\\x01\x8a\xff\n",7); qtl::expr e(qtl::op::lit,qtl::interval(lex::scalar(lex::raw(raw)))); auto [ok,r]=parse(e.stringify_portable()); const bool same = ok && r.cachevalue && r.cachevalue->is_point() && std::string(std::string_view(r.cachevalue->l().value()._this._this))==raw;
    if( !same ){ ++bad; std::cerr << "portable print FAIL: bytes changed in " << e.stringify_portable() << "\n"; } }
  std::cerr << "portable print: " << n << " random expressions built in code parse back and print the same, " << bad << " wrong\n";
  if( bad ){ return 1; }
}
{ // NOT of unknown is unknown (owner, 2027-01-01): both negations, on true, false and unknown, and on a comparison that a range operand leaves undecided. Unknown is null here (an undecided comparison and a kleen U literal both evaluate to it).
  int bad=0; std::vector<qtl::interval> row{qtl::interval(lex::scalar(lex::number(1.0)),qtl::infi,lex::scalar(lex::number(9.0)),qtl::supre)};   // column 0 is the range [1,9]
  auto col0=qtl::expr(qtl::op::column,std::string("0")); auto num=[](double v){ return qtl::expr(qtl::op::lit,qtl::interval(v)); };
  auto ev=[&](const qtl::expr &e){ return e.eval({},qtl::intvec<lex::scalar>(row)); };
  auto word=[&](const qtl::expr &e){ auto v=ev(e); if( v.is_null() ){ return std::string("unknown"); } const qtl::kleen k=(qtl::kleen)v; return std::string(k==qtl::kleen::T?"true":k==qtl::kleen::F?"false":"unknown"); };
  struct C{ const char *what; qtl::expr e; const char *want; };
  const std::vector<C> cs{ {"a true comparison", col0<num(20), "true"}, {"a false comparison", col0>num(20), "false"}, {"a comparison the range leaves undecided", col0<num(5), "unknown"},
                           {"a kleen U literal", qtl::expr(qtl::op::lit,qtl::interval(qtl::kleen::U)), "unknown"} };
  for( auto const &c : cs ){
    if( word(c.e)!=c.want ){ ++bad; std::cerr << "NOT unknown FAIL: " << c.what << " is " << word(c.e) << ", not " << c.want << "\n"; continue; }
    const std::string want = std::string(c.want)=="true" ? "false" : std::string(c.want)=="false" ? "true" : "unknown";
    for( auto o : {qtl::op::complement, qtl::op::logical_not} ){ const std::string got=word(qtl::expr(o,{c.e})); if( got!=want ){ ++bad; std::cerr << "NOT unknown FAIL: " << (o==qtl::op::complement?"complement":"logical_not") << " of " << c.what << " is " << got << ", not " << want << "\n"; } }
  }
  std::cerr << "NOT of unknown is unknown, of true false and of false true, for complement and logical_not (" << cs.size() << " operands): " << bad << " wrong\n";
  if( bad ){ return 1; }
}
{ // the <cmath> functions (DESIGN_NOTES 76): exact values where the answer is exact, 15 significant digits where it is not, unknown where there is no real value, for a wrong number of arguments, for text, and for a range.
  std::vector<qtl::interval> row{qtl::interval(lex::scalar(lex::number(1.0)),qtl::infi,lex::scalar(lex::number(9.0)),qtl::supre)};   // column 0 is the range [1,9]
  auto text=[](const std::string &in){ std::string s(in); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r; bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( ... ){ ok=false; } return std::make_pair(ok,r); };
  struct T{ const char *in; const char *want; };
  const std::vector<T> ts{
    {"SQRT(4)","2"}, {"SQRT(0)","0"}, {"SQRT(2)","a range"}, {"SQRT(-1)","null"}, {"CBRT(27)","3"}, {"CBRT(-8)","-2"},
    {"EXP(0)","1"}, {"EXP(1)","a range"}, {"EXPM1(0)","0"}, {"EXP(1000)","inf"},
    {"LN(1)","0"}, {"LN(0)","null"}, {"LN(-1)","null"}, {"LOG10(1000)","3"}, {"LOG10(0)","null"}, {"LOG2(8)","3"}, {"LOG2(-2)","null"}, {"LOG(2,8)","3"}, {"LOG(1,8)","null"}, {"LOG(0,8)","null"}, {"LOG(10,0)","null"},
    {"SIN(0)","0"}, {"COS(0)","1"}, {"TAN(0)","0"}, {"ASIN(1)","a range"}, {"ASIN(2)","null"}, {"ACOS(1)","0"}, {"ACOS(-1)","a range"}, {"ACOS(-2)","null"},
    {"ATAN(1)","a range"}, {"ATAN2(1,1)","0.785398163397448"}, {"ATAN2(0,-1)","3.14159265358979"}, {"ATAN2(0,0)","0"},
    {"SINH(0)","0"}, {"COSH(0)","1"}, {"TANH(0)","0"}, {"HYPOT(3,4)","5"}, {"PI()","a range"},
    {"SQRT(1,2)","null"}, {"SQRT()","null"}, {"PI(1)","null"}, {"LOG(2)","null"}, {"SQRT('abc')","null"}, {"SQRT(column(0))","a range"}, {"SIN(column(0))","null"}, {"LN(column(0)-5)","a range"}, {"SQRT(SQRT(16))","2"}, {"SQRT(9)+1","4"} };
  int bad=0;
  for( auto const &t : ts ){
    auto [ok,r]=text(t.in); if( !ok ){ ++bad; std::cerr << "cmath FAIL: " << t.in << " does not parse\n"; continue; }
    std::string got; try{ auto v=r.eval({},qtl::intvec<lex::scalar>(row)); if( v.is_null() ){ got="null"; } else if( !v.is_point() ){ got="a range"; } else{ const lex::number n=(lex::number)v.l().value(); got=lex::is_canonical_number(n) ? qtl::operation<>::decimal_text(n) : std::string("not a number"); } }catch( std::exception &x ){ got=std::string("throws ")+x.what(); }
    if( got!=t.want ){ ++bad; std::cerr << "cmath FAIL: " << t.in << " is " << got << ", wanted " << t.want << "\n"; }
  }
  std::cerr << "cmath functions: " << ts.size() << " cases, " << bad << " wrong\n";
  if( bad ){ return 1; }
}
{ // the monotone <cmath> functions over a RANGE (DESIGN_NOTES 76b). The answer for a range must hold the answer for every value in it: checked against a 50-digit oracle (Boost cpp_dec_float, not the C library the
  // function uses) at both ends and at interior points, against the evaluator's own point answers, and for tightness (at most 2e-14 of the value wider than the true hull). CONTROL: the hull of the two POINT answers (what
  // a range answer would be without the widening) must be caught by the same check.
  using mp=boost::multiprecision::number<boost::multiprecision::cpp_dec_float<50>>;
  auto text=[](const std::string &in){ std::string s(in); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r; bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( ... ){ ok=false; } return std::make_pair(ok,r); };
  auto num=[](double d){ return lex::scalar(lex::number(d)); };
  auto numt=[](const std::string &t){ return lex::scalar(lex::number(t)); };
  struct F{ const char *name; int dom; bool decreasing; mp(*oracle)(const mp&); };   // dom: 0 all reals (|x| up to 50), 1 x > 0, 2 x >= 0, 3 -1..1
  using namespace boost::multiprecision;
  const std::vector<F> fs{
    {"SQRT",2,false,[](const mp&x){return mp(sqrt(x));}}, {"CBRT",0,false,[](const mp&x){ const mp t=pow(abs(x),mp(1)/3); return x<0?mp(-t):t; }},
    {"EXP",0,false,[](const mp&x){return mp(exp(x));}}, {"EXPM1",0,false,[](const mp&x){return mp(exp(x)-1);}},
    {"LN",1,false,[](const mp&x){return mp(log(x));}}, {"LOG10",1,false,[](const mp&x){return mp(log10(x));}}, {"LOG2",1,false,[](const mp&x){return mp(log(x)/log(mp(2)));}},
    {"ASIN",3,false,[](const mp&x){return mp(asin(x));}}, {"ACOS",3,true,[](const mp&x){return mp(acos(x));}}, {"ATAN",0,false,[](const mp&x){return mp(atan(x));}},
    {"SINH",0,false,[](const mp&x){return mp(sinh(x));}}, {"TANH",0,false,[](const mp&x){return mp(tanh(x));}},
    {"TAN",4,false,[](const mp&x){return mp(tan(x));}} };   // TAN: poles inside the range give a range that wraps through infinity, or the universal range where that cannot be placed
  int oracle_bad=0;
  { // the oracle itself at the sizes TAN is asked about (values from mpmath at 60 digits)
    const mp t10=tan(mp("1e10")), t15=tan(mp("1e15")); const bool ok10=abs(t10-mp("-0.55834963781124185"))<mp("1e-15"), ok15=abs(t15-mp("-1.672414782127583"))<mp("1e-14");
    if( !ok10 || !ok15 ){ oracle_bad=1; std::cerr << "cmath range FAIL: the 50-digit oracle's TAN(1e10) = " << t10 << ", TAN(1e15) = " << t15 << " are wrong\n"; } }
  std::mt19937_64 rng(20270101);
  // doubles beyond 1e14 that lie 2e-6 .. 3e-4 (in units of pi) from a pole of TAN: the exact code places them in a branch (it answers), and a long double's pi, off by up to 1e-2 out there, may not. Found by scanning in 60 digits.
  std::vector<double> near_poles;
  { using big=boost::multiprecision::number<boost::multiprecision::cpp_dec_float<60>>;
    const big pi("3.14159265358979323846264338327950288419716939937510582097494459230781640628620899");
    std::mt19937_64 g(99);
    for( int tries=0; tries<200000 && near_poles.size()<80; ++tries ){
      const double x=std::floor(std::pow(10.0,14.0+2.0*std::uniform_real_distribution<double>(0,1)(g))*8)/8;   // an eighth of a unit: a double at that size
      const big q=(big(x)-pi/2)/pi; const big fr=q-floor(q); const double d=(double)(fr<big("0.5") ? fr : 1-fr);
      if( d>2e-6 && d<3e-4 ){ near_poles.push_back(x); } } }
  auto U=[&](double a,double b){ return a+(b-a)*std::uniform_real_distribution<double>(0,1)(rng); };
  auto draw=[&](int dom)->double{
    switch( dom ){
      case 0: { const double m=std::pow(10.0,U(-6,1.7)); return rng()&1 ? m : -m; }
      case 1: return std::pow(10.0,U(-8,8));
      case 2: return rng()%20==0 ? 0.0 : std::pow(10.0,U(-8,8));
      case 4: return U(-10,10);
      default: { if( rng()%4==0 ){ const double m=1-std::pow(10.0,U(-12,-1)); return rng()&1 ? m : -m; } return U(-1,1); } }
  };
  auto as_mp=[](const lex::scalar &v){ return mp(qtl::operation<>::decimal_text((lex::number)v)); };
  struct Cmp{ std::string text; qtl::expr e; int k; mp t; };
  std::vector<Cmp> tan_cmps;
  for( double th : {-5.0,-1.0,0.0,0.5,3.0,100.0} ){ const char *ops[]={">","<",">=","="}; for( int k=0; k<4; ++k ){ const std::string tx=std::string("TAN(column(0)) ")+ops[k]+" "+std::to_string((int)th)+(th==0.5?".5":""); auto [ok,e]=text(tx==std::string("TAN(column(0)) ")+ops[k]+" 0" && th==0.5 ? std::string("TAN(column(0)) ")+ops[k]+" 0.5" : tx); if( ok ){ tan_cmps.push_back({tx,e,k,mp(th)}); } } }
  unsigned long tan_cmp_wrapped_decided=0, tan_cmp_n=0, tan_cmp_unknown=0, tan_cmp_true=0, tan_cmp_false=0;
  unsigned long ends_checked=0, ends_tied=0, tan_large_answered=0, tan_large_universal=0; int bad=oracle_bad, trials=0, caught_by_control=0, widest_checked=0, tan_wrapped=0, tan_universal=0, tan_plain=0, tan_control=0, tan_naive_tried=0; double worst_gap=0;
  for( auto const &f : fs ){
    const std::string call=std::string(f.name)+"(column(0))";
    auto [ok,e]=text(call); if( !ok ){ ++bad; std::cerr << "cmath range FAIL: " << call << " does not parse\n"; continue; }
    for( int t=0; t<400; ++t ){
      double a=(double)lex::number(draw(f.dom)), b=(double)lex::number(draw(f.dom));
      if( t%3==0 ){ b=a+std::fabs(a)*1e-13*U(0,1); if( f.dom==3 && std::fabs(b)>1 ){ b=a; } }   // a narrow range: where the last digits decide
      if( f.dom==4 && t%2==1 ){ b=a+U(-3.1,3.1); }
      if( f.dom==4 && t<216 ){   // directed: an end at, or within 1e-12..0.5 of, a pole (the double nearest pi/2 is not the pole)
        const double ds[]={0.0,1e-15,1e-12,1e-9,1e-7,1e-3,0.5,1.0}; const int k=t/72-1, i=t%72; const long double pole=(k+0.5L)*3.14159265358979323846264338327950288L;
        a=(double)(pole-ds[i%8]); b=(double)(pole+ds[(i/8)%8]); if( i%3==0 ){ a=(double)pole; } }   // TAN: ranges narrower than pi, most of them across a pole
      if( f.dom==4 && t>=216 && t%2==0 ){   // TAN far from zero: 1e6 .. 1.6e16, where a double is 1e-10 .. 2 apart and the position of the poles needs more than a long double's digits of pi
        const double base=std::pow(10.0,U(6,16.2)); a=(rng()&1) ? base : -base; b=a+U(0.001,3); }
      if( f.dom==4 && t>=216 && t<216+2*(int)near_poles.size() && t%2==1 ){ const double x=near_poles[(t-216)/2]; const double w=U(0.3,2.0); if( rng()&1 ){ a=x; b=x+w; }else{ a=x-w; b=x; } }   // an end beside a pole, far out
      double lo=std::min(a,b), hi=std::max(a,b);
      // the ends are DECIMALS (DESIGN_NOTES 76b): 17 significant digits (a double's own digits, which the decimal is not exactly) or 9 (a number as a person writes it: most are not doubles). The engine reads a decimal as
      // the nearest double, so the oracle takes the decimal itself, which the double is only near.
      char bl[40], bh[40]; const int digs=(t%2) ? 17 : 9; std::snprintf(bl,sizeof bl,"%.*g",digs,lo); std::snprintf(bh,sizeof bh,"%.*g",digs,hi);
      const std::string lot(bl), hot(bh); const mp lo_m(lot), hi_m(hot);
      if( !(lo_m<hi_m) ){ continue; }
      lo=(double)lo_m; hi=(double)hi_m;
      ++trials;
      const bool lc=rng()&1, uc=rng()&1;   // each end of the input range closed or open
      std::vector<qtl::interval> row{qtl::interval(numt(lot),lc?qtl::infi:qtl::supre,numt(hot),uc?qtl::supre:qtl::infi)};
      const qtl::interval v=e.eval({},qtl::intvec<lex::scalar>(row));
      if( f.dom==4 && v.is_universal() ){   // allowed only where the range is wide or an end is near a pole (1e-3 of pi)
        const double pi=3.14159265358979323846; double nearest=1e9; for( double z : {lo,hi} ){ const double q=(z-pi/2)/pi; nearest=std::min(nearest,std::fabs(q-std::round(q))); }
        ++tan_universal; if( std::fabs(lo)>1e6 ){ ++tan_large_universal; }
        if( std::fabs(lo)<=1e16 && hi-lo<1.0 && nearest>1e-3 && std::fabs(lo)<=1e6 ){ ++bad; if( bad<6 ){ std::cerr << "cmath range FAIL: TAN over [" << lo << "," << hi << "] is universal though it is narrow and far from a pole\n"; } }
        continue; }
      if( v.is_null() || v.is_point() || v.unbounded() ){ ++bad; if( bad<6 ){ std::cerr << "cmath range FAIL: " << call << " over [" << lo << "," << hi << "] is not a bounded range\n"; } continue; }
      // the answers of the evaluator at the two ends and at 6 interior points, and the 50-digit truth at each
      std::vector<std::string> xs{lot,hot}; for( int k=1; k<=6; ++k ){ const mp xm=lo_m+(hi_m-lo_m)*k/7; const std::string xt=xm.str(17,std::ios::scientific); const mp xr(xt); if( xr>lo_m && xr<hi_m ){ xs.push_back(xt); } }
      mp tmin=0, tmax=0; bool first=true; std::vector<std::pair<mp,mp>> pts; std::vector<mp> tvs;   // the evaluator's answers at the sample points: a point or (not exact) a range, as (low, high)
      for( auto const &x : xs ){
        const mp tv=f.oracle(mp(x)); tvs.push_back(tv); if( first || tv<tmin ){ tmin=tv; } if( first || tv>tmax ){ tmax=tv; } first=false;
        std::vector<qtl::interval> pr{qtl::interval(numt(x))}; const qtl::interval pv=e.eval({},qtl::intvec<lex::scalar>(pr));
        if( pv.is_null() || pv.unbounded() ){ ++bad; std::cerr << "cmath range FAIL: " << call << " at " << x << " is not a number or a bounded range\n"; pts.push_back({mp(0),mp(0)}); continue; }
        pts.push_back({as_mp(pv.l().value()),as_mp(pv.u().value())});
      }
      const bool olc=(int)v.l().ma()<0, ouc=(int)v.u().ma()>0;   // the answer's ends: closed lower / upper
      auto violations=[&](const mp &L,const mp &Up,bool report){
        int n=0;
        auto inside=[&](const mp &z){ const bool a=olc ? z>=L : z>L, b=ouc ? z<=Up : z<Up; return L<=Up ? (a && b) : (a || b); };   // an open end of the answer excludes its value
        bool all_in=true; for( auto const &z : tvs ){ if( !inside(z) ){ all_in=false; } }
        if( !all_in ){ ++n; if( report && bad<6 ){ std::cerr << "cmath range FAIL: " << call << " over [" << lo << "," << hi << "]: the answer [" << L << "," << Up << "] misses the true values [" << tmin << "," << tmax << "]\n"; } }
        for( auto const &pq : pts ){ const mp slack=abs(pq.first)*mp("2e-14"), slack2=abs(pq.second)*mp("2e-14"); const mp pm=pq.first; auto closed=[&](const mp &z){ return L<=Up ? (z>=L && z<=Up) : (z>=L || z<=Up); };   /* the point answer's ends against the CLOSED range: an open end of the answer may end where the point answer does */
          if( !(closed(pq.first) || closed(pq.first+slack)) || !(closed(pq.second) || closed(pq.second-slack2)) ){ ++n; if( report && bad<6 ){ std::cerr << "cmath range FAIL: " << call << " over [" << lo << "," << hi << "]: a point answer " << pm << " is outside [" << L << "," << Up << "]\n"; } break; } }
        return n; };
      const mp L=as_mp(v.l().value()), Up=as_mp(v.u().value());
      if( violations(L,Up,true) ){ ++bad; continue; }
      { const bool want_l = f.decreasing ? uc : lc, want_u = f.decreasing ? lc : uc;   // an open end stays open, a closed end closed (ACOS turns the ends over)
        if( olc!=want_l || ouc!=want_u ){ if( pts[0]==pts[1] && olc && ouc ){ ++ends_tied; } else{ ++bad; if( bad<6 ){ std::cerr << "cmath range FAIL: " << call << " over " << (lc?"[":"(") << lo << "," << hi << (uc?"]":")") << ": the answer's ends are " << (olc?"closed":"open") << "/" << (ouc?"closed":"open") << "\n"; } } }   // closed both is the safe answer when the ends cannot be told apart
        else{ ++ends_checked; if( false || ouc!=want_u ){ ++bad; if( bad<6 ){ std::cerr << "cmath range FAIL: " << call << " over " << (lc?"[":"(") << lo << "," << hi << (uc?"]":")") << ": the answer's ends are " << (olc?"closed":"open") << "/" << (ouc?"closed":"open") << "\n"; } } } }
      if( f.dom==4 ){   // a comparison of TAN over this range: T only if every true value satisfies it, F only if none does (unknown is always allowed)
        for( auto const &c : tan_cmps ){
          const qtl::interval r=c.e.eval({},qtl::intvec<lex::scalar>(row)); const qtl::kleen kv = r.is_null() ? qtl::kleen::U : (qtl::kleen)r; const bool unk = kv==qtl::kleen::U;
          ++tan_cmp_n; if( unk ){ ++tan_cmp_unknown; continue; }
          const bool verdict = kv==qtl::kleen::T; bool any=false, all=true;
          for( auto const &z : tvs ){ const bool sat = c.k==0 ? z>c.t : c.k==1 ? z<c.t : c.k==2 ? z>=c.t : z==c.t; any=any||sat; all=all&&sat; }
          if( (verdict && !all) || (!verdict && any) ){ ++bad; if( bad<6 ){ std::cerr << "cmath range FAIL: " << c.text << " over [" << lo << "," << hi << "] is " << (verdict?"true":"false") << " but values " << (verdict?"fail":"satisfy") << " it\n"; } }
          else{ ++(verdict ? tan_cmp_true : tan_cmp_false); if( L>Up ){ ++tan_cmp_wrapped_decided; } }
        }
      }
      if( f.dom==4 && std::fabs(lo)>1e6 ){ ++tan_large_answered; }
      if( L>Up ){   // wrapped through infinity (TAN only): it must really hold a pole, and the unwrapped hull of the two ends is the control (it must miss values)
        if( f.dom!=4 ){ ++bad; std::cerr << "cmath range FAIL: " << call << " gave a wrapped range\n"; continue; }
        ++tan_wrapped; const mp pa=(pts[0].first+pts[0].second)/2, pb=(pts[1].first+pts[1].second)/2; ++tan_naive_tried; if( violations(pa<pb?pa:pb, pa<pb?pb:pa, false) ){ ++tan_control; }
        continue; }
      if( f.dom==4 ){ ++tan_plain; }
      // tightness: the answer is no wider than the true answer at the ends stepped TWO doubles outward (it steps one, for the decimal's distance from its double), plus 2e-14 of the value (2e-14 absolute at zero)
      auto indom=[&](double x){ return f.dom==1 ? x>0 : f.dom==2 ? x>=0 : f.dom==3 ? std::fabs(x)<=1 : true; };
      auto dir=[&](const std::string &tx,int mode){ const int was=std::fegetround(); std::fesetround(mode); const double d=std::strtod(tx.c_str(),nullptr); std::fesetround(was); return d; };   // the double at or below / above the decimal
      double dl=dir(lot,FE_DOWNWARD), dh=dir(hot,FE_UPWARD); if( !indom(dl) ){ dl=lo; } if( !indom(dh) ){ dh=hi; }
      const mp o1=f.oracle(mp(dl)), o2=f.oracle(mp(dh));
      const mp hmin=o1<o2?o1:o2, hmax=o1<o2?o2:o1;
      const double gl=(double)(hmin-L), gu=(double)(Up-hmax); const double sl=(double)abs(hmin), su=(double)abs(hmax);
      const double rl= sl==0 ? gl/2e-14 : gl/(2e-14*sl), ru= su==0 ? gu/2e-14 : gu/(2e-14*su);
      worst_gap=std::max(worst_gap,std::max(rl,ru)); ++widest_checked;
      if( rl>1 || ru>1 ){ ++bad; if( bad<6 ){ std::cerr << "cmath range FAIL: " << call << " over [" << lo << "," << hi << "] is looser than the answer at the double bounds of its ends plus 2e-14: gaps " << gl << ", " << gu << "\n"; } }
      // control: the hull of the two point answers, without the widening
      const mp pa=(pts[0].first+pts[0].second)/2, pb=(pts[1].first+pts[1].second)/2; if( violations(pa<pb?pa:pb, pa<pb?pb:pa, false) ){ ++caught_by_control; }
    }
  }
  { // tan over (pi/4, 3pi/4), open: the answer is the range that wraps through infinity, 1 < x :: x < -1, to 2e-14, with both ends open
    const long double pi=3.14159265358979323846264338327950288L; std::vector<qtl::interval> row{qtl::interval(num((double)(pi/4)),qtl::supre,num((double)(3*pi/4)),qtl::infi)};
    auto [ok,e]=text("TAN(column(0))"); const qtl::interval v=e.eval({},qtl::intvec<lex::scalar>(row));
    const double Lv=(double)as_mp(v.l().value()), Uv=(double)as_mp(v.u().value());
    const bool good = ok && v.bipole() && (int)v.l().ma()>0 && (int)v.u().ma()<0 && std::fabs(Lv-1)<=2e-14 && std::fabs(Uv+1)<=2e-14;
    if( !good ){ ++bad; std::cerr << "cmath range FAIL: TAN over (pi/4,3pi/4) should be 1<x::x<-1 (open ends, wrapped), got " << v << "\n"; } }
  if( tan_large_answered==0 ){ ++bad; std::cerr << "cmath range FAIL: no TAN range beyond 1e6 got a real answer (" << tan_large_universal << " universal)\n"; }
  if( tan_wrapped==0 || tan_plain==0 || tan_universal==0 || tan_control==0 ){ ++bad; std::cerr << "cmath range FAIL: TAN cases not all reached (wrapped " << tan_wrapped << ", plain " << tan_plain << ", universal " << tan_universal << ", control caught " << tan_control << ")\n"; }
  if( caught_by_control==0 ){ ++bad; std::cerr << "cmath range FAIL: the control (the hull of the two point answers, unwidened) was never caught; the check is too weak\n"; }
  std::cerr << "cmath over ranges: 12 monotone functions and TAN, " << trials << " random ranges (a third of them narrow, ends at 1e-13 of the value), each checked against a 50-digit oracle at 8 points and against the evaluator's point answers, " << bad << " wrong (each end of the input open or closed at random; " << ends_checked << " answers' ends checked to follow them, " << ends_tied << " more whose two ends gave the same 15 digits and so are closed; TAN over the open (pi/4, 3pi/4) is the wrapped 1<x::x<-1 to 2e-14); of the TAN ranges " << tan_plain << " inside one branch, " << tan_wrapped << " wrapped through infinity (the unwrapped hull of their ends missed true values in " << tan_control << "), " << tan_universal << " universal (beyond 1e6: " << tan_large_answered << " answered, " << tan_large_universal << " universal); " << tan_cmp_n << " comparisons of TAN over its ranges (thresholds -5 to 100, four operators): " << tan_cmp_true << " decided true, " << tan_cmp_false << " decided false, " << tan_cmp_unknown << " unknown (" << tan_cmp_wrapped_decided << " of the decided ones over a wrapped answer); widest gap " << worst_gap << " of the allowed 2e-14; the unwidened hull was caught in " << caught_by_control << " of " << widest_checked << "\n";
  if( bad ){ return 1; }
}
{ // A computed float is an implied range (DESIGN_NOTES 76c): the answer for a POINT argument is a point only where it is exact, else the range over the decimal's double bounds. Checked against the 50-digit oracle on
  // the decimal itself: containment (a point must be exact, equal to the truth to 1e-30), tightness, and what it is FOR: TAN(x) = 5 is false for nearly every decimal x and unknown only near atan(5) + n pi, never true.
  using mp=boost::multiprecision::number<boost::multiprecision::cpp_dec_float<50>>;
  auto text=[](const std::string &in){ std::string s(in); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r; bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( ... ){ ok=false; } return std::make_pair(ok,r); };
  auto verdict=[&](const std::string &in){ auto [ok,e]=text(in); if( !ok ){ return std::string("PARSE"); } const qtl::interval v=e.eval({},qtl::intvec<lex::scalar>(std::vector<qtl::interval>{})); if( v.is_null() ){ return std::string("U"); } const qtl::kleen k=(qtl::kleen)v; return std::string(k==qtl::kleen::T?"T":k==qtl::kleen::F?"F":"U"); };
  int bad=0;
  struct F{ const char *name; int dom; mp(*oracle)(const mp&); };   // dom 0 all reals to 30, 1 x > 0, 3 -1..1
  using namespace boost::multiprecision;
  const std::vector<F> fs{ {"SQRT",1,[](const mp&x){return mp(sqrt(x));}}, {"EXP",0,[](const mp&x){return mp(exp(x));}}, {"LN",1,[](const mp&x){return mp(log(x));}}, {"ATAN",0,[](const mp&x){return mp(atan(x));}},
    {"ASIN",3,[](const mp&x){return mp(asin(x));}}, {"SIN",0,[](const mp&x){return mp(sin(x));}}, {"COS",0,[](const mp&x){return mp(cos(x));}}, {"COSH",0,[](const mp&x){return mp(cosh(x));}}, {"TANH",0,[](const mp&x){return mp(tanh(x));}}, {"TAN",0,[](const mp&x){return mp(tan(x));}} };
  std::mt19937_64 rng(5);
  auto U=[&](double a,double b){ return a+(b-a)*std::uniform_real_distribution<double>(0,1)(rng); };
  int n=0, points=0, ranges=0;
  for( auto const &f : fs ){
    auto [ok,e]=text(std::string(f.name)+"(column(0))"); if( !ok ){ ++bad; continue; }
    for( int t=0; t<300; ++t ){
      const double d= f.dom==1 ? std::pow(10.0,U(-6,6)) : f.dom==3 ? U(-1,1) : U(-30,30);
      char b[40]; std::snprintf(b,sizeof b,"%.*g",(t%2)?17:9,d); const std::string xt(b); const mp xm(xt);
      if( (f.dom==1 && !(xm>0)) || (f.dom==3 && abs(xm)>1) ){ continue; }
      ++n;
      const qtl::interval v=e.eval({},qtl::intvec<lex::scalar>(std::vector<qtl::interval>{qtl::interval(lex::scalar(lex::number(xt)))}));
      const mp truth=f.oracle(xm);
      auto as_mp=[](const lex::scalar &z){ return mp(qtl::operation<>::decimal_text((lex::number)z)); };
      if( v.is_null() ){ ++bad; std::cerr << "cmath point FAIL: " << f.name << "(" << xt << ") is null\n"; continue; }
      if( v.is_point() ){ ++points; const mp pv=as_mp(v.l().value()); if( abs(pv-truth) > abs(truth)*mp("1e-30") + mp("1e-30") ){ ++bad; if( bad<6 ){ std::cerr << "cmath point FAIL: " << f.name << "(" << xt << ") is the point " << pv << " but the truth is " << truth << "\n"; } } continue; }
      ++ranges; const mp L=as_mp(v.l().value()), Up=as_mp(v.u().value());
      const bool inside = L<=Up ? (truth>=L && truth<=Up) : (truth>=L || truth<=Up);
      if( !inside ){ ++bad; if( bad<6 ){ std::cerr << "cmath point FAIL: " << f.name << "(" << xt << ") is the range [" << L << "," << Up << "], which misses the truth " << truth << "\n"; } continue; }
      if( L<=Up && (double)(Up-L) > 1e-13*(double)abs(truth)+1e-13 && f.dom!=99 ){ // tightness: a few 1e-14 of the value, more only where the function is steep at this double (a large argument to SIN)
        const double slope=std::max({1.0,std::fabs((double)(f.oracle(xm*(1+mp("1e-9")))-truth)/ (1e-9*std::max(1e-300,std::fabs(d))))}); if( (double)(Up-L) > 1e-13*(double)abs(truth)+1e-13+4.5e-16*std::fabs(d)*slope ){ ++bad; if( bad<6 ){ std::cerr << "cmath point FAIL: " << f.name << "(" << xt << ") is looser than a double's worth: width " << (double)(Up-L) << "\n"; } } }
    }
  }
  // what it is for
  int t_false=0, t_unknown=0, t_true=0, tries=0;
  for( int i=0; i<2000; ++i ){ char b[40]; std::snprintf(b,sizeof b,"%.17g",U(-40,40)); ++tries; const std::string v=verdict(std::string("TAN(")+b+") = 5"); if( v=="F" ){ ++t_false; }else if( v=="U" ){ ++t_unknown; }else if( v=="T" ){ ++t_true; }else{ ++bad; } }
  int sol_unknown=0, sol_other=0;
  { const mp a5=atan(mp(5)), pi=mp("3.14159265358979323846264338327950288419716939937510582097494459230781640628620899");
    for( int k=-6; k<=6; ++k ){ const mp x=a5+k*pi; const std::string xt=x.str(17,std::ios::scientific); const std::string vd=verdict("TAN("+xt+") = 5"); if( vd=="U" ){ ++sol_unknown; }else{ ++sol_other; ++bad; std::cerr << "cmath point FAIL: TAN(" << xt << ") = 5 is " << vd << ", near atan(5) + " << k << " pi it must be unknown\n"; } } }
  if( t_true || t_unknown ){ ++bad; std::cerr << "cmath point FAIL: TAN(x) = 5 for random decimals: " << t_true << " true and " << t_unknown << " unknown of " << tries << " (must be false)\n"; }
  const std::vector<std::pair<const char*,const char*>> sem{ {"SQRT(4) = 2","T"}, {"SQRT(2) = 1.4142135623731","U"}, {"SQRT(2)*SQRT(2) = 2","U"}, {"SQRT(2)*SQRT(2) > 1.9","T"}, {"SQRT(2)*SQRT(2) < 1.9","F"},
    {"EXP(LN(5)) = 5","U"}, {"EXP(LN(5)) > 4","T"}, {"EXP(LN(5)) < 4","F"}, {"SQRT(SQRT(16)) = 2","T"}, {"LOG10(1000) = 3","T"}, {"TAN(0) = 0","T"}, {"COS(0) = 1","T"}, {"PI() > 3.14","T"}, {"PI() = 3.14159265358979","U"},
    {"SIN(1) > 0.84","T"}, {"SIN(1) < 0.84","F"}, {"SIN(1) = 0.841470984807897","U"}, {"SIN(1) = 0.84147098480789","F"} };
  for( auto const &c : sem ){ const std::string got=verdict(c.first); if( got!=c.second ){ ++bad; std::cerr << "cmath point FAIL: " << c.first << " is " << got << ", wanted " << c.second << "\n"; } }
  std::cerr << "cmath points as ranges: " << n << " decimals over " << fs.size() << " functions, " << points << " exact points (equal to the 50-digit truth to 1e-30) and " << ranges << " ranges holding the truth, " << bad << " wrong; TAN(x) = 5 over " << tries << " random decimals: " << t_false << " false, " << t_unknown << " unknown, " << t_true << " true; at atan(5) + n pi for n = -6..6: " << sol_unknown << " unknown, " << sol_other << " other; " << sem.size() << " hand-checked verdicts\n";
  if( bad ){ return 1; }
}
{ // IS_VALID_NUMBER (DESIGN_NOTES 77): T for a valid number (the overflow codes and the infinity too), F for text, for bytes that only sort among the numbers, and for an unknown; a range is unknown
  auto text=[](const std::string &in){ std::string s(in); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r; bool ok=false; try{ ok=phrase_parse(b,s.end(),qtl::start_rule,sp,r) && b==s.end(); }catch( ... ){ ok=false; } return std::make_pair(ok,r); };
  auto verdict=[](const qtl::expr &e,const std::vector<qtl::interval> &row){ const qtl::interval v=e.eval({},qtl::intvec<lex::scalar>(row)); if( v.is_null() ){ return std::string("U"); } const qtl::kleen k=(qtl::kleen)v; return std::string(k==qtl::kleen::T?"T":k==qtl::kleen::F?"F":"U"); };
  int bad=0, n=0;
  struct T{ const char *in; const char *want; };
  const std::vector<T> ts{ {"IS_VALID_NUMBER(5)","T"}, {"IS_VALID_NUMBER(-3.5)","T"}, {"IS_VALID_NUMBER(1e300)","T"}, {"IS_VALID_NUMBER(0)","T"}, {"IS_VALID_NUMBER('abc')","F"}, {"IS_VALID_NUMBER('hello world')","F"},
                           {"IS_VALID_NUMBER(1/0)","T"}, {"IS_VALID_NUMBER(column(5))","F"}, {"NOT IS_VALID_NUMBER('abc')","T"}, {"NOT IS_VALID_NUMBER(5)","F"},
                           {"IS_VALID_NUMBER(5) AND 5 > 3","T"}, {"IS_VALID_NUMBER('abc') OR 5 > 3","T"} };
  for( auto const &t : ts ){ auto [ok,e]=text(t.in); ++n; if( !ok ){ ++bad; std::cerr << "IS_VALID_NUMBER FAIL: " << t.in << " does not parse\n"; continue; }
    const std::string got=verdict(e,{qtl::interval(1.0)}); if( got!=t.want ){ ++bad; std::cerr << "IS_VALID_NUMBER FAIL: " << t.in << " is " << got << ", wanted " << t.want << "\n"; } }
  for( const char *arity : {"(5,6)","()"} ){ ++n; auto [ok1,e1]=text(std::string("IS_VALID_NUMBER")+arity); auto [ok2,e2]=text(std::string("ISNULL")+arity);   // a wrong number of arguments answers as ISNULL does (the universal range)
    if( !ok1 || !ok2 || verdict(e1,{qtl::interval(1.0)})!=verdict(e2,{qtl::interval(1.0)}) ){ ++bad; std::cerr << "IS_VALID_NUMBER FAIL: arity " << arity << " differs from ISNULL's\n"; } }
  { auto [ok,e]=text("IS_VALID_NUMBER(column(0))"); ++n;   // a column that holds a range is unknown: it may hold numbers and strings
    const std::string got=verdict(e,{qtl::interval(lex::scalar(lex::number(1.0)),qtl::infi,lex::scalar(lex::number(9.0)),qtl::supre)}); if( !ok || got!="U" ){ ++bad; std::cerr << "IS_VALID_NUMBER FAIL: over a range is " << got << ", wanted U\n"; } }
  { auto [ok,e]=text("IS_VALID_NUMBER(column(0))");   // bytes: a valid number, the overflow codes, and junk that sorts among the numbers without being one
    const std::vector<std::pair<std::string,const char*>> bytes{ {std::string("\x90"),"T"}, {std::string("\xff\xff",2),"T"}, {std::string("\x01\x01",2),"T"}, {std::string("\x80"),"T"}, {std::string("\x03\xad\xfe\xfe\xfc\xff",6),"F"}, {std::string("a"),"F"},
                                                                  {std::string("\xfe\xfe",2),"F"}, {std::string("\x81"),"F"}, {std::string("\x91\x90",2),"T"} };
    for( auto const &b : bytes ){ ++n; const std::string got=verdict(e,{qtl::interval(lex::scalar(lex::raw(b.first)))}); if( !ok || got!=b.second ){ ++bad; std::cerr << "IS_VALID_NUMBER FAIL: on bytes of length " << b.first.size() << " first " << (int)(unsigned char)b.first[0] << " is " << got << ", wanted " << b.second << "\n"; } } }
  std::cerr << "IS_VALID_NUMBER: " << n << " cases (numbers, infinity, text, the overflow codes, bytes that sort among numbers, a missing column, a range, wrong argument counts, negation and connectives), " << bad << " wrong\n";
  if( bad ){ return 1; }
}
{ // evaluation: negation, null, number text (spec sections 4, 5.4, 5.6)
  auto col=[](const char *i){ return qtl::expr(qtl::op::column,std::string(i)); };
  std::vector<qtl::interval> row{qtl::interval(5.0)}; // column 1 is absent
  auto ev=[&](const qtl::expr &e){ return e.eval({},qtl::intvec<lex::scalar>(row)); };
  auto text=[](const char *in){ std::string s(in); auto b=s.begin(); boost::spirit::x3::ascii::space_type sp; qtl::expr r;
    phrase_parse(b,s.end(),qtl::start_rule,sp,r); return r; };
  int failures=0;
  auto expect=[&](const char *what,bool ok){ if( !ok ){ ++failures; std::cerr << "evaluation test FAIL: " << what << "\n"; } };
  expect("logical_not of true", (qtl::kleen)ev(qtl::expr(qtl::op::logical_not,{text("1<2")}))==qtl::kleen::F);
  expect("logical_not of false", (qtl::kleen)ev(qtl::expr(qtl::op::logical_not,{text("2<1")}))==qtl::kleen::T);
  expect("column+absent is null", ev(text("column(0)+column(1)")).is_null());
  expect("column*absent is null", ev(text("column(0)*column(1)")).is_null());
  expect("negated absent is null", ev(text("-column(1)")).is_null());
  struct { const char *in, *want; } numbers[]={ {"1234567","1234567"}, {"-100","-100"}, {"1.5","1.5"}, {"0.000125","0.000125"},
    {"12345678901234567890","12345678901234567890"}, {"1e100","1e100"}, {"0","0"} };
  for( auto const &n : numbers ){
    auto v=ev(text((std::string("NUMERIC_TO_STRING(")+n.in+")").c_str()));
    expect(n.in, v.is_point() && (std::string)(lex::string)v.l().value()==n.want);
  }
  // every operand is evaluated exactly once (a function may have a visible effect)
  for( const char *in : {"-COUNT_CALLS(column(0))", "NOT (COUNT_CALLS(column(0)) < 1)", "COUNT_CALLS(column(0))+1",
                         "1-COUNT_CALLS(column(0))", "COUNT_CALLS(column(0))*2*3", "COUNT_CALLS(column(0))<1", "COUNT_CALLS(column(0))<1 AND 1<2",
                         "COUNT_CALLS(column(0)) MATCH 'a'", "'a' SEARCH COUNT_CALLS(column(0))"} ){
    qtl::count_calls_counter=0;
    ev(text(in));
    if( qtl::count_calls_counter!=1 ){ ++failures; std::cerr << "evaluation test FAIL: " << in << " evaluated " << qtl::count_calls_counter << " times\n"; }
  }
  qtl::count_calls_counter=0;
  ev(qtl::expr(qtl::op::logical_not,{text("COUNT_CALLS(column(0))<1")}));
  expect("logical_not evaluates once", qtl::count_calls_counter==1);
  expect("0b2 does not throw", lex::number("0b2")==lex::number("0"));
  if( !failures ){ std::cerr << "evaluation tests PASSED\n"; }
  assert(failures == 0);
}

if( argc==1 || argv [1][0] == '<' ){
  std::ifstream in;
  std::streambuf *cinbuf;
  if( argc>1 && argv[1][0] == '<' ){
    in = std::ifstream(argv[1][1]?argv[1]+1:argv[2]);
    cinbuf = std::cin.rdbuf(); 
    std::cin.rdbuf(in.rdbuf()); //redirect std::cin
  }
  int tellg=0;
  std::string i;
  while( std::cin.good() && tellg<1000 ){
   std::getline(std::cin, i);
   TRACE( std::cout << i << '\n'; )
   qtl::parse_test(i);
  }
  std::cout << "test passed\n";
  exit(0);
 }
 if( std::strcmp(argv[1],"dict")==0 ){
   std::cout << "\"++\"\n";
   std::cout << "\"--\"\n";
   exit(0);
 }
 std::cout << "'aa' 'b\\\\\\'b'\n";
 std::cout << "1*2*3+4*5*6+7*8*9\n";
 std::cout << "1+2 <= x::x < 3+4\n";
 std::cout << "1+2 <= x::x AND x::x < 3+4 ;;\n";
 std::cout << "- - -(3<=x::x<7)\n";
 std::cout << "a b a < b\n";
 std::cout << "3+col1\n";
 std::cout << "0 OR NOT col1 < col2\n";
 std::cout << "NOT 1<2\n";
 std::cout << "ABS( -3 )\n";
 std::cout << "ABS( -3<=x::x<2 )\n";
 std::cout << "ABS( NOT -3<=x::x<2 )\n";
 }
#endif

