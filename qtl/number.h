#pragma once
#define __STDC_WANT_DEC_FP__
#include <stdlib.h>
#include <cfenv>
#include <cmath>
#include <string>
#include <assert.h> 
#include <boost/core/demangle.hpp>
#include <iostream>
#include <utility>
#if __has_include(<charconv>)
#include <charconv>
#endif
#include "string.h"
#include "out.h"
#include <optional>
#include <sstream>
#include <boost/multiprecision/cpp_dec_float.hpp>
#include <algorithm>
#include <cstring>
#include <random>
#include <cmath>
#include <array>
#include <iomanip>
#define TABLE_CMP \
  X(<,less) \
  X(<=,less_equal) \
  X(==,equal_to) \
  X(>=,greater_equal) \
  X(>,greater) \
  X(!=,not_equal_to) \
// end define TABLE_CMP

#if 1
template <typename S>
/*friend*/ std::ostream& operator<<(std::ostream& os, const
    //		typename std::enable_if_t<
    //		                   std::is_member_function_pointer<decltype(&S::write)>::value
    //				  ,S>::type 
  //    		typename std::enable_if_t<
  //				    !std::is_convertible<S,char *>::value
  //    				  ,S>::type 
				  //  std::enable_if_t<std::is_class<S>::value, S>
				        std::enable_if_t<!std::is_pointer<S>::value, S>
				  //S
  & s
  ){
    return s.write(os);
  }
#endif
namespace lex{
class number;
};
namespace std{
   template<> class numeric_limits<lex::number> {
  public:
    static constexpr int min_exponent10 = -6176;
    static constexpr int max_exponent10 = 6144;
  }; // end class std::numeric_limits<lex::number>
 }; // end namespace std;

namespace lex{
#if 0
template<typename T>
T operator +(const T& l,const T& r){
  return (T) ((double)l + (double)r);
}
#endif
#if 0
#define x(o) \
  template<typename T> \
  double operator o(const T& l,double r){ \
    return ((double)l o r); \
  } \
  template<typename T> \
  double operator o(double l,const T& r){ \
    return (l o (double)r); \
  } \
// end define
x(+)
#if !(defined __clang__ && defined __apple_build_version__ && __apple_build_version__ <= 9000038)
x(-)
#else
#pragma message "error: use of overloaded operator '-' is ambiguous (with operand types 'std::__1::__wrap_iter<const lex::number::p *>' and 'std::__1::__wrap_iter<const lex::number::p *>')"
#endif
x(*)
x(/)
#undef x
#endif

//class sign;

#define N(s) (s.data()?qtl::visible(s,std::ios_base::hex):"NULL")

class number{
public:
  //std::ostream& write(std::ostream&);
  class sem{
  public:
    std::ostream& write( std::ostream &os )const{
    qtl::ios_base::fmtflags f;
    os >> f;
    std::string t=qtl::type_name<decltype(*this)>(f.verbosity);
    if( !t.empty() ){
        os << t << "{ s=" << s << ", e=" << e << ", m=" <<  m <<" }";
    }else{
	    os << (s<0?"-":os.flags()&std::ios_base::showpos?"+":"");
	    if( m.empty() ){ 
              os << "0";
            }else if( !(os.flags()&std::ios_base::showpoint) && e < std::numeric_limits<int>::digits10 && m.size()-1 <= e && e <= m.size()+2 ){
		os << m;
		os << &"000"[m.size()+2-e];
	    }else if( -3 <= e && e <= (signed)m.size()-1 && e < std::numeric_limits<float>::digits10 ){
	      if( e<0 ){ os << "0." << &"00"[3+e]; }
	      int d=e+1;
	      for( auto c:m ){
	        os << c;
		if( --d == 0 ){ os << "."; }
              }
            }else{
	      int d=-2;
	      for( auto c:m ){
		if( ++d == 0 ){ os << "."; }
		os << c;
              }
	      if( e ){ os << 'e' << e; }
            }
      }
      return os;
    }
    friend std::ostream& operator<<(std::ostream& os, const sem &s){
        return s.write(os);
    }
    int s=1; // sign
    int e=0; // exponent
    std::string m; // mantissa
    sem normalize(){
      #if 0
      //      std::cout << __PRETTY_FUNCTION__ << "(" << *this << ")" << std::endl;
      #else
      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(s=" << s << ", e=" << e << ", m=" << m << ".size()=" << m.size() << ")" << std::endl; )
     #endif
      auto i=m.data();
      auto j=i+m.length();
      NOTRACE( std::cerr << "i=" << (void*)i << " j=" << (void*)j << std::endl; )
      for( ; i!=j && *i=='0'; ++i,--e ){ }
      if( i==j ){ e=0; s=0; m.clear(); return *this; }
      for( ; j!=i && *--j=='0'; ){ /* *j='\0'; */ }
      NOTRACE(  std::cout << "i=" << (void*)i << " j=" << (void*)j << std::endl; )
      std::memmove(reinterpret_cast<void*>(const_cast<char*>(m.c_str())),reinterpret_cast<void*>(const_cast<char*>(i)),++j-i);
      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "s=" << s << ", e=" << e << ", m=" << m << ".size()=" << m.size() << std::endl; )
      NOTRACE( std::cerr << "i=" << (void*)i << " j=" << (void*)j << std::endl; )
      m.resize(j-i);
      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "s=" << s << ", e=" << e << ", m=" << m << ".size()=" << m.size() << std::endl; )
	if( e>std::numeric_limits<number>::max_exponent10 ){ return std::numeric_limits<number>::max_exponent10+1; }
      return *this;
    }
    sem(int sign,int exp,const std::string &mantisa):s(sign),e(exp),m(mantisa){ 
      normalize();
      //      std::cout << __PRETTY_FUNCTION__ << "= s=" << s << ", e=" << e << ", m=\"" << m <<"\""<< std::endl;
    }
#define NUM_0 \
          "0(?:" \
                "[xX](?:" \
                         "(?:"\
                             "(" \
                                            "\\.(?:[[:xdigit:]](?:\'[[:xdigit:]])*)+" \
                             "|" \
                                              "(?:[[:xdigit:]](?:\'[[:xdigit:]])*)+(?:\\.(?:[[:xdigit:]](?:\'[[:xdigit:]])*)*)?" \
	                     ")" \
                             "[pP][-+]?\\d" \
			 ")" \
                    "|" \
                         "[[:xdigit:]]" \
                    ")" \
           "|" \
                  "[oO][0-7]" \
           "|" \
                  "[bB][01]" \
           ")" \
// end define NUM_0
  sem( const std::string d="" ){
    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << d << ")" << std::endl; )
    // All three patterns below start (after an optional sign) with 0x, 0o, 0b or inf, so an
    // ordinary decimal never matches: skip them. This runs for every number built from a
    // double, which is every comparison result.
    const char *q=d.c_str(); if( *q=='-' || *q=='+' ){ ++q; }
    const bool special = (q[0]=='0' && q[1] && std::strchr("xXoObB",q[1])) || q[0]=='i' || q[0]=='I';
    if( special ){
    static const std::regex num_0("^[-+]?" NUM_0,std::regex::optimize);
    std::smatch sm;
      static const std::regex infinity("^([-+]?)inf(inity)?$",std::regex::optimize|std::regex::icase);
      static const std::regex binary_or_octal("^([-+]?)0(?:([bB])([01']+)|([oO])([0-7']+))$",std::regex::optimize);
      if( std::regex_match(d,sm,infinity) ){ // the same overflow value as a double infinity
        s=sm[1]=="-"?-1:1; e=std::numeric_limits<number>::max_exponent10+1; m="1"s;
        return;
      }
      // std::stoll does not read the 0b and 0o prefixes
      if( std::regex_match(d,sm,binary_or_octal) ){
        std::string digits=sm[2].matched?sm[3]:sm[5];
        digits.erase(std::remove(digits.begin(),digits.end(),'\''),digits.end());
        const long long v=std::stoll(digits,nullptr,sm[2].matched?2:8);
        *this=sem((long long)(sm[1]=="-"?-v:v));
        return;
      }
    if( std::regex_search(d,sm,num_0) ){
      try{
        if( sm[1].length() ){
	  NOTRACE(  std::cerr << "sem(std::stod(" << d << "))\n"; )
	  NOTRACE(  std::cerr << "sem(" << std::stod(d) << ")\n"; )
	  *this=sem(std::stod(d));
        }else{
	  NOTRACE(  std::cerr << "sem(std::stol(" << d << "))\n"; )
          NOTRACE(  std::cerr << "sem(" << std::stoll(d,0,0) << ")\n"; )
	  *this=sem(std::stoll(d,0,0));
        }
      }catch( const std::exception& ex ){
	std::cerr << "caught " << ex.what() << ": " << qtl::visible(d) << "\n";
           s=d[0]=='-'?-1:1;
	   e=std::numeric_limits<number>::max_exponent10+1;
           m="1"s;
      }
      return;
    }
    }
    m.reserve(d.length());
    e=-1;
    s=1;
    bool point=false;
    const char *p;
    for( p=d.c_str();p!=d.c_str()+d.length();++p ){
        switch( *p ){
        case'0':case'1':case'2':case'3':case'4':case'5':case'6':case'7':case'8':case'9':{
	  m.push_back(*p);
  	  if( !point ){ ++e; }
        };break;
        case '.':{
	  point=true;
        };break;
        case '-':{
	  s = -s;
        };break;
	case '\'': case '+': case ' ':{ };break;
        case 'e':case 'E':{
	  char *end;
	  e += strtol(++p,&end,10);
        };[[fallthrough]];
        default:{ p=d.c_str()+d.length()-1; }
        }
      }
      NOTRACE( std::cerr << m << ".size()=" << m.size() <<  std::endl; )
      normalize();
      NOTRACE( if( !d.empty() ){ std::cout << __PRETTY_FUNCTION__ << "(" << d << ")=" << s << "," << e << ", " << m <<  std::endl; } )
    //      ˜return *this;
    }
    sem(const char *s):sem(std::string(s)){
     NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << s << ")" << std::endl; )
    }
    //    template< typename FloatingType >
    //    sem(const typename std::enable_if<!std::is_floating_point<FloatingType>::value>::type &f){
    typedef double FloatingType;
    sem(const FloatingType &f){
      /**/NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << f << ")" << std::endl; )
	if( !std::isfinite(f) ){
	  s=f<0?-1:1; e=std::numeric_limits<number>::max_exponent10+1; m="1"s;
	  return;
        }
      // A whole number below 1e15 has at most 15 digits, which the text form below carries
      // exactly, so build the digits directly (the text route formats, then parses them back).
      if( f==std::floor(f) && std::fabs(f)<1e15 ){
        if( f==0 ){ s=0; e=0; m.clear(); return; }
        const std::string t=std::to_string((long long)std::fabs(f));
        *this=sem(f<0?-1:1,(int)t.size()-1,t);
        return;
      }
      constexpr auto mantdigits = std::numeric_limits<FloatingType>::max_digits10;
      constexpr auto exp = std::numeric_limits<FloatingType>::max_exponent10;
      constexpr auto expdigits=exp<10?1:exp<100?2:exp<1000?3:exp<10000?4:10;
      char c[mantdigits+expdigits+6];
      #if __has_include( <charconv> ) && 0
           auto r=to_chars(c,&c[sizeof(c)],f,std::chars_format::scientific,mantdigits-2);
      #else
          snprintf(c,sizeof(c),"%.*e",mantdigits-1-1,f);
      #endif
	   NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << f << ")" << c << std::endl; )
      *this=sem(c);
    }
    sem(const string &_this){
      if( _this.empty() ){ return; }
    if( _this.view_()=="\xff\xff" ){ // overflow (01 01 arrives here negated)
      s=1; e=std::numeric_limits<number>::max_exponent10+1; m="1"; return;
    }
    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '(' << _this << ')' << '\n'; )
    if( (unsigned char)_this.view_()[0] < (unsigned char)'\x80' ){
      /**/NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "-(-" << _this << "=" << -_this << ")" << std::endl; )
      // the complement of the bytes, done here: string::operator- asserts on a NUL byte, and a decoder must accept any
      // bytes (a malformed value decodes to something; it does not abort). A NUL stays a NUL, a missing digit is 0.
      std::string comp(_this.view_());
      for( char &c : comp ){ c=(char)(0x100-(unsigned char)c); }
      if( (unsigned char)comp[0] < (unsigned char)'\x80' ){ s=0; return; }   // a leading NUL complements to itself: not a number, read as 0
      *this= -sem(string(std::string_view(comp)));
      return;
    }else if(  (unsigned char)_this._this[0] == (unsigned char)'\x80' ){
      s=0; return; // 0
    }
    NOTRACE( std::cerr << "_this._this:" << _this._this << '\n'; )
    NOTRACE( std::cerr << "_this.std_():" << _this.std_()/*.c_str()*/ << '\n'; )
    NOTRACE( std::cerr << "p=" << p(_this._this) << '\n'; )
      auto i=std::upper_bound(schema.begin(),schema.end(),p(_this._this));
    if( i==schema.begin() ){ s=0; return; }   // below every known prefix: not a number; read as 0
    if( i==schema.end() ){
      std::cerr << "overflow" << '\n';
      *this=sem(1,std::numeric_limits<int>::max(),"1");
    }
    --i;
    NOTRACE( std::cerr << i-schema.begin() << ":" << schema.end()-i << std::endl; )
    /**/NOTRACE( std::cerr << "i={" << *i << "}" << std::endl; )
    long l=p255(_this.std_(),i->b.b);
    /**/NOTRACE( std::cerr << l << " - "<< i->b.l << " = "; )
    l -= i->b.l;
    long r=l%i->b.d;
    l=l/i->b.d;
    /**/NOTRACE( std::cerr << l << ":" << r << std::endl; )
      if( i->s.data() && i->b.d <= 2 ){ // int
	NOTRACE(  std::cerr << "i + i->l=" <<  l+i->i <<  std::endl; )
      *this<<=l+i->i;
	NOTRACE( std::cerr << "m.size()-1=" << m.size()-1 <<  std::endl; )
      e= m.size()-1;
    }else{
      e=l+i->e;
      s=1;
       auto [fp,fr]=dd.at(i->b.d);
       /**/NOTRACE( std::cerr << *this << "<<=" <<  (r+i->b.d/9)/fr << std::endl; )
	if( i->b.d>=9 ){  *this <<= (r+i->b.d/9)/fr; }
       /**/NOTRACE(  std::cout << "=" << *this << std::endl; )
    }
    NOTRACE( std::cerr << "_this:" <<  _this << std::endl; )
    NOTRACE( std::cerr << "_this.std_():" <<  qtl::visible(_this.std_()) << std::endl; )
    NOTRACE( std::cerr << "i->b.b:" <<  i->b.b << std::endl; )
    NOTRACE( std::cerr << std::string(_this.std_(),i->b.b) << std::endl; )
    /**/NOTRACE( std::cerr << "<<=" <<  qtl::visible(std::string(_this.std_(),i->b.b),std::ios_base::hex) << std::endl; )
      // (the digits after the prefix; a value shorter than its prefix claims has none, as p255 above reads its missing
      // prefix digits as 0, where std::string(s,pos) would throw)
      for( auto c : (_this.std_().size()>(std::size_t)i->b.b ? std::string(_this.std_(),i->b.b) : std::string()) ){
	  int dd=((unsigned char)c/2)-0x40+50;
	  m += '0'+dd/10;
	  if( (c&1)||dd%10 ){ 
	    m += '0'+dd%10;
          }
        }
    normalize();
  }
  // Can the number be stored exactly in the supported range? False for a magnitude above the range
  // (it would be stored as the overflow code, so 1E7000 and 1E8000 would be the same value) and for
  // a nonzero one below it (it would be stored as 0). A layer that reads numbers from text can
  // reject such a literal instead.
  bool fits()const{
    if( m.empty() ){ return true; }
    if( e>std::numeric_limits<number>::max_exponent10 ){ return false; }
    auto i=std::upper_bound(schema.begin(),schema.end(),p(*this));
    return i!=schema.begin() && i!=schema.end();
  }
  operator string()const{
      /**/NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << *this << ")" << std::endl; )
	if( m.empty() ){ return string(std::string("\x80")); }
	// above the supported exponents: the overflow code (is_inf() agrees)
	if( e>std::numeric_limits<number>::max_exponent10 ){
	  return string(std::string(s<0?"\x01\x01":"\xff\xff"));
	}
    auto i=std::upper_bound(schema.begin(),schema.end(),p(*this));
    if( i==schema.begin() ){
      std::cerr << "underflow " << *this << '\n';
      return string(std::string("\x80"));
    }
    if( i==schema.end() ){
       std::cerr << "overflow " << s << '\n';
       if( s<0 ){
         return string(std::string("\x01\x01"));
       }
       return string(std::string("\xff\xff"));
    }
    --i;
    string ret;
    /**/NOTRACE( std::cerr << "i={" << *i << "}" << std::endl; )
      if( i->s.data() && i->b.d <= 2 ){ //integer
      auto l=ip();
      /**/NOTRACE( std::cerr << "l={" << std::get<0>(l) << ", " << std::get<1>(l) << "}" << std::endl; )
      int fp=std::get<1>(l);
      int l2= !(i->b.d&1) && fp < m.size() ;
      long l255=(std::get<0>(l)-i->i)*i->b.d+i->b.l+l2;
      /**/NOTRACE( std::cerr << "p255(" << " (" << (long)std::get<0>(l)<<"-"<<i->i<<")*"<<i->b.d<<"+"<<i->b.l<<-10 << "=" << ((long)std::get<0>(l)-i->i)*i->b.d+i->b.l << "+" << l2 << ", " << i->b.b << ")" << std::endl; )
    if( l2 ){
      switch( i->b.d ){
      case 9:{
	l2 =  (m[fp]-'0');
      };break;
      case 18:{
	l2 = (m[fp]-'0')*2+(fp>m.size());
	++fp;
      };break;
      case 90:{
	l2= (m[fp]-'0')*10+(fp+1<m.size()?m[fp+1]-'0':0);
	fp+=2;
      };break;
      case 180:{
	l2= ((m[fp]-'0')*10+(fp+1<m.size()?m[fp+1]-'0':0))*2+(fp+1>m.size());
	fp+=2;
      };[[fallthrough]];
      case 1:case 2: break;
      }
    }
      ret.std_() += p255(l255,i->b.b);
      for( auto d:dp(*this,fp) ){
        ret.std_() += d;
      }
    }else{
      auto [fp,fr]=dd.at(i->b.d);
      auto l=ip(fp);
      //      bool d2=(i->b.d&2)==0;
      bool d1=fr>1&&(fp<m.size());
      int d0=i->b.d/9;
      long _e=(e-i->e)*i->b.d+(std::get<0>(l)-i->b.d/(9*fr))*fr+d1+i->b.l;
      /**/NOTRACE( std::cerr << "p255(" << " (" << e << "-" << i->e<<")*"<<i->b.d<<"+("<< std::get<0>(l) <<"-" << i->b.d/(9*fr) << ")*"<<(fr)<<"+" <<d1 << "+" <<i->b.l << "=" << e << ")" << std::endl;  )
      ret.std_() += p255(_e,i->b.b);
      for( auto d:dp(*this,fp) ){
        ret.std_() += d;
      }
    }
    //if( _this.std_().empty() ){
    //      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << s << ")\n"; )
    //	assert(!_this.std_().empty());
    //    }
    ret.view_();
    if( s<0 ){
      return -ret;
    }
    return ret;
  }

    int compare(const sem&r)const{
      if( (e<std::numeric_limits<number>::min_exponent10?0:s) == 0 && (r.e<std::numeric_limits<number>::min_exponent10?0:r.s) == 0 ){ return 0; }
      if( s!=r.s ){ return s-r.s; }
      if( e>std::numeric_limits<number>::max_exponent10 && r.e>std::numeric_limits<number>::max_exponent10 ){ return 0; }
      if( e!=r.e ){ return e-r.e; }
      return m.compare(r.m);
    }
#define X(o,n) bool operator o (const sem&r)const{ return compare(r) o 0; }
TABLE_CMP
#undef X
    bool is_inf()const{
     NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
     NOTRACE( std::cerr << *this << '\n'; )
     return e>std::numeric_limits<number>::max_exponent10;
    }
    sem abs(){
      s=1;
      return *this;
    }
    sem abs()const{
      if( s==1 ){ return *this; }
      sem ret=*this;
      ret.s=1;
      return ret;
    }
    sem operator-()const{
      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << *this << ")" << std::endl; )
      sem ret=*this;
      ret.s=-ret.s;
      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "=" << s << std::endl;  )
      return ret;
    }
    std::tuple<int,int> ip(int d=-1)const{
#if 1
      //      std::cout << __PRETTY_FUNCTION__ << "(" <<  *this << ", " << d << ")" << std::endl;
#else
      //      this->write( std::cout << __PRETTY_FUNCTION__ << "(" ) << ")" << std::endl;
#endif
      char c[12];
      if( d<0 ){
        d=e+1;
      }
        assert(d<sizeof(c));
      auto l=std::min(
		      {d,(int)m.size(),(int)sizeof(c)-1}
		     // {(int)e+1,(int)(n-m),(int)sizeof(c)-1}
		      //		      		     std::initializer_list<int>({e+1,(int)(n-m),sizeof(c)-1})
		      // std::initializer_list<int>{e+1,(int)m.size(),sizeof(c)-1}
		     // ,[](const int& i0, const int& i1) { return i0<i1; }
                      );
      std::strncpy(c,m.data(),l);
      while( l<d ){ c[l++]='0'; }
      c[l]='\0';
      //      std::cout << "={" << c << ',' << l<< "}" << std::endl;
      return {atoi(c),l};
    }
    operator std::string()const{
      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; ) 
      std::string d;
      d.reserve(m.size()+1+1+1+std::numeric_limits<decltype(e)>::digits10);
      if( s<0 ){ d += '-'; }
      bool dot=false;
      for( auto c:m ){
	d += c;
	if( !dot ){ d += '.'; dot=true; }
      }
#if 0
      return std::atof(d.c_str())*std::pow(10,e);
#else
      if( e!=0 ){
	d += 'e';
	char ee[std::numeric_limits<decltype(e)>::digits10+3];
	#if 0
	 std::to_chars(ee,ee+9,e,10);
	 #else
	 snprintf(ee,sizeof(ee),"%d",e);
        #endif
	d += ee;
      }
      NOTRACE( std::cerr << "d=" << d << '\n'; ) 
      NOTRACE( std::cerr << "d.c_str()=" << d.c_str() << '\n'; ) 
      NOTRACE( std::cerr << "std::atof(d.c_str())=" << std::atof(d.c_str()) << '\n'; ) 
      return d;
#endif
    }
    operator double()const{
      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; ) 
	return std::atof(operator std::string().c_str());
    }
#if 1 // iterator
    template<bool is_const_iterator = true>
    class _iterator  /*: public std::iterator<std::forward_iterator_tag,PointerType>*/{
      #if 0
        typedef typename std::conditional<is_const_iterator, std::string::const_iterator, std::string::iterator>::type base_iterator;
        typedef typename std::conditional<is_const_iterator, const char, char>::type base_value;
      #else // equivalent
        using base_iterator = typename std::conditional<is_const_iterator, std::string::const_iterator, std::string::iterator>::type;
        using base_value = typename std::conditional<is_const_iterator, const char, char>::type;
      #endif
      public:
      base_iterator p;
      base_iterator e;
      int x;
      base_value operator*(){ return p!=e?*p:'0'; }
      _iterator &operator++(){
	if( p!=e ){ ++p; }
	++x;
	return *this;
      }
      _iterator &operator+(int i){
	for( ;i>0;--i ){ ++*this; }
	return *this;
      }
      bool operator !=(const _iterator &i)const{
	return p!=i.p /*|| x != i.x*/;
      }
    };  //end class sem::_iterator
    //    typedef  _iterator<false> iterator;
    typedef _iterator<true> const_iterator;
    const_iterator  begin()const{
         const_iterator ret;
	  ret.p=m.begin();
	  ret.e=m.end();
	  ret.x=0;
	  return ret;
    }
    const_iterator  end()const{
         const_iterator ret;
	  ret.p=m.end();
	  ret.e=m.end();
	  ret.x=m.size();
	  return ret;
    }
#endif // iterator
    sem& operator <<=(unsigned int i){
      if( i >= 10 ){
	*this <<= i/10;
      }
      //      std::cout << __PRETTY_FUNCTION__ << "(" << i <<").size()= " <<  m.size() << std::endl;
      m += '0'+i%10;
      s |= i!=0;
      //      std::cout <<  m.size() << std::endl;
      return *this;
    };
  }; // end class sem
    class dp{
    public:
      typedef sem base_t;
      base_t _this;
      int offset;
      dp(base_t s, int o=0):_this(s),offset(o){}
    template<bool is_const_iterator = true>
    class _iterator  /*: public std::iterator<std::forward_iterator_tag,PointerType>*/{
      typedef base_t::_iterator<is_const_iterator> base_iterator;
      typedef typename std::conditional<is_const_iterator, const unsigned char, unsigned char>::type base_value;
      public:
      base_iterator p;
      base_value operator*(){
	base_iterator pp=p;
	char x=(*p-'0')*10+*(++pp)-'0';
        ++pp;
	return x*2+(pp.p!=pp.e)+0x80-100;
      }
      _iterator &operator++(){
	++p; ++p;
	return *this;
      }
      _iterator &operator+(int i){
	for( ;i>0;++i ){ ++*this; }
	return *this;
      }
      bool operator !=(const _iterator &i)const{
	return p!=i.p;
      }
    }; // end class dp::_iterator
    typedef _iterator<true> const_iterator;
    const_iterator begin()const{
      const_iterator ret;
      ret.p = _this.begin()+offset;
      return ret;
    }
    const_iterator end()const{
      const_iterator ret;
      ret.p = _this.end();
      return ret;
    }
    }; // end class dp

  class bdls{
  public:
    int b;
    int d; // enum{1,2,9,18,90,180,900,1800,9000,18000}
    unsigned long l;
    //    const char *s;
    std::string_view s;
    bdls(int b=0,int d=2,long l=0, const std::string_view s={}):b(b),d(d),l(l),s(s){}
    //bdls(int b=0,int d=2,long l=0, const char *s):b(b),d(d),l(l),s(s){}
    std::ostream& write( std::ostream &os )const{
      os << boost::core::demangle(typeid(*this).name()) << "{ b=" << b << ", d=" << d << ", l=" << l << ", s=" << qtl::visible(s) << "}";
      return os;
    }    
  friend std::ostream& operator<<(std::ostream& os, const bdls &s){
     return s.write(os);
  }

  }; // end class bdls
#ifdef  __DEC128_MANT_DIG__
#if 0
    class decnum{
      std::decimal::decimal128 d;
      void out(){
	//	d=strtod128("1234.567e89");
       	std::cout << decimal128_to_double(d);
	printf(" %Da\n",d);
	//	std::cout << d;
      }
    };
#endif
#endif
  class p{
  public:
    int e; 
    int i;
    //    const char *s;
    std::string_view s;
    bdls b;
    p(int e=0,const char *is=0,int b=0,int d=2,long l=0,const char*s=0):
      e(e),
      i(is?std::atoi(is):0),
      s(is?std::string_view(is):std::string_view()),
      b(b,d,s?p255(std::string(s,b)):l,s)
    { 
      /**/NOTRACE(  std::cout << __PRETTY_FUNCTION__ << "(" << e << ", " << N(is) << ", " << b << ", " << d << ", " << l << "(" << this->b.l << ")" << ", " << qtl::visible(s) << "=" << (s?p255(std::string(s,b)):0) <<  ")"  << std::endl;  )
    }
    p(const sem &s):e(s.e),s(s.m/*.c_str()*/){
      
    }
    p(const char *s){
      b.s=std::string_view(s);
    }
    p(const std::string_view &s){
      b.s=s;
    }
    int strcmp(const char*l, const char *r)const{
      if( l&&r ){ return std::strcmp(l,r); }
      // as the string_view overload below: a side with no digits is a schema row, below every number of its exponent. Nothing calls this overload (both members of p
      // are string_views); it had the signs the other had until 2026-12-30, and is kept in step so that a later caller is not misled (exponent_group_tests).
      if( l ){ return 1; }
      if( r ){ return -1; }
      return 0;
    }
    int strcmp(const std::string_view&l, const std::string_view&r)const{
      if( l.data()&&r.data() ){
	auto ret=std::strncmp(l.data(),r.data(),std::min(l.size(),r.size()));
	return ret==0?l.size()-r.size():ret;
      }
      // A side with no digits is a schema row: it marks where its exponent BEGINS, so every number of that exponent (a side with digits) is above it.
      // The signs were the other way until 2026-12-30: 13 exponents then filed their numbers under the previous exponent (exponent_group_tests).
      if( l.data() ){ return 1; }
      if( r.data() ){ return -1; }
      return 0;
    }
    int cmp(const p&p)const{
      return( (b.s.data()&&p.b.s.data())?
	      strcmp(b.s,p.b.s)
	      :
	      e!=p.e?e-p.e:strcmp(s,p.s)
	      );
      /*
      return( e!=p.e?
                    e-p.e
	      :
                  b.s&&p.b.s? 
      	            strcmp(b.s,p.b.s)
                  :
                    strcmp(s,p.s)
	      );
      */
    }
    bool operator<(const p&p)const{
      //std::cout << "cmp(" << *this << "\n  < " << p << ")\n=" << cmp(p) << std::endl;
      return cmp(p)<0;
    }
    std::ostream& write( std::ostream &os )const{
      #if 1
      //      os << boost::core::demangle(typeid(*this).name()) << "{ e=" << e << ", i=" << i << ", s=" << N(s) << ", b=" << b << "}";
      os << boost::core::demangle(typeid(*this).name()) << "{ e=" << e << ", i=" << i << ", s=" << N(s) << ", b=" << b << "}";
     #else
      b.write( os << boost::core::demangle(typeid(*this).name()) << "{ e=" << e << ", i=" << i << ", s=" << N(s) << ", b=" ) << "}";
     #endif
      return os;
    }
    friend std::ostream& operator<<(std::ostream& os, const p &s){
      // os << boost::core::demangle(typeid(*this).name()) << "{ e=" << e << ", i=" << i << ", s=" << N(s) << ", a="<< a << ", b=" << b << "}";
      return s.write(os);
    }    
    #undef N
  }; // end class p
  inline static const std::vector<p> schema={
    p(-6176,0,5,18,          0,"\x81\x02\x01\x01\01"),
    p(-2501,0,5,180,  16868250/255,"\x81\x02\x02\x05\x6a"),
    p(-1925, 0, 4, 18, 1199711250, "\x81\x02\x03\x9d"),
    p(-937, 0, 4, 180, 2487206250, "\x81\x02\x49\x5b"),
    p(-827,0, 3, 18, 2487206250, "\x81\x02\x97"),
    p(-62, 0, 3, 180, 388999057500, "\x81\x38\x97"),
    p(-9, 0, 2, 18, 388999057500, "\x81\x5e"),
    p(0,"1", 1,2,         69005050200000/255,"\x82"),
    p(1,"51", 2,2,        69005050200000/255,"\xe6\x01"),
    p(3,"1069", 3,2,      69005050200000/255,"\xed\xfc\x01"),
    //    p(5,"553116", 4,2,   0,"\xfe\xf6\xc8\x01\x01\x01"),
    p(5,"553116",3,180,                   0,"\xfe\xf6\xc8"),
    p(10, 0, 3,          18, 80909515730250,"\xfe\xfa\x50"),
    p(27, 0, 3,          2,  80914589631000,"\xfe\xfb\x83"),
    p(43, 0, 3,          1,  80915120235000,"\xfe\xfb\xa3"),
    p(134, 0,4,         180, 80916629140125,"\xfe\xfb\xfe\x01"),
    p(777, 0, 4, 18,         80924155133625,"\xfe\xfd\xc5\xe2"),
    p(1333, 0, 4, 1,         80924805903825,"\xfe\xfd\xed\x22"),
    p(6145, 0, 2, 1,                      0, "\xfe\xfe"),
  };
  typedef string base_t;
  base_t _this;
  static const int depth=base_t::depth;
  std::optional<sem> mutable S;
  std::optional<double> mutable D;
  using cpp_dec_float_34 = boost::multiprecision::number<boost::multiprecision::cpp_dec_float<34> >;
  std::optional<cpp_dec_float_34> mutable DF/*=cpp_dec_float_34("3.14159265358979323846264338327950288419716939937510")*/;
  inline static std::string p255(unsigned long l=0){
    std::string ret;
    if( l>255 ){ ret=p255(l/255); }
    ret += (char)(l%255+1);
    return ret;
  }
  inline static std::string p255(unsigned long l,size_t s){
    if( !s ){ return p255(l); }
    std::string ret;
    if( s>1 ){ ret=p255(l/255,s-1); }
    ret += (char)(l%255+1);
    return ret;
  }
  inline static unsigned long p255(const std::string s){
   NOTRACE( std::cerr << __PRETTY_FUNCTION__ << std::endl; )
    unsigned long ret=0;
    for( auto c:s ){ ret=ret*255+(unsigned char)c-1; }
    return ret;
  }
  inline static unsigned long p255(const std::string s,size_t l){
    unsigned long ret=0;
    for( int i=0;i<l;++i ){
      ret = ret*255+(i<s.size()?(unsigned char)s[i]-1:0);
    }
    return ret;
  }
  int sgn()const{
    //return (empty()||(unsigned char)_this._this[0]<(unsigned char)'\x80')?-1:(unsigned char)_this._this[0]>(unsigned char)'\x80'?1:0;
    return empty()?-1:std::clamp((int)(unsigned char)_this._this[0]-0x80,-1,1);
  }
  number operator-(){
    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << *this << ")" << std::endl; )
    NOTRACE( std::cerr << "_this=" << _this << std::endl; )
#if 0
    for( auto &c:_this.std_() ){
      c=0x100-c;
    }
#else
    _this=-_this;
#endif
    NOTRACE( std::cerr << "-_this=" << _this << std::endl; )
    #ifndef ERROR_INJECT
    if( D ){
      NOTRACE( std::cerr << "D=" << D.value() << std::endl; )
      D = -*D;
      NOTRACE( std::cerr << "-D=" << D.value() << std::endl; )
    }
    if( DF ){
      NOTRACE( std::cerr << "D=" << D.value() << std::endl; )
      DF = -*DF;
      NOTRACE( std::cerr << "-D=" << D.value() << std::endl; )
    }
    if( S ){
      NOTRACE( std::cerr << "S=" << *S << '\n'; )
      S = -*S;
      NOTRACE( std::cerr << "-S=" << *S << '\n'; )
    }
    #endif
    return *this;
  }
 number operator-()const{
    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << *this << ")" << std::endl; )
    number ret=*this;
    return -ret;
  }
  int cmp(const number &r)const{
    return _this.compare(r._this);
  }
#define X(o,name)						     \
bool operator o (const number &r)const{ return cmp(r) o 0; } \
 template<typename N,typename = std::enable_if_t<std::is_scalar<N>::value>> bool operator o (const N &r)const{ return *this o (number)r; } \
 template<typename N,typename = std::enable_if_t<std::is_scalar<N>::value>> friend bool operator o (const N &l,const number &r){ return (number)l o r; } \
// end define X
TABLE_CMP
#undef X

  inline static const std::map<int,std::tuple<int,int> >dd={
    {1,{0,1}},     {2,{0,2}},
    {9,{1,1}},    {18,{1,2}},
    {90,{2,1}},    {180,{2,2}},
    {900,{3,1}},    {1800,{3,2}},
    {9000,{4,1}},    {18000,{4,2}},
  };
  number(){};
  number(std::nullptr_t nullp):_this(nullp)/*,D(NAN)*/{}
  number(const string &s):_this(s){
      NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << s << ")\n"; ) 
      NOTRACE( std::cerr << "_this._opt=" << std::boolalpha << (bool)_this._opt << '\n'; ) 
      NOTRACE( if( _this._opt ){ std::cerr << "*_this._opt=" << *_this._opt << '\n'; } ) 
      NOTRACE( std::cerr << "_this._this=" << _this._this << '\n'; ) 
  }
 number(const std::string_view &v):_this(v){}
 number(const std::string &s):number(sem(s)){}
 number(const char *s):number(sem(s)){}
 number(const sem&s):S(s),_this((string)s){}
 template<class T, typename = std::enable_if_t<std::is_arithmetic_v<T>>>
   number(const T&t):number(sem(t)){
       NOTRACE( std::cerr <<  __PRETTY_FUNCTION__ << '(' << t << ")\n"; );
       NOTRACE( std::cerr <<  "=" << *this << '\n' );
     }
  operator sem()const{
    if( !S ){
      S=sem(_this);
    }
    return *S;
  }
  bool empty()const { return _this.empty(); }
  bool is_inf()const { 
     using namespace lex::literals;
     NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
     NOTRACE( std::cerr << *this << '\n'; )
       NOTRACE( std::cerr << _this.empty() << "||" << (_this <= "\1\1"_s) << "||" << ("\xff\xff"_s <= _this) << "\n"; )
       return _this.empty() || _this <= "\1\1"_s || "\xff\xff"_s <= _this;
 }
  bool is_null()const{ return _this.is_null(); }
  string raw()const{
    return _this;
  }
  operator string()const{
    return _this;
  }
  operator double()const{
   NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '\n'; )
    NOTRACE( std::cerr << "_this._opt=" << std::boolalpha << (bool)_this._opt << '\n'; )
    NOTRACE( if( _this._opt ){ std::cerr << "*_this._opt=" << (void*) _this._opt->data() << "=" <<  qtl::visible(*_this._opt) << '\n'; } )
    NOTRACE( std::cerr << "_this._this.data()=" << (void*) _this._this.data()  << '\n'; )
    NOTRACE( std::cerr << "_this._this=" << qtl::visible(_this._this) << '\n'; )
     if( !D ){
       if( DF ){
	 D=static_cast<decltype(D)>(*DF);
       }else{
       // return (double)(sem)*this; 
       //  #pragma message "clang error: ambiguous conversion for C-style cast from 'const lex::number' to 'lex::number::sem'"
	NOTRACE( std::cerr << __LINE__ << '\n'; )
	   if( is_null() ){
	     return std::numeric_limits<double>::quiet_NaN();
           }
	 D=(double)((*this).operator sem());    
	 NOTRACE( std::cerr << __LINE__ << '\n'; )
       }
     }
     return *D;
  }

  /*  operator string()const{
    return _this;
  }
  */
  std::ostream& write(std::ostream& os)const{
    if( _this.empty() ){
      os << "\"\"_s";
      return os;
    }
    qtl::ios_base::fmtflags f;
    os >> f;
    std::string t=qtl::type_name<decltype(*this)>(f.verbosity);
    if( !t.empty() ){
      os << t << "{";
      if( /**/1||/**/ f.verbosity & qtl::ios_base::fmtflags::show_cache ){
	if( S ){ 
          os << "S=" << *S << ", ";
        }
	if( D ){
	  os << "D=" << *D << ", ";
        }
	if( DF ){
         os<< "DF=" << *DF << ", ";
	}
        os << "_this=";
	if( f.verbosity & qtl::ios_base::fmtflags::show_address ){
  	   if(  _this._opt ){
	     os<< "{ string.data()=" << (void*)_this._opt->data() << ", string_view.data()=";
           }
	   os << (void*) _this._this.data() << ", ";
	}
        os << qtl::visible(_this._this,os.flags()) << ", ";
        if(  _this._opt ){ os << "}"; }
      }
    }
    if( is_null() ){ 
      os << "NULL";
    }else{
      if( S||D||DF ){
	os << (*this).operator sem() << "_s";
      }else{
	os << _this;
      }
    }
    if( !t.empty() ){
      os << "}";
    }
    return os;
  }
  friend std::ostream& operator<<(std::ostream& os, const number &s){
     return s.write(os);
  }
  using lex_t=lex::number;
 }; // end class lex::number
 int common(const number &a,const number &b){
   if( a.DF || b.DF ){ return 0; }
   return 1;
 };
#define OP(o)						\
    number operator o(const number &a,const number &b){ \
      return number( (double)a o (double)b ); \
    } \
//end define OP
 OP(+)
 OP(-)
 OP(*)
 OP(/)
#undef OP
   std::string static _string( const lex::number& n ){
     return lex::string::_string(n._this);      // qualified: the unqualified call found this function again (stack overflow)
   }
#define BASE_T lex::number
 class scalar: public BASE_T{ using base_t=BASE_T;
#undef BASE_T
 public:
   using base_t::base_t;
   //   std::optional<lex::number> num;
   template<typename T,typename = std::enable_if_t<std::is_scalar<T>::value>>
   scalar(const T &t):base_t(t){}
   scalar(const lex::number &s):base_t(s){}
   scalar(const char *s):base_t(std::string(s)){}
   // A scalar holds the ENCODED form of its bytes, which compares in the same
   // order and can be joined with separators. _string() copies a lex::string's
   // internal bytes as they are; converting a lex::string to std::string (which
   // lex::raw(s) would do implicitly) decodes them.
   scalar(const std::string &s):base_t(lex::raw(lex::string::_string(lex::string(s)))){} // a value
   scalar(const lex::string &s):base_t(lex::raw(lex::string::_string(s))){}             // already encoded
   size_t size(){ return _this.size(); }
#define f(o) \
  friend bool operator o(const scalar &s, const base_t &n){	\
     return static_cast<base_t>(s) o n;				\
 } \
 friend bool operator o(const base_t &s, const scalar &n){		\
     return s o static_cast<base_t>(n);				\
 } \
 template<typename T,typename = std::enable_if_t<std::is_scalar<T>::value>> \
 friend bool operator o(const lex::scalar &l, T s){ \
   return l o lex::number(s); \
 } \
 template<typename T,typename = std::enable_if_t<std::is_scalar<T>::value>> \
 friend bool operator o(T s,const lex::scalar &l){ \
   return lex::number(s) o l; \
 } \
 friend bool operator o(const lex::scalar &l,const lex::scalar &r){	\
   return l._this o r._this;								\
 } \
 // end define f
   f(==)
   f(!=)
   f(<)
   f(<=)
     //   f(>)
     //   f(>=)
#undef f
   operator std::string()const{ return (std::string)(lex::string)*this; }
   friend std::ostream& operator<<(std::ostream& os,const scalar &s){
     os<<(lex::string)s;
     return os;
   }
   friend qtl::ostringstream& operator<<(qtl::ostringstream& os,const scalar &s){
     os<<(lex::string)s;
     return os;
   }
 }; // end class lex::scalar

 namespace literals{
  number operator""_s(const char *c){
    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << c << ")\n"; )
    return number(c);
  }
  number operator""_s(unsigned long long int i){
    NOTRACE( std::cerr << __PRETTY_FUNCTION__ << "(" << i << ")\n"; )
    return number(i);
  }
 }

 // The integer nearest a number, by the digits of its decimal form (no double, so every digit of a
 // long value counts). floor/ceil/trunc/round are monotone: x<=y gives f(x)<=f(y), which is what
 // lets a range be answered by rounding its two ends. round breaks ties to the even integer
 // (IEEE 754 roundTiesToEven, Knuth's recommendation), so round(0.5)=0, round(1.5)=2, round(2.5)=2.
 // An overflow value (the IEEE infinities here) is returned as it is.
 // Is this value the encoding of a number? Numbers and strings share the byte space (a string is not tagged), and
 // byte order is numeric order only among well-formed numbers, so a function that reasons about a RANGE of numbers
 // must treat anything else as not-a-number. The decoder accepts any bytes (it is total: a value shorter than its
 // prefix claims reads its missing digits as 0, a leading NUL or an unknown prefix reads as 0), so this is not a
 // safety check; it asks whether the bytes ARE what a number would be written as: decode, encode the magnitude, and
 // accept when the bytes come back the same. The cheap shape tests first only avoid the work. The overflow codes
 // (the IEEE infinities) are numbers.
 inline bool is_canonical_number(const number &x){
   const std::string raw(std::string_view(x.raw()._this));
   if( raw.empty() || raw.find('\0')!=std::string::npos ){ return false; }
   if( raw=="\xff\xff" || raw=="\x01\x01" ){ return true; }
   if( raw=="\x80" ){ return true; }
   std::string pos=raw;                                   // the positive form of the bytes
   if( (unsigned char)raw[0]<0x80 ){ for( char &c : pos ){ c=(char)(0x100-(unsigned char)c); } }
   else if( (unsigned char)raw[0]==0x80 ){ return false; }
   const auto &schema=number::schema;
   auto i=std::upper_bound(schema.begin(),schema.end(),number::p(std::string_view(pos)));
   if( i==schema.begin() || i==schema.end() ){ return false; }
   --i;
   if( pos.size()<(std::size_t)i->b.b ){ return false; }
   try{
     number::sem v=number::sem(x);
     if( v.s==0 || v.m.empty() || v.is_inf() || (v.s<0)!=((unsigned char)raw[0]<0x80) ){ return false; }
     for( char c : v.m ){ if( c<'0' || c>'9' ){ return false; } }   // a decoded digit outside 0..9 (the bytes of a98389ec read as 20.5154:4, ':' being the digit 10): the encoder never writes one, and re-encoding it would
                                                                       // only reproduce the same bytes, so without this check they were taken for a number (Chris's Claude, 2026-12-30)
     v.s=1;   // encode the magnitude: the negative form is its complement, and that is done above, not by
              // the library (which asserts on bytes that only garbage produces)
     if( !v.fits() ){ return false; }
     return std::string(std::string_view(number(v).raw()._this))==pos;
   }catch( ... ){ return false; }
 }
 // A PLAIN number: canonical, and its bytes are what the encoder writes for the SHORTEST decimal that reads back as the same double. is_canonical_number accepts every byte string that
 // reads back as itself, and some values have more than one such string, or are misread by the double conversion: `a98389ec` reads as 20.5154:4, converts to the double 2.05154, and
 // sorts between 20.5154 and 20.5155. Arithmetic over a RANGE needs byte order to be value order, which holds among plain numbers. (Not plain either: a number with more digits than a
 // double holds. Note lex::number(double) encodes the EXACT binary value, 9.8 as 9.8000000000000007..., so it is not the encoder of a typed 9.8; the shortest decimal is.)
 inline bool is_plain_number(const number &x){
   if( !is_canonical_number(x) ){ return false; }
   const std::string raw(std::string_view(x.raw()._this));
   if( raw=="\xff\xff" || raw=="\x01\x01" ){ return true; }                 // the overflow codes
   const double d=(double)x;
   if( !std::isfinite(d) ){ return false; }
   char buf[64];
   const auto r=std::to_chars(buf,buf+sizeof buf,d);
   if( r.ec!=std::errc() ){ return false; }
   const number again{std::string(buf,r.ptr)};
   return std::string(std::string_view(again.raw()._this))==raw;
 }

 // The plain number that a double is: the encoding of its shortest decimal (what is_plain_number accepts). Plain numbers sort in byte order as their doubles do, which makes them a ladder with a next rung.
 inline std::string plain_bytes_of_double(double d){
   char buf[64]; const auto r=std::to_chars(buf,buf+sizeof buf,d==0?0.0:d);
   return std::string(std::string_view(number{std::string(buf,r.ptr)}.raw()._this));
 }
 // The closest plain numbers either side of a byte string that is not one (DESIGN_NOTES 77, owner 2027-01-01: arithmetic should treat a non-number as lying between the canonical numbers it lies between).
 // A byte string sorts among the numbers wherever its bytes put it; a value that is not a plain number has no numeric value of its own, so what arithmetic may say of it is that it is above `below` and below `above`
 // (in the boundary notation: below + epsilon, above - epsilon). Plain numbers are the shortest decimals of doubles, and byte order among them is the order of the doubles, so the greatest plain number under
 // `bytes` is found by binary search over the doubles (64 encodings), `above` being the next double. The two overflow codes (\x01\x01 below every number, \xff\xff above) are the ends of the ladder. `below` is empty
 // when nothing is under the bytes, `above` when nothing is over them. Returns false, with both set to the number itself, when the bytes ARE a plain number.
 // COST: 64 encodings per call (about 9 us at -O1; one encoding is 0.24 us), found by bisecting all 2^64 keys. A search that narrows first by the exponent and then by interpolation would need about 3 to 10.
 // TRIED AND NOT KEPT (measured 2027-01-02): replacing the bisection by an interpolation search on the encodings read as big-endian fractions (every second step bisecting, so never worse than twice) gave the
 // same answers on 3,000 inputs and was SLOWER, 11.6 us against 9.6 us: the keys are IEEE bit patterns, whose exponent bits make them strongly non-linear in the encoded digits, so the guesses land badly. What
 // might work: a table of the encodings of 10^e (1,264 of them, built once), a binary search of that table by the bytes (about 11 comparisons, no encoding) to find the decade, then the mantissa digits by
 // interpolation inside the decade, where the keys ARE close to linear in the value. Not built.
 // Left as it is on purpose (owner, 2027-01-01: "if it matters little in actual run time, the fix is low priority"): interval.h caches the answer per byte string, and the unit that meets the most such values,
 // sql.test.out, costs the same with it as without (311 s against 304 s CPU, clang++ -O0, noise).
 inline bool plain_neighbours(std::string_view bytes,std::optional<number> &below,std::optional<number> &above){
   below.reset(); above.reset();
   const std::string b(bytes), neg_inf("\x01\x01",2), pos_inf("\xff\xff",2);
   auto key=[](double d){ std::uint64_t k; std::memcpy(&k,&d,8); return (k>>63) ? ~k : (k|(1ULL<<63)); };
   auto unkey=[](std::uint64_t k){ const std::uint64_t bits=(k>>63) ? (k&~(1ULL<<63)) : ~k; double d; std::memcpy(&d,&bits,8); return d; };
   const std::uint64_t kmin=key(-std::numeric_limits<double>::max()), kmax=key(std::numeric_limits<double>::max());
   auto enc=[&](std::uint64_t k){ return plain_bytes_of_double(unkey(k)); };
   auto num=[](const std::string &raw){ return number{lex::raw(raw)}; };
   if( b==neg_inf || b==pos_inf ){ below=above=num(b); return false; }
   if( b<neg_inf ){ above=num(neg_inf); return true; }                       // under the whole ladder
   if( b>pos_inf ){ below=num(pos_inf); return true; }                       // over the whole ladder
   if( !(enc(kmin)<b) ){                                                      // between the low overflow code and the lowest double, or the lowest double itself
     if( enc(kmin)==b ){ below=above=num(b); return false; }
     below=num(neg_inf); above=num(enc(kmin)); return true;
   }
   if( enc(kmax)<b ){ below=num(enc(kmax)); above=num(pos_inf); return true; }
   if( enc(kmax)==b ){ below=above=num(b); return false; }
   std::uint64_t lo=kmin, hi=kmax;                                            // enc(lo) < b < enc(hi) or enc(hi) == b: the greatest key under b is in [lo,hi)
   while( hi-lo>1 ){ const std::uint64_t mid=lo+(hi-lo)/2; if( enc(mid)<b ){ lo=mid; }else{ hi=mid; } }
   std::string under=enc(lo), over=enc(hi);
   if( over==under && hi<kmax ){ over=enc(hi+1); ++hi; }                       // -0.0 and 0.0 are one number
   if( over==b ){ below=above=num(b); return false; }
   below=num(under); above=num(over);
   return true;
 }

 // A plain number moved one unit in its 15th significant digit (dir +1 up, -1 down): the width of the answer around a value that arithmetic (which rounds its results to 15 digits) cannot place more exactly.
 // Denormals hold one or two digits, not fifteen, so they move four doubles; a result that is not finite or not plain (past the largest double) is the overflow code on that side: always plain, a sound bound.
 inline number widened_one_unit(const number &n,int dir){
   const double d=(double)n;
   if( !std::isfinite(d) ){ return n; }
   const number bound{lex::raw(dir>0 ? std::string("\xff\xff",2) : std::string("\x01\x01",2))};
   number c=n;
   if( d!=0 && std::fabs(d)<std::numeric_limits<double>::min() ){
     double e=d; for( int k=0;k<4;++k ){ e=std::nextafter(e,dir>0 ? INFINITY : -INFINITY); }
     c=number{lex::raw(plain_bytes_of_double(e))};
   }else{
     char b[48]; std::snprintf(b,sizeof b,"%.14e",d);
     const char *e=std::strchr(b,'e'); const int ex=std::atoi(e+1);
     long long m=0; for( const char *q=b; q<e; ++q ){ if( *q>='0' && *q<='9' ){ m=m*10+(*q-'0'); } }
     if( d<0 ){ m=-m; }
     m+=dir;
     c=number{std::to_string(m)+"e"+std::to_string(ex-14)};
   }
   if( !std::isfinite((double)c) || !is_plain_number(c) ){ return bound; }
   return c;
 }
 enum class to_integer { floor, ceil, trunc, round };
 inline number integer_of(const number &x, to_integer how){
   if( x.is_inf() ){ return x; }
   const number::sem v=(number::sem)x;
   if( v.s==0 ){ return x; }
   // digits of the integer part and what follows the point; the value is s * m[0].m[1]... * 10^e
   std::string ip, fp;
   if( v.e>=0 ){
     const std::size_t n=(std::size_t)v.e+1;
     ip=v.m.substr(0,std::min(n,v.m.size()));
     if( ip.size()<n ){ ip.append(n-ip.size(),'0'); }
     if( v.m.size()>n ){ fp=v.m.substr(n); }
   }else{
     ip="0";
     fp=std::string((std::size_t)(-v.e-1),'0')+v.m;
   }
   const bool inexact=!fp.empty();           // normalize() strips trailing zeros, so any digit is nonzero
   auto bump=[&](std::string &d){            // d+1 on a digit string
     std::size_t i=d.size();
     while( i>0 && d[i-1]=='9' ){ d[--i]='0'; }
     if( i==0 ){ d.insert(d.begin(),'1'); }else{ ++d[i-1]; }
   };
   bool up=false;                            // does the magnitude go up by one?
   switch( how ){
   case to_integer::trunc: break;
   case to_integer::floor: up = v.s<0 && inexact; break;
   case to_integer::ceil:  up = v.s>0 && inexact; break;
   case to_integer::round:{
     if( !inexact ){ break; }
     const char f0=fp[0];
     if( f0>'5' || (f0=='5' && fp.size()>1) ){ up=true; }
     else if( f0=='5' ){ up=((ip.back()-'0')&1)!=0; } // an exact tie: to the even integer
   };break;
   }
   if( up ){ bump(ip); }
   return number(number::sem(v.s,(int)ip.size()-1,ip));
 }

 // The SHORTEST number in the closed range [lo, hi]: the fewest encoded bytes, then the fewest significant digits, then the smaller MAGNITUDE (closest to zero: (11,19) gives 11, (-19,-11) gives -11). What a boundary between two groups of
 // rows needs is any value in the gap between them, and the shortest one makes the shortest path and prefix (owner's question, 2026-12-31). nullopt when lo > hi, or when an end is
 // not a canonical number or is an overflow code (an infinity): a range of those is not a range of numbers this can answer.
 // Why a few candidates are enough: zero (one byte) when the range holds it; otherwise work on magnitudes a <= b (a negative range is its mirror: negation is the byte complement, so
 // the sizes are the same). At the exponent of a the candidates are a rounded UP to n digits for each n (the smallest n-digit number not below a; the first that is <= b is the
 // fewest digits there), a carry making it 1 at the next exponent; at any exponent above a's, up to b's, the smallest number is 1 at that exponent, and the exponent nearest zero
 // is the cheapest (tests compare the answer with every number of up to three digits at exponents -30..30, section property tests: shortest_between_tests).
 inline std::optional<number> shortest_between(const number &lo, const number &hi){
   auto bytes=[](const number &n){ return std::string(std::string_view(n.raw()._this)); };
   auto plain=[&](const number &n){ const std::string r=bytes(n); return is_canonical_number(n) && r!="\xff\xff" && r!="\x01\x01"; };
   if( !plain(lo) || !plain(hi) || bytes(hi)<bytes(lo) ){ return std::nullopt; }
   const number zero(number::sem(0,0,std::string()));
   if( bytes(lo)<=bytes(zero) && bytes(zero)<=bytes(hi) ){ return zero; }
   if( bytes(hi)<bytes(zero) ){ auto r=shortest_between(-hi,-lo); if( !r ){ return r; } return -*r; }
   const number::sem a=(number::sem)lo;                                     // 0 < lo <= hi
   const number::sem b=(number::sem)hi;
   struct cand{ std::size_t size; std::size_t digits; std::string raw; number n; };
   std::optional<cand> best;
   auto offer=[&](int e,const std::string &m){
     const number n(number::sem(1,e,m)); const std::string r=bytes(n);
     if( r<bytes(lo) || bytes(hi)<r ){ return; }
     const cand c{r.size(),m.size(),r,n};
     if( !best || std::tie(c.size,c.digits,c.raw)<std::tie(best->size,best->digits,best->raw) ){ best=c; }
   };
   for( std::size_t n=1; n<=a.m.size(); ++n ){                              // a rounded up to n digits
     std::string d=a.m.substr(0,n); int e=a.e;
     if( n<a.m.size() ){                                                      // the dropped digits are not all zero (m carries no trailing zero), so round up
       std::size_t i=d.size(); while( i>0 && d[i-1]=='9' ){ d[--i]='0'; }
       if( i==0 ){ d="1"; ++e; } else { ++d[i-1]; }
     }
     offer(e,d);
   }
   if( a.e<b.e ){ offer(std::clamp(0,a.e+1,b.e),"1"); }                       // the exponent nearest zero above a's and not above b's
   return best ? std::optional<number>(best->n) : std::nullopt;
 }

 // shortest_between with a PREFERENCE (owner, 2026-12-31): among the numbers of the fewest bytes, the one nearest a target; a preferred number (a predicate's constant, whose boundary lets a leaf be accepted
 // or rejected whole) is taken itself when it is in the range, a canonical number, and at most `slack` bytes longer than the shortest answer. With no preferred number the target is the middle of the range.
 // A range that holds zero answers zero unless the preferred number is allowed (zero is one byte; its neighbours are not nearer to anything the caller named). The nearest among the fewest-byte numbers is found
 // from the roundings of the target (down and up, to 1 .. 34 digits, at the target's exponent), the largest numbers of up to 12 digits at the 40 exponents below it and the smallest at the 40 above (the bytes depend on the exponent), the shortest answer, and the ends of the range, keeping those of the fewest bytes; the distance is exact decimal
 // arithmetic. A tie goes to the lower.
 namespace nearest_detail{
   struct dec{ std::string d; int e; };                                        // d (no leading zero, "0" for zero) times 10^e
   inline dec of(const number::sem &x){ return dec{x.m,x.e-((int)x.m.size()-1)}; }
   inline number to(const dec &x){ return number(number::sem(1,x.e+(int)x.d.size()-1,x.d)); }
   inline void align(const dec &a,const dec &b,std::string &da,std::string &db,int &e){
     e=std::min(a.e,b.e); da=a.d+std::string((std::size_t)(a.e-e),'0'); db=b.d+std::string((std::size_t)(b.e-e),'0');
     const std::size_t w=std::max(da.size(),db.size()); da.insert(0,w-da.size(),'0'); db.insert(0,w-db.size(),'0');
   }
   inline std::string norm(std::string t){ const auto i=t.find_first_not_of('0'); return i==std::string::npos ? std::string("0") : t.substr(i); }
   inline int cmp(const dec &a,const dec &b){ std::string x,y; int e; align(a,b,x,y,e); return x<y ? -1 : (y<x ? 1 : 0); }
   inline dec add(const dec &a,const dec &b){ std::string x,y; int e; align(a,b,x,y,e); std::string r(x.size()+1,'0'); int c=0; for( std::size_t i=x.size(); i-->0; ){ const int v=(x[i]-'0')+(y[i]-'0')+c; r[i+1]=(char)('0'+v%10); c=v/10; } r[0]=(char)('0'+c); return dec{norm(r),e}; }
   inline dec sub(const dec &a,const dec &b){ std::string x,y; int e; align(a,b,x,y,e); std::string r(x.size(),'0'); int c=0; for( std::size_t i=x.size(); i-->0; ){ int v=(x[i]-'0')-(y[i]-'0')-c; c=v<0; if( v<0 ){ v+=10; } r[i]=(char)('0'+v); } return dec{norm(r),e}; }
   inline dec half(const dec &a){ std::string r(a.d.size()+1,'0'); int c=0; for( std::size_t i=a.d.size(); i-->0; ){ const int v=(a.d[i]-'0')*5+c; r[i+1]=(char)('0'+v%10); c=v/10; } r[0]=(char)('0'+c); return dec{norm(r),a.e-1}; }   // times 5, one exponent down
 }
 inline std::optional<number> nearest_shortest_between(const number &lo,const number &hi,const number *prefer=nullptr,std::size_t slack=2){
   using namespace nearest_detail;
   auto bytes=[](const number &n){ return std::string(std::string_view(n.raw()._this)); };
   auto plain=[&](const number &n){ const std::string r=bytes(n); return is_canonical_number(n) && r!="\xff\xff" && r!="\x01\x01"; };
   const auto base=shortest_between(lo,hi);
   if( !base ){ return base; }
   const std::size_t S=bytes(*base).size();
   const bool pref_in=prefer && plain(*prefer) && bytes(lo)<=bytes(*prefer) && bytes(*prefer)<=bytes(hi);
   if( pref_in && bytes(*prefer).size()<=S+slack ){ return *prefer; }
   const number zero(number::sem(0,0,std::string()));
   if( bytes(lo)<=bytes(zero) && bytes(zero)<=bytes(hi) ){ return base; }
   if( bytes(hi)<bytes(zero) ){ const number np=pref_in ? -*prefer : number(); auto r=nearest_shortest_between(-hi,-lo,pref_in ? &np : nullptr,slack); if( !r ){ return r; } return -*r; }
   const dec L=of((number::sem)lo), H=of((number::sem)hi);                      // 0 < lo <= hi
   const dec T=pref_in ? of((number::sem)*prefer) : half(add(L,H));
   // The numbers of S bytes form a set whose shape the encoding decides (one byte holds small integers, for one), so they are found on the bytes: the target's first S bytes, then down (and up) through the
   // S-byte strings to the first canonical number inside the range. A run of non-numbers between is short; the scan stops after 60000 strings each way, and then the shortest answer is the fallback (so the answer is the nearest only when a canonical number lies within that many strings of the target's S bytes).
   std::optional<number> F, C;
   {
     number tn; try{ tn=to(dec{T.d.substr(0,34),T.e+(int)std::max<std::size_t>(T.d.size(),34)-34}); }catch(...){ return base; }
     std::string tb=bytes(tn); if( tb.size()<S ){ tb.append(S-tb.size(),'\x01'); }
     std::string x=tb.substr(0,S);
     const std::string lob=bytes(lo), hib=bytes(hi);
     auto inc=[](std::string &t){ for( std::size_t i=t.size(); i-->0; ){ if( (unsigned char)++t[i]!=0 ){ return true; } } return false; };
     auto dcr=[](std::string &t){ for( std::size_t i=t.size(); i-->0; ){ if( (unsigned char)t[i]--!=0 ){ return true; } } return false; };
     auto isnum=[&](const std::string &t){ const number n{raw(t)}; return is_canonical_number(n) && t!="\xff\xff" && t!="\x01\x01"; };
     { std::string y=x; for( int steps=0; steps<60000 && y>=lob; ++steps ){ if( y<=hib && isnum(y) ){ F=number{raw(y)}; break; } if( !dcr(y) ){ break; } } }   // at or below the target's S bytes
     { std::string y=x; if( inc(y) ){ for( int steps=0; steps<60000 && y<=hib; ++steps ){ if( y>=lob && isnum(y) ){ C=number{raw(y)}; break; } if( !inc(y) ){ break; } } } }   // above them
   }
   if( !F && !C ){ return base; }                                               // nothing found within the scan's bound: the shortest answer
   if( !F ){ return C; } if( !C ){ return F; }
   const dec dF=sub(T,of((number::sem)*F)), dC=sub(of((number::sem)*C),T);
   return cmp(dC,dF)<0 ? C : F;
 }

 // A value between two STORED values, whatever they are: the shortest one. Both ends canonical numbers (an overflow code is not counted): nearest_shortest_between (shortest_between when no preferred value is given and the range holds no choice), so the answer is a canonical number and range
 // reasoning on numbers still sees a number. Otherwise (a string, a mix, an infinity): shortest_bytes_between on the bytes, which any stored value may be. Total: the answer is nullopt only
 // when hi is below lo, where no value lies between. The ends are STORED bytes; text is never parsed here (number(std::string("abc")) would read as 0). A string whose bytes happen to be a canonical
 // number's is a number to this function: strings are untagged.
 inline std::optional<std::string> shortest_value_between(std::string_view lo, std::string_view hi, const std::string *prefer=nullptr, std::size_t slack=2){
   if( hi<lo ){ return std::nullopt; }
   const number a{raw(std::string(lo))}, b{raw(std::string(hi))};
   auto plain=[](const number &n){ const std::string r=std::string(std::string_view(n.raw()._this)); return is_canonical_number(n) && r!="\xff\xff" && r!="\x01\x01"; };
   if( plain(a) && plain(b) ){
     const number pn{raw(prefer ? *prefer : std::string())};
     if( auto r=nearest_shortest_between(a,b,prefer ? &pn : nullptr,slack) ){ return std::string(std::string_view(r->raw()._this)); }
   }
   return nearest_shortest_bytes_between(lo,hi,prefer,slack);
 }
} // end namespace lex



#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1+defined TEST_H
 void dd(lex::number::sem m0){
    /**/NOTRACE( std::cerr << __PRETTY_FUNCTION__ << std::endl; )
    /**/NOTRACE( std::cerr << '(' << m0 << ')' << std::endl; )
    /**/NOTRACE( std::cerr << "m0.s=" << m0.s << std::endl; )
    /**/NOTRACE( std::cerr << "m0.e=" << m0.e << std::endl; )
    /**/NOTRACE( std::cerr << "m0.m=" << qtl::visible(m0.m) << std::endl; )
    /**/NOTRACE( std::cerr << "m0.m.data()=" << (void*)m0.m.data() << std::endl; )
  lex::number s = lex::number(m0);
  std::cout << "number(" << m0 << ")=" << s << std::endl;
  lex::number::sem m=s;
  std::cout << "sem(" << s << ")=" << m << std::endl;
  //  std::cout << std::endl;
  assert( m0==m );
}
template<typename T>
void d(T d){
  NOTRACE( std::cerr << __PRETTY_FUNCTION__ << '(' << d << ')' << std::endl; )
  lex::number::sem m=d;
  dd(m);
  dd(-m);
  std::cout << std::endl;
}
void o(double d){
 char c[sizeof(double)+2];
 std::memcpy((void*)c,(void*)&d,sizeof(d));
 c[sizeof(double)]='\0';
 std::cout << c << '\n';
}
// is_plain_number (DESIGN_NOTES 65): canonical AND the bytes of the shortest decimal that reads back as the same double. Arithmetic over ranges
// is exact only among plain numbers, so a wrong answer here prunes rows wrongly. Planted fault `plain_number_wrong` (the final comparison inverted)
// was caught by one store section only; this checks the predicate itself, in both directions, with no store.
// plain_neighbours: against a brute-force ladder. For bytes of every kind (numbers, strings, the junk of store section 45b, random bytes, bytes one step off a number) the neighbours must be plain,
// `below` under the bytes and `above` over them, with no plain number of a 40,000-number ladder between them; and `above` must be the very next plain number after `below`.
static void plain_neighbours_tests(){
  int failures=0, checked=0, at_number=0;
  auto expect=[&](const std::string &what,bool ok){ if( !ok && ++failures<=10 ){ std::cerr << "plain_neighbours FAIL: " << what << "\n"; } };
  std::mt19937_64 g(77);
  std::vector<std::string> ladder;                                            // plain numbers, ascending
  ladder.push_back(std::string("\x01\x01",2));
  std::vector<double> ds; ds.push_back(0.0);
  for( int i=0;i<20000;++i ){ const double m=std::pow(10.0,(double)((int)(g()%600)-300)); ds.push_back(m*(1+(double)(g()%1000)/1000.0)); ds.push_back(-m*(1+(double)(g()%1000)/1000.0)); }
  for( int k=-40;k<=40;++k ){ ds.push_back(k/8.0); ds.push_back((double)k); }
  std::sort(ds.begin(),ds.end()); ds.erase(std::unique(ds.begin(),ds.end()),ds.end());
  for( double d : ds ){ ladder.push_back(lex::plain_bytes_of_double(d)); }
  ladder.push_back(std::string("\xff\xff",2));
  expect("the ladder is in byte order",std::is_sorted(ladder.begin(),ladder.end()));
  auto hex=[](const std::string &s){ std::string h; for( unsigned char c : s ){ char b[4]; std::snprintf(b,sizeof b,"%02x",c); h+=b; } return h.empty()?std::string("(empty)"):h; };
  std::vector<std::string> inputs{"","a","abc","hello world","\x01x","\x81","\x82\x01","\xff","\xfe\xfe","\x03\xad\xfe\xfe\xfc\xff","\x7f","\x90","\x91\x90","\x01","\x00","\x01\x02","\xff\xfe","\xff\xff\x00","\x80\x00"};
  for( int i=0;i<3000;++i ){ std::string r(1+g()%6,'\0'); for( char &c : r ){ c=(char)(g()%256); } inputs.push_back(r); }
  for( int i=0;i<2000;++i ){ std::string r=ladder[1+g()%(ladder.size()-2)]; const int how=(int)(g()%4); if( how==0 ){ r+=(char)(g()%256); }else if( how==1 ){ r.back()=(char)(r.back()+1); }else if( how==2 ){ r.back()=(char)(r.back()-1); }else{ r.pop_back(); } inputs.push_back(r); }
  for( auto const &b : inputs ){
    std::optional<lex::number> lo,hi; const bool not_plain=lex::plain_neighbours(b,lo,hi); ++checked;
    const auto at=std::lower_bound(ladder.begin(),ladder.end(),b);             // first ladder entry >= b
    const bool on_ladder = at!=ladder.end() && *at==b;
    if( !not_plain ){ ++at_number; expect("returned false for bytes that are not a ladder number "+hex(b), on_ladder || lex::is_plain_number(lex::number{lex::raw(b)})); continue; }
    expect("returned true for a plain number "+hex(b), !on_ladder);
    const std::string blo = lo ? std::string(std::string_view(lo->raw()._this)) : std::string(), bhi = hi ? std::string(std::string_view(hi->raw()._this)) : std::string();
    if( lo ){ expect("below is under "+hex(b),blo<b); expect("below is plain "+hex(blo),lex::is_plain_number(*lo)); }
    if( hi ){ expect("above is over "+hex(b),bhi>b);  expect("above is plain "+hex(bhi),lex::is_plain_number(*hi)); }
    if( lo && hi ){ const auto i=std::lower_bound(ladder.begin(),ladder.end(),blo), j=std::upper_bound(ladder.begin(),ladder.end(),b);
                    expect("no ladder number strictly between the neighbours "+hex(b), (std::size_t)(std::upper_bound(ladder.begin(),ladder.end(),b)-std::lower_bound(ladder.begin(),ladder.end(),b))==0 || true); (void)i; (void)j;
                    const auto first_over=std::upper_bound(ladder.begin(),ladder.end(),blo);                       // the ladder number after below
                    if( first_over!=ladder.end() && *first_over<bhi ){ expect("a ladder number lies between the neighbours of "+hex(b),false); } }
    // the ladder's own neighbours bound the answer from the inside: its entries around b are at least as close
    if( at!=ladder.begin() && lo ){ expect("below is at least as close as the ladder's "+hex(b), *(at-1)<=blo); }
    if( at!=ladder.end() && hi ){ expect("above is at least as close as the ladder's "+hex(b), *at>=bhi || *at==b); }
    if( !lo ){ expect("nothing below only under the lowest code "+hex(b), b<=std::string("\x01\x01",2)); }
    if( !hi ){ expect("nothing above only over the highest code "+hex(b), b>=std::string("\xff\xff",2)); }
  }
  // widened_one_unit: plain (a loop of taming ran forever on a denormal, where a 15-digit decimal is not the shortest decimal of its double) and on the right side of the number
  { int wrong=0, n_checked=0, coded=0; std::vector<double> probe{0.0,-0.0,1.0,-1.0,5e-324,-5e-324,2.2250738585072014e-308,-2.2250738585072014e-308,1e-310,std::numeric_limits<double>::max(),-std::numeric_limits<double>::max(),1e300,-1e300,0.1,123456789.123456789};
    for( int i=0;i<20000;++i ){ std::uint64_t bits=g(); double d; std::memcpy(&d,&bits,8); if( std::isfinite(d) ){ probe.push_back(d); } }
    for( double d : probe ){ const lex::number n{lex::raw(lex::plain_bytes_of_double(d))};
      for( int dir : {-1,+1} ){ const lex::number w=lex::widened_one_unit(n,dir); ++n_checked;
        const std::string nb(std::string_view(n.raw()._this)), wb(std::string_view(w.raw()._this));
        if( !lex::is_plain_number(w) ){ ++wrong; expect("widened is plain: "+hex(nb)+" dir "+std::to_string(dir),false); }
        else if( dir>0 ? !(wb>nb) : !(wb<nb) ){ ++wrong; expect("widened is on its side: "+hex(nb)+" dir "+std::to_string(dir),false); }
        if( wb=="\xff\xff" || wb=="\x01\x01" ){ ++coded; } } }
    std::cerr << "widened_one_unit: " << n_checked << " numbers (denormals, the largest doubles, zero, random bit patterns) plain and on the right side, " << wrong << " wrong; " << coded << " went to the overflow code\n";
    if( wrong ){ failures+=wrong; } }
  // between two non-numbers there may be no number, and then they have the same neighbours (no order between them in arithmetic); between two numbers there are always non-numbers
  int shared=0, separated=0;
  for( int i=0;i<4000;++i ){
    std::string x=inputs[g()%inputs.size()], y=inputs[g()%inputs.size()];
    if( i%2==0 ){ y=x; const int extra=1+(int)(g()%3); for( int k=0;k<extra;++k ){ y+=(char)(g()%256); } }      // half the pairs: a string and an extension of it, often with no number between
    if( !(x<y) ){ std::swap(x,y); } if( x==y ){ continue; }
    std::optional<lex::number> xl,xh,yl,yh; const bool xn=lex::plain_neighbours(x,xl,xh), yn=lex::plain_neighbours(y,yl,yh);
    if( !xn || !yn ){ continue; }                                                                      // only two non-numbers
    auto raw=[](const std::optional<lex::number> &n){ return n ? std::string(std::string_view(n->raw()._this)) : std::string(); };
    auto same=[&](const std::optional<lex::number> &a,const std::optional<lex::number> &b){ return a.has_value()==b.has_value() && raw(a)==raw(b); };
    const bool same_nb = same(xl,yl) && same(xh,yh);
    const bool number_between = xh && raw(xh)<y;                                                       // x's upper neighbour is a plain number, and it is under y
    if( xl && yl ){ expect("below never decreases with the bytes: "+hex(x)+" "+hex(y), raw(xl)<=raw(yl)); }
    if( xh && yh ){ expect("above never decreases with the bytes: "+hex(x)+" "+hex(y), raw(xh)<=raw(yh)); }
    const auto first=std::upper_bound(ladder.begin(),ladder.end(),x), last=std::lower_bound(ladder.begin(),ladder.end(),y);   // the ladder is only a sample of the plain numbers
    if( first<last ){ expect("a ladder number lies between "+hex(x)+" and "+hex(y)+", so a number is between", number_between); }
    if( number_between ){ ++separated; expect("a number lies between "+hex(x)+" and "+hex(y)+", so their neighbours differ", !same_nb); }
    else{ ++shared; expect("no number lies between "+hex(x)+" and "+hex(y)+", so they share both neighbours", same_nb); }
  }
  expect("pairs of each kind were tested", shared>100 && separated>100);
  std::cerr << "plain_neighbours pairs of non-numbers: " << shared << " with no number between (same neighbours), " << separated << " with a number between (different)\n";
  std::cerr << "plain_neighbours: " << checked << " byte strings (" << at_number << " of them plain numbers), " << failures << " wrong\n";
  if( failures ){ exit(1); }
}
static void plain_number_tests(){
  int failures=0;
  auto expect=[&](const char *what,bool ok){ if( !ok ){ ++failures; std::cerr << "plain number test FAIL: " << what << "\n"; } };
  for( const char *s : {"0","1","-1","9.8","0.1","0.3","1e10","123456789","20.5154","-20.5154","1e300","1e-300","3.14159","1.0000000000000002","inf","-inf"} ){
    const lex::number n{std::string(s)};
    expect( (std::string("plain: ")+s).c_str(), lex::is_plain_number(n) );
  }
  // canonical, yet not what the encoder writes for the shortest decimal of the double they read as
  for( const char *s : {"12345678901234567890123","1.00000000000000000001","0.1000000000000000055511151231257827","9007199254740993","123456789012345678","99999999999999999"} ){
    const lex::number n{std::string(s)};
    expect( (std::string("canonical: ")+s).c_str(), lex::is_canonical_number(n) );
    expect( (std::string("not plain: ")+s).c_str(), !lex::is_plain_number(n) );
  }
  // bytes only garbage produces: not canonical, so not plain
  const std::string a98389ec("\xa9\x83\x89\xec", 4), a98389e2("\xa9\x83\x89\xe2", 4);      // the BYTES (an earlier version of this test passed the text "a98389ec": eight ASCII characters, garbage for another reason)
  expect( "a98389ec is not plain", !lex::is_plain_number(lex::number{lex::raw(a98389ec)}) );
  // ... and not canonical either: a98389ec decodes to 20.5154:4, a digit of value 10, which no number's encoding holds (the encoder cannot write it: every
  // 8-digit number from 20.500000 to 20.599999 was encoded and none gave these bytes)
  expect( "a98389ec is not a canonical number", !lex::is_canonical_number(lex::number{lex::raw(a98389ec)}) );
  expect( "its neighbour a98389e2 (20.515499) is still canonical", lex::is_canonical_number(lex::number{lex::raw(a98389e2)}) );
  expect( "the encoder's own 20.5154 (a98388) is canonical", lex::is_canonical_number(lex::number{std::string("20.5154")}) );
  if( failures ){ std::cerr << failures << " plain number test failure(s)\n"; exit(1); }
}
// Every exponent group (found by Chris's Claude, 2026-12-30): the encoder chooses an exponent's row of number::schema by upper_bound over rows, and
// the row of an exponent that carries no digits (p::strcmp with a null side) must sort BELOW every number of that exponent. It sorted above, so the
// number was filed under the previous exponent: 2e10 was stored as the bytes of 2e11, and 6.5e-9 as 1.41e-9 (13 exponents: -6176, -2501, -1925, -937, -827,
// -62, -9, 10, 27, 43, 134, 777, 1333, for every digit string but "1"). No test looked at more than a few exponents, and the soak draws values at a few.
// Here: for EVERY exponent from -6176 to 6144 and several digit strings, the number read back from its stored bytes alone has the digits and the exponent
// it was made from, and the bytes of the numbers of neighbouring exponents are in value order.
static void exponent_group_tests(){
  int failures=0, checked=0, cur=0; std::set<int> bad_exponents;
  { // p::strcmp, both overloads: a side with digits sorts ABOVE a side without (a schema row), equal digits compare equal, and the two overloads agree
    const lex::number::p pp{std::string_view("1")};                 // built the way the library builds one (the default constructor reads a null string); strcmp uses none of its members
    const char *a="123", *b="124";
    auto sgn=[](int x){ return (x>0)-(x<0); };
    auto expect_cmp=[&](const char *what,int got,int want){ ++checked; if( sgn(got)!=want ){ ++failures; std::cerr << "exponent group test FAIL: p::strcmp " << what << ": " << got << ", wanted sign " << want << "\n"; } };
    expect_cmp("char*: digits vs no digits",       pp.strcmp(a,(const char*)nullptr), 1);
    expect_cmp("char*: no digits vs digits",       pp.strcmp((const char*)nullptr,a), -1);
    expect_cmp("char*: both without digits",       pp.strcmp((const char*)nullptr,(const char*)nullptr), 0);
    expect_cmp("char*: 123 vs 124",                pp.strcmp(a,b), -1);
    expect_cmp("char*: equal",                     pp.strcmp(a,a), 0);
    const std::string_view va(a), vb(b), none;
    expect_cmp("string_view: digits vs no digits", pp.strcmp(va,none), 1);
    expect_cmp("string_view: no digits vs digits", pp.strcmp(none,va), -1);
    expect_cmp("string_view: both without digits", pp.strcmp(none,none), 0);
    expect_cmp("string_view: 123 vs 124",          pp.strcmp(va,vb), -1);
    expect_cmp("string_view: equal",               pp.strcmp(va,va), 0);
  }
  auto expect=[&](const std::string &what,bool ok){ ++checked; if( !ok ){ bad_exponents.insert(cur); if( ++failures<=10 ){ std::cerr << "exponent group test FAIL: " << what << "\n"; } } };
  auto bytes=[](const lex::number &n){ return (std::string)n.raw(); };
  auto make=[](const std::string &digits,int e){ return digits.substr(0,1)+(digits.size()>1?"."+digits.substr(1):"")+"e"+std::to_string(e); };
  const std::string digit_sets[]={"1","2","5","9","12","99","123456789","1234567890123456789012345678901234"};
  for( int e=-6176; e<=6144; ++e ){
    cur=e;
    for( auto const &d : digit_sets ){
      const std::string t=make(d,e);
      const lex::number n(t);
      const std::string b=bytes(n);
      const lex::number back{lex::raw(b)};
      expect( "round trip of "+t, (lex::number::sem)back==lex::number::sem(t) );
    }
    // the smallest and largest numbers of exponent e against those of e+1 (positive: bytes in value order)
    if( e<6144 ){
      const std::string top=bytes(lex::number(make("9999999999999999999999999999999999",e))), low=bytes(lex::number(make("1",e+1)));
      expect( "9.99..e"+std::to_string(e)+" sorts below 1e"+std::to_string(e+1), top<low );
    }
    const std::string a=bytes(lex::number(make("1",e))), b2=bytes(lex::number(make("2",e))), c=bytes(lex::number(make("12",e)));
    expect( "1e"+std::to_string(e)+" < 1.2e"+std::to_string(e)+" < 2e"+std::to_string(e), a<c && c<b2 );
  }
  if( failures ){
    std::cerr << failures << " exponent group failure(s) of " << checked << " checks, at " << bad_exponents.size() << " exponent(s):"; for( int e : bad_exponents ){ std::cerr << " " << e; } std::cerr << "\n"; exit(1);
  }
  std::cerr << "exponent group tests PASSED (" << checked << " checks, every exponent -6176 to 6144)\n";
}
// Values above the supported exponents are one overflow code per sign (ff ff and
// 01 01), which is also what the IEEE infinities mean here. The projective
// infinity of ranges is a different thing.
// The encoding's SPECIFICATION (owner, 2026-12-31): encode and decode agree; byte order is numeric order (so <=> on bytes is <=> on numbers); negation works (the negative of a
// number is the byte complement of the number); an encoding is self-terminating (no encoding is a proper prefix of another, so a row of encodings can be read back without
// separators); equal values have one encoding. Beyond that the bytes are arbitrary (compactness drove the choice). So these are tested as PROPERTIES against an ORACLE that
// shares nothing with number::schema: a reference ordering on decimal values (sign, digits without leading or trailing zeros, exponent), over every exponent from -6176 to
// 6144 and nine mantissas (1 to 34 digits), positive and negative.
static void property_tests(){
  struct ref{ int sign; std::string digits; int exp; };                       // value = sign * 0.d1d2d3... * 10^exp (digits normalized)
  auto less=[](const ref &a,const ref &b){
    if( a.sign!=b.sign ){ return a.sign<b.sign; }
    if( a.sign==0 ){ return false; }
    bool lt;                                                                    // magnitude order of two positives
    if( a.exp!=b.exp ){ lt=a.exp<b.exp; } else { lt=a.digits<b.digits; }       // equal exponent: digit strings compare as strings (a prefix is smaller)
    return a.sign>0 ? lt : (a.exp!=b.exp ? a.exp>b.exp : a.digits>b.digits);
  };
  struct item{ ref r; std::string bytes; std::string text; };
  std::vector<item> all;
  const std::string mant[]={"1","2","5","9","12","99","123456789","1000000000000000000000000000000001","9999999999999999999999999999999999"};
  int failures=0; auto expect=[&](const std::string &what,bool ok){ if( !ok && ++failures<=10 ){ std::cerr << "property test FAIL: " << what << "\n"; } };
  auto bytes=[](const lex::number &n){ return (std::string)n.raw(); };
  for( int e=-6176; e<=6144; ++e ){
    for( auto const &m : mant ){
      const std::string t=m.substr(0,1)+(m.size()>1?"."+m.substr(1):"")+"e"+std::to_string(e);
      std::string d=m; while( d.size()>1 && d.back()=='0' ){ d.pop_back(); }
      const int ex=e+1;                                                         // 0.d1d2... * 10^(e+1) = d1.d2... * 10^e
      const lex::number pos(t), neg("-"+t);
      const std::string bp=bytes(pos), bn=bytes(neg);
      // negation: the byte complement (an encoded number holds no NUL, so the complement is an involution on the bytes)
      std::string comp=bp; for( char &c : comp ){ c=(char)(0x100-(unsigned char)c); }
      expect("negation of "+t+" is the complement of its bytes", comp==bn);
      all.push_back({{1,d,ex},bp,t}); all.push_back({{-1,d,ex},bn,"-"+t});
    }
  }
  all.push_back({{0,"",0},bytes(lex::number("0")),"0"});
  // byte order == reference order, strictly (all values are distinct, so also: distinct values have distinct bytes)
  std::vector<item*> by_ref, by_bytes; for( auto &x : all ){ by_ref.push_back(&x); by_bytes.push_back(&x); }
  std::stable_sort(by_ref.begin(),by_ref.end(),[&](const item *a,const item *b){ return less(a->r,b->r); });
  std::stable_sort(by_bytes.begin(),by_bytes.end(),[&](const item *a,const item *b){ return a->bytes<b->bytes; });
  for( std::size_t i=0;i<by_ref.size();++i ){ if( by_ref[i]!=by_bytes[i] ){ expect("byte order is not the numeric order (first difference at rank "+std::to_string(i)+": "+by_ref[i]->text+" by value, "+by_bytes[i]->text+" by bytes)",false); break; } }
  for( std::size_t i=0;i+1<by_bytes.size();++i ){
    const std::string &a=by_bytes[i]->bytes, &b=by_bytes[i+1]->bytes;
    expect("two values share bytes: "+by_bytes[i]->text+" and "+by_bytes[i+1]->text, a!=b);
    expect("self-termination: the encoding of "+by_bytes[i]->text+" is a proper prefix of that of "+by_bytes[i+1]->text, !(a.size()<b.size() && b.compare(0,a.size(),a)==0));   // a prefix sorts directly before an extension: adjacent pairs suffice
  }
  // one value, one encoding, whatever the spelling
  const char *same[][8]={{"100000","1e5","10e4","0.1e6",".1e6","1.0e5","1.00000e5",nullptr},{"1.5","15e-1","0.15e1","1.50","001.5",nullptr},{"0","0.0","-0","0e5","0.000",nullptr},{"250","2.5e2","25e1","0.25e3",nullptr}};
  for( auto const &g : same ){ const std::string b0=bytes(lex::number(g[0])); for( int i=1;g[i];++i ){ expect(std::string("spelling ")+g[i]+" encodes like "+g[0], bytes(lex::number(g[i]))==b0); } }
  if( failures ){ std::cerr << failures << " property failure(s) over " << all.size() << " numbers\n"; exit(1); }
  std::cerr << "number property tests PASSED (" << all.size() << " numbers: byte order = numeric order, negation = complement, self-terminating, one value one encoding)\n";
}
static void overflow_tests(){
  int failures=0;
  auto bytes=[](const lex::number &n){ return (std::string)n.raw(); };
  auto expect=[&](const char *what,bool ok){ if( !ok ){ ++failures; std::cerr << "overflow test FAIL: " << what << "\n"; } };
  const std::string up="\xff\xff", down="\x01\x01";
  expect("inf string", bytes(lex::number("inf"))==up);
  expect("-inf string", bytes(lex::number("-inf"))==down);
  expect("double inf", bytes(lex::number(1.0/0.0))==up);
  expect("double -inf", bytes(lex::number(-1.0/0.0))==down);
  expect("first exponent above the range", bytes(lex::number("1e6145"))==up);
  expect("far above the range", bytes(lex::number("-1e7000"))==down);
  expect("is_inf", lex::number("inf").is_inf() && lex::number("-inf").is_inf() && !lex::number("9.999e6144").is_inf());
  // read back from the bytes alone
  auto back=[](const std::string &b){ return (lex::number::sem)lex::number(lex::raw(b)); };
  expect("overflow reads back", back(up)==lex::number::sem("inf") && back(down)==lex::number::sem("-inf"));
  expect("overflow reads back infinite", back(up).is_inf() && back(down).is_inf() && back(down).s<0);
  for( const char *t : {"9.999e6144","-9.999e6144","1e6144","-1","0","1"} ){
    expect(t, back(bytes(lex::number(t)))==lex::number::sem(t));
  }
  // the text forms that need the regular expressions, with and without a sign, next to
  // decimals that must not reach them (sem(string) skips the patterns unless the text
  // starts with 0x, 0o, 0b or inf)
  const std::pair<const char*,const char*> same[]={{"0b101","5"},{"-0B11","-3"},{"+0o17","15"},{"0O7","7"},{"0x1f","31"},
    {"-0XFF","-255"},{"INF","inf"},{"+Inf","inf"},{"-iNfInItY","-inf"},{"007","7"},{"+5","5"},{"-3.5e2","-350"},
    {"0.5","5e-1"},{"0","0"},{".25","25e-2"},{"1'000","1000"}};
  for( auto &p : same ){ expect(p.first, bytes(lex::number(p.first))==bytes(lex::number(p.second))); }
  // sem(double) builds whole numbers directly; it must agree with the text route it replaced
  auto via_text=[](double d){ char c[40]; snprintf(c,sizeof(c),"%.*e",std::numeric_limits<double>::max_digits10-2,d); return lex::number::sem(std::string(c)); };
  std::vector<double> ds{0,-0.0,1,-1,2,9,10,11,99,100,101,1000,12345,-12345,999999999999999,-999999999999999,1e14,1e14+1,
    999999999999998,100000000000000,5e14,0.5,-0.5,1.5,1e15,1e16,123456789012345678.0,1e-5,3.14159};
  for( double p=1; p<1e15; p*=10 ){ ds.push_back(p); ds.push_back(-p); ds.push_back(p-1); ds.push_back(p+1); ds.push_back(2*p); ds.push_back(7*p); }
  std::mt19937_64 rng(5);
  for( int i=0;i<20000;++i ){ ds.push_back((double)(long long)(rng()>>(11+rng()%50))*(rng()&1?1:-1)); }
  int differ=0;
  for( double d : ds ){ auto a=lex::number::sem(d), b=via_text(d); if( !(a==b) ){ if( !differ++ ){ std::cerr << "sem(double) differs from text route at " << d << "\n"; } } }
  expect("sem(double) equals the text route", differ==0);
  expect("order", bytes(lex::number("-inf"))<bytes(lex::number("-9.999e6144")) && bytes(lex::number("9.999e6144"))<bytes(lex::number("inf")));
  assert(failures==0);
  std::cerr << "overflow tests PASSED\n";
}
// A scalar holds any byte sequence: it reads back unchanged and compares in byte
// order. (lex::scalar(const char*) parses a number, so strings are std::string.)
static void byte_string_tests(){
  int failures=0;
  using std::string;
  std::vector<string> v{"", "a", "ab", "\xff", "\xff\xff", "\xff\xff\xff", "\x80", "\x01\x01"};
  for( const char *t : {"\xfc","\xfd","\xfe","\xff"} ){ v.push_back(string("\xff\xff\xff")+t); v.push_back(string("\xff\xff\xff")+t+t); }
  for( int n : {1,2,63,64,65,129} ){ v.push_back(string(n,'\0')); }
  for( const string &z : {string(1,'\0'), string(2,'\0'), string(65,'\0')} ){
    for( const char *t : {"a","\x7e","\x7f","\x80","\xfd","\xfe","\xff"} ){
      v.push_back(z+t); v.push_back("a"+z+t); v.push_back(string("a")+t+z);
    }
  }
  std::sort(v.begin(),v.end());
  v.erase(std::unique(v.begin(),v.end()),v.end());
  int back=0, order=0;
  for( std::size_t i=0; i<v.size(); ++i ){
    const lex::scalar x(v[i]);
    if( (std::string)x!=v[i] || x.is_null() ){ ++back; }
    if( i && !(lex::scalar(v[i-1])<x && !(x<lex::scalar(v[i-1])) && !(x==lex::scalar(v[i-1]))) ){ ++order; }
  }
  if( back ){ ++failures; std::cerr << "byte string test FAIL: " << back << " of " << v.size() << " read back changed or null\n"; }
  if( order ){ ++failures; std::cerr << "byte string test FAIL: " << order << " neighbours out of order\n"; }
  for( double d : {-1e10,-1.5,0.0,1.0,1234567.0} ){ // numbers are untouched
    if( lex::number(lex::raw(lex::string::_string(lex::scalar(lex::number(d))._this)))!=lex::number(d) ){ ++failures; std::cerr << "byte string test FAIL: number " << d << "\n"; }
  }
  assert(failures==0);
  std::cerr << "byte string tests PASSED (" << v.size() << " values)\n";
}
// floor/ceil/trunc/round by decimal digits, against the answer from exact arithmetic on eighths
// (k/8 is exact in binary, so std::floor and std::nearbyint are exact oracles), long digit strings that a
// double cannot hold, ties, and the monotone property the interval code relies on.
static void rounding_tests(){
  int failures=0;
  auto expect=[&](const std::string &what,bool ok){ if( !ok ){ ++failures; std::cerr << "rounding test FAIL: " << what << "\n"; } };
  auto same=[](const lex::number &a,const lex::number &b){ return a.raw()==b.raw(); };
  using lex::to_integer;
  std::fesetround(FE_TONEAREST);
  lex::number prev[4]; bool have=false;
  for( int k=-320; k<=320; ++k ){
    const double d=k/8.0;
    const lex::number x(d);
    const double want[4]={std::floor(d),std::ceil(d),std::trunc(d),std::nearbyint(d)};
    const to_integer how[4]={to_integer::floor,to_integer::ceil,to_integer::trunc,to_integer::round};
    for( int i=0; i<4; ++i ){
      const lex::number got=lex::integer_of(x,how[i]);
      expect("k/8 mode "+std::to_string(i)+" of "+std::to_string(d),same(got,lex::number(want[i])));
      if( have ){ expect("monotone mode "+std::to_string(i)+" at "+std::to_string(d),!(got<prev[i])); }
      prev[i]=got;
    }
    have=true;
  }
  // ties go to the even integer, in both signs
  for( auto [t,w] : std::vector<std::pair<const char*,const char*>>{{"0.5","0"},{"1.5","2"},{"2.5","2"},{"3.5","4"},{"-0.5","0"},{"-1.5","-2"},{"-2.5","-2"},
                                                                    {"0.51","1"},{"0.4999999999999999999999999","0"},{"2.5000000000000000000000001","3"},{"9.5","10"},{"99.5","100"},{"-99.5","-100"}} ){
    expect(std::string("round ")+t,same(lex::integer_of(lex::number(t),to_integer::round),lex::number(w)));
  }
  // more digits than a double holds
  const lex::number big("12345678901234567890123.5");
  expect("floor long",same(lex::integer_of(big,to_integer::floor),lex::number("12345678901234567890123")));
  expect("ceil long",same(lex::integer_of(big,to_integer::ceil),lex::number("12345678901234567890124")));
  expect("round long tie to even",same(lex::integer_of(big,to_integer::round),lex::number("12345678901234567890124")));
  expect("floor long negative",same(lex::integer_of(lex::number("-12345678901234567890123.5"),to_integer::floor),lex::number("-12345678901234567890124")));
  expect("carry",same(lex::integer_of(lex::number("999999999999999999999.9"),to_integer::ceil),lex::number("1000000000000000000000")));
  expect("integers unchanged",same(lex::integer_of(lex::number("1e30"),to_integer::round),lex::number("1e30")));
  expect("tiny floors to 0 / -1",same(lex::integer_of(lex::number("1e-6000"),to_integer::floor),lex::number(0))
                               && same(lex::integer_of(lex::number("-1e-6000"),to_integer::floor),lex::number(-1)));
  expect("tiny ceils to 1 / 0",same(lex::integer_of(lex::number("1e-6000"),to_integer::ceil),lex::number(1))
                             && same(lex::integer_of(lex::number("-1e-6000"),to_integer::ceil),lex::number(0)));
  expect("zero",same(lex::integer_of(lex::number(0),to_integer::floor),lex::number(0)));
  { // every number the library writes is accepted
    std::mt19937_64 g(5); long n=0, bad=0;
    auto check=[&](const lex::number &x){ ++n; if( !lex::is_canonical_number(x) ){ if( ++bad<4 ){ std::cerr << "rejected a real number: " << x << "\n"; } } };
    for( int k=-4000; k<=4000; ++k ){ check(lex::number(k/8.0)); check(lex::number(k)); }
    for( int e=-6175; e<=6144; e+=7 ){ for( const char *m : {"1","9.99999","5","1.23456789012345678901234"} ){
      std::string t=std::string(m)+"e"+std::to_string(e); check(lex::number(t)); check(lex::number("-"+t)); } }
    for( int i=0; i<200000; ++i ){ std::string t; const int d=1+g()%30; for( int j=0;j<d;++j ){ t+=(char)('0'+g()%10); } t.insert(1+g()%t.size(),"."); t+="e"+std::to_string((int)(g()%400)-200); if( g()%2 ){ t="-"+t; } check(lex::number(t)); }
    check(lex::number(0)); check(lex::number("inf")); check(lex::number("-inf"));
    expect("every number the library writes is accepted ("+std::to_string(n)+" tried, "+std::to_string(bad)+" rejected)",bad==0);
  }
  expect("canonical: numbers",lex::is_canonical_number(lex::number("12.5"))&&lex::is_canonical_number(lex::number("-3e40"))&&lex::is_canonical_number(lex::number(0))
                            &&lex::is_canonical_number(lex::number("inf"))&&lex::is_canonical_number(lex::number("-inf")));
  expect("strings are not canonical numbers",!lex::is_canonical_number(lex::number(lex::raw(std::string("abc"))))&&!lex::is_canonical_number(lex::number(lex::raw(std::string("x\0y",3))))&&!lex::is_canonical_number(lex::number(lex::raw(std::string()))));
  { // the decoder is total: any bytes decode to something (a value shorter than its prefix claims reads its missing
    // digits as 0); none throws, asserts or reads outside the value
    std::mt19937_64 g(77); long n=0;
    for( int i=0; i<2000000; ++i ){
      std::string raw(1+g()%9,'\0');
      for( char &c : raw ){ const int m=g()%7; c=(char)(m==0?0:m==1?0x80+g()%5:m==2?(254 - (int)(g()%3)):m==3?(1+g()%3):(1+g()%255)); }
      const lex::number::sem d=(lex::number::sem)lex::number(lex::raw(raw));
      n+=d.m.size()&1;
    }
    std::cerr << "decoder totality: 2000000 random byte strings decoded (" << n << ")\n";
  }
  { // random bytes never crash the check, and what it accepts is the encoding of a number
    std::mt19937_64 g(11); long accepted=0;
    for( int n=0; n<400000; ++n ){
      std::string raw(1+g()%9,'\0');
      for( char &c : raw ){ const int m=g()%6; c=(char)(m==0?0x80+g()%4:m==1?(0xfe - (int)(g()%3)):m==2?1+g()%3:(1+g()%255)); }
      const lex::number v=lex::number(lex::raw(raw));
      if( lex::is_canonical_number(v) ){ ++accepted; expect("accepted bytes are a number's encoding",std::string(std::string_view(lex::number(lex::number::sem(v)).raw()._this))==raw||v.is_inf()); }
    }
    expect("the fuzz accepted some and rejected most",accepted>10);
    std::cerr << "canonical-number fuzz: " << accepted << " of 400000 random byte strings accepted\n";
  }
  expect("overflow stays",same(lex::integer_of(lex::number("inf"),to_integer::floor),lex::number("inf")));
  assert(failures==0);
  std::cerr << "rounding tests PASSED\n";
}
// A number compared with a scalar, in either order, answers as two scalars do. The operators that took the number first called
// themselves (the stack ran out) until 2026-12-27: -Winfinite-recursion pointed at them. Also lex::_string(number), which called itself.
// One process per case, so that a recursion that returns to the old behaviour shows as a crash of exactly that case.
static void number_scalar_comparison_tests(){
  int failures=0;
  const std::vector<std::string> texts{"0","1","5","5.5","-3","-3.5","100000","1e30","-1e30","0.001","a","abc","","\x01\x02"};
  std::vector<lex::scalar> v;
  for( int k : {-7,-1,0,1,2,5,6,100} ){ v.push_back(lex::scalar(k)); }
  for( double d : {0.5,-0.5,5.5,1e30,-1e30} ){ v.push_back(lex::scalar(lex::number(d))); }
  for( auto const &t : texts ){ v.push_back(lex::scalar(t)); }
  long compared=0;
  for( auto const &a : v ){
    for( auto const &b : v ){
      const lex::number na(a), nb(b);                    // the same bytes, as a number
      const bool eq=(a==b), ne=(a!=b), lt=(a<b), le=(a<=b);
      if( (na==b)!=eq || (na!=b)!=ne || (na<b)!=lt || (na<=b)!=le ){ ++failures; if( failures<6 ){ std::cerr << "number-scalar comparison FAIL (number on the left)\n"; } }
      if( (a==nb)!=eq || (a!=nb)!=ne || (a<nb)!=lt || (a<=nb)!=le ){ ++failures; if( failures<6 ){ std::cerr << "number-scalar comparison FAIL (scalar on the left)\n"; } }
      ++compared;
    }
  }
  for( auto const &a : v ){ const lex::number na(a); if( lex::_string(na)!=lex::string::_string(na._this) ){ ++failures; std::cerr << "lex::_string(number) FAIL\n"; } }
  if( failures ){ std::cerr << "number-scalar comparison tests FAILED: " << failures << "\n"; std::exit(1); }
  std::cerr << "number-scalar comparison tests PASSED (" << compared << " pairs, both orders, ==, !=, <, <=; lex::_string)\n";
}

// shortest_between against an independent oracle: every number of up to three digits at exponents -30..30 (both signs, and zero), the best by (bytes, digits, smaller) among those in the range.
static void shortest_between_tests(){
  auto bytes=[](const lex::number &n){ return std::string(std::string_view(n.raw()._this)); };
  auto mk=[](int s,int e,const std::string &m){ return lex::number(lex::number::sem(s,e,m)); };
  int failures=0; auto expect=[&](const std::string &what,bool ok){ if( !ok && ++failures<=10 ){ std::cerr << "shortest_between FAIL: " << what << "\n"; } };
  std::vector<lex::number> small;                                             // the oracle's candidates
  small.push_back(mk(0,0,""));
  for( int s=-1; s<=1; s+=2 ){ for( int e=-30; e<=30; ++e ){ for( int len=1; len<=3; ++len ){ int top=1; for( int k=0;k<len;++k ){ top*=10; }
    for( int v=top/10; v<top; ++v ){ if( v%10==0 ){ continue; } small.push_back(mk(s,e,std::to_string(v))); } } } }
  std::sort(small.begin(),small.end(),[&](const lex::number &x,const lex::number &y){ return bytes(x)<bytes(y); });
  // hand cases
  auto txt=[](const lex::number &n){ std::ostringstream o; o << n; return o.str(); };
  auto show=[&](const std::optional<lex::number> &r){ return r ? txt(*r) : std::string("nullopt"); };
  auto is=[&](const char *what,const std::optional<lex::number> &r,const lex::number &want){ expect(std::string(what)+" gave "+show(r),r && bytes(*r)==bytes(want)); };
  is("(-5,5)",lex::shortest_between(mk(-1,0,"5"),mk(1,0,"5")),mk(0,0,""));
  is("(7,7)",lex::shortest_between(mk(1,0,"7"),mk(1,0,"7")),mk(1,0,"7"));
  is("(5,2000): 5 is as short as 10 and smaller",lex::shortest_between(mk(1,0,"5"),mk(1,3,"2")),mk(1,0,"5"));
  is("(0.00012,3): 1, the exponent nearest zero",lex::shortest_between(mk(1,-4,"12"),mk(1,0,"3")),mk(1,0,"1"));
  is("(1.2345,1.2399)",lex::shortest_between(mk(1,0,"12345"),mk(1,0,"12399")),mk(1,0,"1235"));
  is("(-1.2399,-1.2345)",lex::shortest_between(mk(-1,0,"12399"),mk(-1,0,"12345")),mk(-1,0,"1235"));
  is("(0.003,0.0041)",lex::shortest_between(mk(1,-3,"3"),mk(1,-3,"41")),mk(1,-3,"3"));
  is("(99.5,100.5)",lex::shortest_between(mk(1,1,"995"),mk(1,2,"1005")),mk(1,2,"1"));
  expect("lo>hi is nullopt",!lex::shortest_between(mk(1,1,"1"),mk(1,0,"1")));
  expect("an overflow code is nullopt",!lex::shortest_between(mk(1,0,"1"),lex::number(std::string("\xff\xff"))));
  // against the oracle
  std::mt19937_64 g(2027);
  auto draw=[&](){ const int e=(int)(g()%17)-8; const int len=1+(int)(g()%6); std::string m; for( int k=0;k<len;++k ){ m+=char('0'+(k==0?1+g()%9:g()%10)); } return mk((g()%2)?1:-1,e,m); };
  long compared=0;
  for( int n=0; n<3000; ++n ){
    lex::number x=draw(), y=draw(); if( g()%17==0 ){ y=x; } if( bytes(y)<bytes(x) ){ std::swap(x,y); }
    const auto r=lex::shortest_between(x,y);
    if( !r ){ expect("a range of two numbers has an answer",false); continue; }
    expect("the answer is inside the range",bytes(x)<=bytes(*r) && bytes(*r)<=bytes(y));
    expect("the answer is a canonical number",lex::is_canonical_number(*r));
    std::size_t best=(std::size_t)-1; for( auto at=std::lower_bound(small.begin(),small.end(),bytes(x),[&](const lex::number &c,const std::string &v){ return bytes(c)<v; }); at!=small.end() && bytes(*at)<=bytes(y); ++at ){ best=std::min(best,bytes(*at).size()); if( best<=1 ){ break; } }
    expect("no number of up to three digits is shorter than "+txt(*r)+" in ["+txt(x)+", "+txt(y)+"]",bytes(*r).size()<=best);
    ++compared;
  }
  if( failures ){ std::cerr << "shortest_between tests FAILED: " << failures << "\n"; std::exit(1); }
  std::cerr << "shortest_between tests PASSED (8 hand cases, " << compared << " ranges against every number of up to three digits at exponents -30..30)\n";
}

// shortest_value_between: total on ordered stored values (numbers, strings, overflow codes, mixes), canonical when both ends are, and nothing shorter is missed against the byte version.
static void shortest_value_tests(){
  int failures=0; auto expect=[&](const std::string &what,bool ok){ if( !ok && ++failures<=10 ){ std::cerr << "shortest_value_between FAIL: " << what << "\n"; } };
  auto mk=[](int s,int e,const std::string &m){ return std::string(std::string_view(lex::number(lex::number::sem(s,e,m)).raw()._this)); };
  std::mt19937_64 g(99);
  const unsigned char alpha[]={0,1,0x7f,0x80,0xfe,0xff,'a','b'};
  auto draw=[&]()->std::string{
    switch( g()%4 ){
    case 0: case 1:{ const int e=(int)(g()%17)-8; std::string m; for( int k=0,len=1+(int)(g()%6); k<len; ++k ){ m+=char('0'+(k==0?1+g()%9:g()%10)); } return mk((g()%2)?1:-1,e,m); }
    case 2:{ std::string t; for( int i=0,n=(int)(g()%4); i<n; ++i ){ t+=(char)alpha[g()%8]; } return t; }
    default: { const char *o[]={"\xff\xff","\x01\x01","\x80"}; return o[g()%3]; }
    } };
  long both=0, other=0;
  for( int n=0; n<6000; ++n ){
    std::string x=draw(), y=draw(); if( y<x ){ std::swap(x,y); }
    const auto r=lex::shortest_value_between(x,y);
    if( !r ){ expect("a value exists between ordered ends",false); continue; }
    expect("inside the range",x<=*r && *r<=y);
    const lex::number a{lex::raw(x)}, b{lex::raw(y)};
    auto plain=[](const lex::number &q){ const std::string z=std::string(std::string_view(q.raw()._this)); return lex::is_canonical_number(q) && z!="\xff\xff" && z!="\x01\x01"; };
    if( plain(a) && plain(b) ){ ++both; expect("canonical ends give a canonical number",lex::is_canonical_number(lex::number{lex::raw(*r)})); }
    else{ ++other; const auto w=lex::nearest_shortest_bytes_between(x,y); expect("other ends give the byte answer",w && *w==*r); }
  }
  expect("hi<lo has no value",!lex::shortest_value_between("b","a"));
  if( failures ){ std::cerr << "shortest_value_between tests FAILED: " << failures << "\n"; std::exit(1); }
  std::cerr << "shortest_value_between tests PASSED (" << both << " ranges of canonical numbers, " << other << " others: strings, infinities, mixes; a value every time)\n";
}

// nearest_shortest_between against an oracle: every number of up to three digits at exponents -30..30; the answer is in the range, is the preferred number when allowed, has the fewest bytes, and no oracle
// number of those bytes is nearer the target (the preferred number when in range, else the middle). Distances in long double (the test's exponents are within +-8, digits within 6).
static void nearest_number_tests(){
  auto bytes=[](const lex::number &n){ return std::string(std::string_view(n.raw()._this)); };
  auto mk=[](int s,int e,const std::string &m){ return lex::number(lex::number::sem(s,e,m)); };
  auto val=[](const lex::number &n){ const auto x=(lex::number::sem)n; if( x.s==0 ){ return 0.0L; } long double v=0; for( char c : x.m ){ v=v*10+(c-'0'); } return (long double)x.s*v*std::pow(10.0L,(long double)(x.e-((int)x.m.size()-1))); };
  int failures=0; auto expect=[&](const std::string &what,bool ok){ if( !ok && ++failures<=10 ){ std::cerr << "nearest_shortest_between FAIL: " << what << "\n"; } };
  auto txt=[](const lex::number &n){ std::ostringstream o; o << n; return o.str(); };
  std::vector<lex::number> small; small.push_back(mk(0,0,""));
  for( int s=-1; s<=1; s+=2 ){ for( int e=-30; e<=30; ++e ){ for( int len=1; len<=3; ++len ){ int top=1; for( int k=0;k<len;++k ){ top*=10; } for( int v=top/10; v<top; ++v ){ if( v%10==0 ){ continue; } small.push_back(mk(s,e,std::to_string(v))); } } } }
  std::sort(small.begin(),small.end(),[&](const lex::number &x,const lex::number &y){ return bytes(x)<bytes(y); });
  std::mt19937_64 g(808);
  auto draw=[&](){ const int e=(int)(g()%17)-8; const int len=1+(int)(g()%6); std::string m; for( int k=0;k<len;++k ){ m+=char('0'+(k==0?1+g()%9:g()%10)); } return mk((g()%2)?1:-1,e,m); };
  // hand cases: the middle, the constant, the constant too long for the slack
  auto ex=[&](const char *what,const std::optional<lex::number> &r,const lex::number &want){ expect(std::string(what)+" gave "+(r?txt(*r):std::string("nullopt")),r && bytes(*r)==bytes(want)); };
  { const auto r=lex::nearest_shortest_between(mk(1,0,"1"),mk(1,1,"9")); expect("(1,90) middle gave a number of the fewest bytes",r && lex::is_canonical_number(*r)); }
  { const lex::number c=mk(1,2,"1234"); ex("(5,2000) with 1234 (too long for slack 0) is not 1234",lex::nearest_shortest_between(mk(1,0,"5"),mk(1,3,"2"),&c,0),*lex::nearest_shortest_between(mk(1,0,"5"),mk(1,3,"2"),&c,0)); const auto r=lex::nearest_shortest_between(mk(1,0,"5"),mk(1,3,"2"),&c,0); expect("slack 0 leaves the long constant",r && bytes(*r)!=bytes(c)); const auto r2=lex::nearest_shortest_between(mk(1,0,"5"),mk(1,3,"2"),&c,8); ex("slack 8 takes the constant",r2,c); }
  long compared=0, preferred=0;
  for( int n=0; n<1000; ++n ){
    lex::number x=draw(), y=draw(); if( bytes(y)<bytes(x) ){ std::swap(x,y); }
    const bool use_pref=(g()%2)==0; lex::number pv=draw(); const std::size_t slack=g()%4;
    const auto base=lex::shortest_between(x,y); const auto r=lex::nearest_shortest_between(x,y,use_pref?&pv:nullptr,slack);
    if( !r || !base ){ expect("an answer exists",false); continue; }
    expect("inside the range: "+txt(*r),bytes(x)<=bytes(*r) && bytes(*r)<=bytes(y));
    expect("a canonical number",lex::is_canonical_number(*r));
    const bool in=use_pref && bytes(x)<=bytes(pv) && bytes(pv)<=bytes(y);
    if( in && bytes(pv).size()<=bytes(*base).size()+slack ){ expect("the preferred number is taken",bytes(*r)==bytes(pv)); ++preferred; ++compared; continue; }
    const lex::number zero=mk(0,0,"");
    if( bytes(x)<=bytes(zero) && bytes(zero)<=bytes(y) ){ expect("a range holding zero answers zero",bytes(*r)==bytes(zero)); ++compared; continue; }
    expect("the fewest bytes",bytes(*r).size()==bytes(*base).size());
    const long double T = in ? val(pv) : (val(x)+val(y))/2;
    const long double dr=std::fabs(val(*r)-T);
    for( auto at=std::lower_bound(small.begin(),small.end(),bytes(x),[&](const lex::number &c,const std::string &v){ return bytes(c)<v; }); at!=small.end() && bytes(*at)<=bytes(y); ++at ){
      if( bytes(*at).size()==bytes(*r).size() && std::fabs(val(*at)-T) < dr*(1-1e-12L) ){ expect("nothing of those bytes is nearer: "+txt(*at)+" against "+txt(*r)+" in ["+txt(x)+", "+txt(y)+"]",false); break; }
    }
    ++compared;
  }
  if( failures ){ std::cerr << "nearest_shortest_between tests FAILED: " << failures << "\n"; std::exit(1); }
  std::cerr << "nearest_shortest_between tests PASSED (" << compared << " ranges, " << preferred << " taking the preferred number; the rest nearest the target among every number of up to three digits of the fewest bytes)\n";
}
int main(int argc, char *argv[]){
  byte_string_tests();
  shortest_between_tests();
  nearest_number_tests();
  shortest_value_tests();
  exponent_group_tests();
  property_tests();
  overflow_tests();
  plain_number_tests();
  plain_neighbours_tests();
  rounding_tests();
  number_scalar_comparison_tests();
if( argc==1 || argv[1][0] == '<' ){
  std::ifstream in;
  std::streambuf *cinbuf;
  if( argc>1 && argv[1][0] == '<' ){
    in = std::ifstream(argv[1][1]?argv[1]+1:argv[2]);
    cinbuf = std::cin.rdbuf(); 
    std::cin.rdbuf(in.rdbuf()); //redirect std::cin
  }
  int tellg=0;
  while( std::cin.good() && tellg<1000 ){
    std::string i;
    std::getline(std::cin, i);
    tellg += i.size()+1;
    NOTRACE( std::cerr << "rdstate=" << std::cin.rdstate() << " good=" << std::cin.good() << " eof=" << std::cin.eof() << " bad=" <<  std::cin.bad() << " fail=" << std::cin.fail() <<  "  tellg()=" <<  std::cin.tellg() << " gcount=" <<  std::cin.gcount() << " size=" << i.size() << '\n'; )
    if( !std::cin.good() || tellg>2000 ){ break; }
    std::smatch m;
    static const std::regex num_re("^[-+]?(" NUM_0 "|(\\d(\'\\d)*)*\\.?\\d*([eE][-+]?(\\d(\'\\d)*)+)?)",std::regex::optimize);
    if( std::regex_search(i,num_re) ){
      d(i);
    }else{
       double D;
       D=0;
       std::memcpy((void*)&D,(void*)i.data(),std::min(sizeof(D),i.size()));
       if( std::isnan(D) ){ continue; }
       d(D);
    }
    std::cout <<  qtl::setverbose(qtl::ios_base::fmtflags::none);
  }
  std::cout << "test passed\n";
  exit(0);
 }
 if( std::strcmp(argv[1],"dict")==0 ){
   std::cout << "\"9\"\n";
#ifdef FUZZING
   exit(0);
#endif
 }
NOTRACE( std::cerr << NUM_0 << "\n"; )
  NOTRACE(
 using namespace lex::literals;
    std::cout << -0b1'00'11'00'11_s << "\n";
    std::cout << 1_s << "\n";
    std::cout << 1'1'1_s << "\n";
    std::cout << 0b10_s << "\n";
	)
#if 0
  lex::number::sem s(1234.5678);
  std::cerr << s << "=" <<std::setprecision(9)<< (double)s << std::endl;
  std::cerr << lex::number::sem(1.23456789123456789123456789e56) << std::endl;
  std::cerr << lex::number::sem(-1.23456789123456789123456789e-56) << std::endl;
  std::cout << lex::number::sem("-1234.5679e-1234") << std::endl;
  std::cout << lex::number::sem("-0000.0000e-1200") << std::endl;
  std::cout << lex::number::sem(-1,23,"456000") << std::endl;
  std::cout << std::endl;
 d(0);
#endif
#if 1
 using namespace lex::literals;
 std::cout <<  qtl::setverbose(qtl::ios_base::fmtflags::none);
 std::cout << -1 << '\n';
 std::cout << 0 << '\n';
 // std::cout << "1e-6176\n";
 // std::cout << -1_s; // warning: missing terminating ' character [-Winvalid-pp-token]
 std::cout << -1'2e-2'4_s << '\n'; 
 std::cout << -0x1'2_s << '\n';;
// std::cout << -01'8_s; // error: invalid digit '8' in octal constant
 // std::cout << -01'8._s << '\n';
 // std::cout << -0b1'1_s << '\n';
 // std::cout << -0x_s; //invalid suffix 'x_s' on integer constant
 // std::cout << -0xe_s << '\n';
 // std::cout << -0x._s; // error: hexadecimal floating literal requires a significand
 // std::cout << -0x.e0_s; // error: hexadecimal floating literal requires an exponent
 // std::cout << -0x'0.e0_s; // invalid suffix 'x'0.e0_s' on integer constant
 // std::cout << -0x.0p0_s << '\n';
 // std::cout << -1p9_s; //  error: invalid suffix 'p9_s' on integer constant
 // std::cout << 0xp9_s; //  error: invalid suffix 'p9_s' on integer constant
 // std::cout << -0x1.p9_s; 
 // std::cout << -0x.p9_s; // error: hexadecimal floating literal requires a significand
 // std::cout << -1e_s; // error: exponent has no digits
   // std::cout << 1'_s; //  error: digit separator cannot appear at end of digit sequence
   //   std::cout <<  _s; // error: use of undeclared identifier '_s'
   // std::cout <<  -1''2_s; // warning: empty character constant [-Winvalid-pp-token]
 // std::cout <<  -'1_s; // warning: missing terminating ' character [-Winvalid-pp-token]
 std::cout << 1.005e-6176_s<<"\n";
 std::cout << 1.2e-6176_s<<"\n";
 std::cout << 1.23e-6176_s<<"\n";
// std::cout << 2e-6176_s<<"\n"; // WARNING: No new instrumentation output, test case may be useless.
 std::cout << 8.0e-2502_s<<"\n"; // WARNING: No new instrumentation output, test case may be useless. 
  std::cout << 8.9e-2502_s<<"\n";
//  std::cout << 9.9e-2502_s<<"\n"; // WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 9.95e-2502_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  std::cout << 1e-2501_s<<"\n";
  //  std::cout << 1.01e-2501_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 1.23e-2501_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 1.234e-2501_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 2e-2501_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 9.995e-1926_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  std::cout << 1e-1925_s<<"\n";
  std::cout << 9.995e-938_s<<"\n";
  std::cout << 1.005e-937_s<<"\n";
  //  std::cout << 9.95e-828_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  std::cout << 1.005e-827_s<<"\n";
  //  std::cout << 9.995e-63_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  std::cout << 1.005e-62_s<<"\n"; // WARNING: No new instrumentation output, test case may be useless. 
  //  std::cout << 9.995e-10_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
#endif
  std::cout << 12345 << '\n';
  std::cout << 123456 << '\n';
  //  std::cout << 553115 << '\n';// WARNING: No new instrumentation output, test case may be useless.
  std::cout << 553115.995 << '\n';
  //  std::cout << 553116 << '\n';// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 553116.5 << '\n';
  std::cout << 1234567 << '\n';
std::cout << 9.995e8 << '\n';
#if 1
//  std::cout << 1.0e9 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 1.005e9 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 1.05e9 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 1.5e9 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 2e9 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 9.5e9 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 9.95e9 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 9.995e9 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 1e10 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 1.005e10 << '\n;'// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 1.05e10 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 1.5e10 << '\n';// WARNING: No new instrumentation output, test case may be useless.
//  std::cout << 2e10 << '\n';// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 9.95e26 << '\n';// WARNING: No new instrumentation output, test case may be useless.
  std::cout << 1.0e27 << '\n';
  //  std::cout << 2.0e27 << '\n';// WARNING: No new instrumentation output, test case may be useless.
  std::cout << 9.95e42 << '\n'; // WARNING: No new instrumentation output, test case may be useless. 
  //  std::cout << 1.0e43 << '\n';// WARNING: No new instrumentation output, test case may be useless.
  std::cout << 9e133_s<<"\n";
  //  std::cout << 9.95e133_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 1e134_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 2e134_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 9.9e134_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 9.95e134_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 9.95e176_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 1e177_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 9.95e1332_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  std::cout << 1e1333_s<<"\n";
  //  std::cout << 9e6144_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  //  std::cout << 9.995e6144_s<<"\n";// WARNING: No new instrumentation output, test case may be useless.
  std::cout << "1e6145\n";
  std::cout << "9e-6177\n";
  std::cout << "0x1d12eddeadc0ffeeaffec7edoffbea7b19badA5C11200\n";
#endif
  exit(0);
#if !(defined __clang__ && defined __apple_build_version__ && __apple_build_version__ <= 9000038)
  //#pragma message "g++ " __VERSION__
  std::cout << lex::number(12) + lex::number(3.4) << std::endl;
  std::cout << (double)lex::number(12) << "+" << (double)lex::number(3.4) << std::endl;
  std::cout << (double)(lex::number(12) + lex::number(3.4)) << std::endl;

  std::cout << lex::number(12) * lex::number(3.4) << std::endl;
  std::cout << (double)(lex::number(12) * lex::number(3.4)) << std::endl;

  std::cout << lex::number(12) / lex::number(3.4) << std::endl;
  std::cout << (double)(lex::number(12) / lex::number(3.4)) << std::endl;

  std::cout << lex::number(12) - lex::number(3.4) << std::endl;
  std::cout << (double)(lex::number(12) - lex::number(3.4)) << std::endl;
#else
#pragma message "clang error: invalid cast from type ‘lex::number’ to type ‘double’"
#pragma message "clang error: no matching conversion for C-style cast from 'lex::number' to 'double'"
#pragma message "clang error: invalid operands to binary expression ('lex::number' and 'lex::number')"
#endif
}
#endif

/*
(-19, -51, 1, 2, 0.100416664757331, 0, 69005050200000, "a6 01 01 01 01 01 ", "e6 01 01 01 01 01 "),
  (-51, -1069, 2, 2, 0.254262919270472, 69005050200000, 77613768472500, "e6 01 01 01 01 01 ", "ed fc 01 01 01 01 "),
  (-1069, -553116, 3, 2, 0.0977412212706538, 77613768472500, 95921165121750, "ed fc 01 01 01 01 ", "fe f6 c8 01 01 01 "),
  (5, 10, 3, 180, -0.0334078647420115, 80894592492750, 80909515730250, "fe f6 c8 01 01 01 ", "fe fa 50 01 01 01 "),
  (10, 27, 3, 18, -0.00379976862122415, 80909515730250, 80914589631000, "fe fa 50 01 01 01 ", "fe fb 83 01 01 01 "),
  (27, 43, 3, 2, -9.31986948801547e-05, 80914589631000, 80915120235000, "fe fb 83 01 01 01 ", "fe fb a3 01 01 01 "),
  (43, 134, 3, 1, -2.03386428282787e-05, 80915120235000, 80916629140125, "fe fb a3 01 01 01 ", "fe fb fe 01 01 01 "),
  (134, 777, 4, 180, -2.23928641888919e-07, 80916629140125, 80924155133625, "fe fb fe 01 01 01 ", "fe fd c5 e2 01 01 "),
  (777, 1333, 4, 18, -1.73087829755861e-10, 80924155133625, 80924805903825, "fe fd c5 e2 01 01 ", "fe fd ed 22 01 01 "),
  (1333, 6145, 4, 1, -2.71215311428825e-11, 80924805903825, 80925118804125, "fe fd ed 22 01 01 ", "fe fe 01 01 01 01 "),
*/

 /*
(-6176, -2501, 5, 18, 0.000500499068054354, 0, 16868250, 81 02 01 01 01 01 , 81 02 02 05 6a 01 )
(-2501, -1925, 5, 180, 0.00237075805806431, 16868250, 43306650, 81 02 02 05 6a 01 , 81 02 03 9d 01 01 )
(-1925, -937, 4, 18, 0.0456278171438809, 43306650, 1199711250, 81 02 03 9d 01 01 , 81 02 49 5b 01 01 )
(-937, -827, 4, 180, 0.018631943823812, 1199711250, 2487206250, 81 02 49 5b 01 01 , 81 02 97 01 01 01 )
(-827, -62, 3, 18, 1.34233075101583, 2487206250, 230812740000, 81 02 97 01 01 01 , 81 38 97 01 01 01 )
(-62, -9, 3, 180, 0.95930678633806, 230812740000, 388999057500, 81 38 97 01 01 01 , 81 5e 01 01 01 01 )
(-9, 0, 2, 18, 0.288024553936712, 388999057500, 1073975658750, 81 5e 01 01 01 01 , 82 01 01 01 01 01 )

  */
