#pragma once
// Dates as ISO 8601 strings. A date is not a type: it is a string in a canonical form whose byte order is its
// chronological order, so `d >= '2026-01-01'` already works, with range pruning, through string order.
//
//   canonical date:      YYYY-MM-DD                        (0000-01-01 .. 9999-12-31, proleptic Gregorian)
//   canonical datetime:  YYYY-MM-DDThh:mm:ss[.f...]        (UTC; no trailing Z; the fraction has 1..9 digits, no trailing 0)
//
// No trailing Z, because it breaks string order: with Z, "..:00.55Z" would sort before "..:00.5Z" ('5' < 'Z'). UTC is
// implied; an input with an offset is converted to UTC, an input with none is taken to be UTC. A date sorts before the
// datetimes of its own day.
//
// canonical_date() reads: YYYY-MM-DD or YYYYMMDD, optionally followed (T or one space) by hh:mm[:ss[.f{1,9}]] and then
// Z or +-hh[:mm] [or +-hhmm]. It rejects everything else (week and ordinal dates, a missing zero, lowercase, 24:00, a
// leap second, a day the month does not have, text after the end) and anything outside years 0000..9999 after the
// conversion to UTC. Output is canonical; canonical_date(canonical_date(x)) == canonical_date(x).
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace qtl::date {

// Days since 1970-01-01 of a proleptic Gregorian date (Howard Hinnant's algorithm), and its inverse.
constexpr std::int64_t days_from_civil(std::int64_t y, unsigned m, unsigned d){
  y -= m <= 2;
  const std::int64_t era = (y >= 0 ? y : y-399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153*(m + (m > 2 ? -3 : 9)) + 2)/5 + d-1;
  const unsigned doe = yoe * 365 + yoe/4 - yoe/100 + doy;
  return era * 146097 + (std::int64_t)doe - 719468;
}
struct civil { std::int64_t y; unsigned m, d; };
constexpr civil civil_from_days(std::int64_t z){
  z += 719468;
  const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe/1460 + doe/36524 - doe/146096) / 365;
  const std::int64_t y = (std::int64_t)yoe + era * 400;
  const unsigned doy = doe - (365*yoe + yoe/4 - yoe/100);
  const unsigned mp = (5*doy + 2)/153;
  const unsigned d = doy - (153*mp+2)/5 + 1;
  const unsigned m = mp < 10 ? mp+3 : mp-9;
  return { y + (m <= 2), m, d };
}
constexpr bool leap(std::int64_t y){ return (y%4==0 && y%100!=0) || y%400==0; }
constexpr unsigned days_in_month(std::int64_t y, unsigned m){
  constexpr unsigned n[12]={31,28,31,30,31,30,31,31,30,31,30,31};
  return m==2 && leap(y) ? 29 : n[m-1];
}
// the first and last day number of the supported years
constexpr std::int64_t first_day = days_from_civil(0,1,1), last_day = days_from_civil(9999,12,31);

inline std::string two(unsigned v){ return std::string(1,(char)('0'+v/10))+(char)('0'+v%10); }
inline std::string four(std::int64_t v){ std::string s(4,'0'); for( int i=3; i>=0; --i ){ s[i]=(char)('0'+v%10); v/=10; } return s; }
// "YYYY-MM-DD" of a day number, or nullopt outside years 0000..9999
inline std::optional<std::string> date_text(std::int64_t day){
  if( day < first_day || day > last_day ){ return std::nullopt; }
  const civil c=civil_from_days(day);
  return four(c.y)+"-"+two(c.m)+"-"+two(c.d);
}

inline std::optional<std::string> canonical_date(std::string_view s){
  std::size_t i=0; const std::size_t n=s.size();
  auto digits=[&](unsigned count)->std::optional<unsigned>{
    if( i+count > n ){ return std::nullopt; }
    unsigned v=0;
    for( unsigned k=0; k<count; ++k ){ const char c=s[i+k]; if( c<'0' || c>'9' ){ return std::nullopt; } v=v*10+(unsigned)(c-'0'); }
    i+=count; return v;
  };
  auto eat=[&](char c){ if( i<n && s[i]==c ){ ++i; return true; } return false; };
  if( n==0 || n>64 ){ return std::nullopt; }
  const auto y=digits(4); if( !y ){ return std::nullopt; }
  const bool dashed=eat('-');
  const auto mo=digits(2); if( !mo ){ return std::nullopt; }
  if( dashed && !eat('-') ){ return std::nullopt; }
  const auto d=digits(2); if( !d ){ return std::nullopt; }
  if( *mo<1 || *mo>12 || *d<1 || *d>days_in_month(*y,*mo) ){ return std::nullopt; }
  std::int64_t day=days_from_civil(*y,*mo,*d);
  if( i==n ){ return date_text(day); }                       // a date alone
  if( !eat('T') && !eat(' ') ){ return std::nullopt; }
  const auto hh=digits(2); if( !hh || *hh>23 ){ return std::nullopt; }
  if( !eat(':') ){ return std::nullopt; }
  const auto mi=digits(2); if( !mi || *mi>59 ){ return std::nullopt; }
  unsigned ss=0; std::string frac;
  if( eat(':') ){
    const auto sv=digits(2); if( !sv || *sv>59 ){ return std::nullopt; }
    ss=*sv;
    if( eat('.') ){
      while( i<n && s[i]>='0' && s[i]<='9' ){ frac+=s[i++]; }
      if( frac.empty() || frac.size()>9 ){ return std::nullopt; }
    }
  }
  std::int64_t offset=0;                                      // seconds east of UTC
  if( eat('Z') ){ }
  else if( i<n && (s[i]=='+' || s[i]=='-') ){
    const int sign = s[i++]=='-' ? -1 : 1;
    const auto oh=digits(2); if( !oh || *oh>23 ){ return std::nullopt; }
    eat(':');
    unsigned om=0;
    if( i<n ){ const auto v=digits(2); if( !v || *v>59 ){ return std::nullopt; } om=*v; }
    offset = sign * (std::int64_t)(*oh*3600 + om*60);
  }
  if( i!=n ){ return std::nullopt; }
  // to UTC: the instant is local - offset
  std::int64_t secs = (std::int64_t)(*hh*3600 + *mi*60 + ss) - offset;
  day += secs >= 0 ? secs/86400 : -((-secs+86399)/86400);
  secs = ((secs%86400)+86400)%86400;
  const auto dt=date_text(day);
  if( !dt ){ return std::nullopt; }
  while( !frac.empty() && frac.back()=='0' ){ frac.pop_back(); }
  return *dt+"T"+two((unsigned)(secs/3600))+":"+two((unsigned)(secs/60%60))+":"+two((unsigned)(secs%60))+(frac.empty()?"":"."+frac);
}

// the day number (days since 1970-01-01) of the date part of a canonical or canonicalisable date
inline std::optional<std::int64_t> day_number(std::string_view s){
  const auto c=canonical_date(s); if( !c ){ return std::nullopt; }
  auto num=[&](std::size_t at,std::size_t len){ unsigned v=0; for( std::size_t k=0;k<len;++k ){ v=v*10+(unsigned)((*c)[at+k]-'0'); } return v; };
  return days_from_civil(num(0,4),num(5,2),num(8,2));
}

} // namespace qtl::date

#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1+defined TEST_H
#include <cassert>
#include <iostream>
#include <random>
#include <vector>
static int failures=0;
static void expect(const std::string &what,bool ok){ if( !ok ){ ++failures; std::cerr << "date test FAIL: " << what << "\n"; } }
static std::string show(const std::optional<std::string> &o){ return o ? *o : std::string("(none)"); }
static void check(std::string_view in,std::optional<std::string> want){
  const auto got=qtl::date::canonical_date(in);
  expect(std::string("canonical_date(\"")+std::string(in)+"\") = "+show(got)+", want "+show(want), got==want);
}
int main(){
  using namespace qtl::date;
  // the day numbering: anchors, and every day 0000-01-01 .. 9999-12-31 round-trips
  expect("1970-01-01 is day 0", days_from_civil(1970,1,1)==0);
  expect("2000-03-01 is day 11017", days_from_civil(2000,3,1)==11017);
  expect("0000-01-01 is day -719528", first_day==-719528);
  expect("9999-12-31 is day 2932896", last_day==2932896);
  { std::int64_t prev=first_day-1; bool ok=true;
    for( std::int64_t d=first_day; d<=last_day; ++d ){
      const civil c=civil_from_days(d);
      if( days_from_civil(c.y,c.m,c.d)!=d || d!=prev+1 || c.d<1 || c.d>days_in_month(c.y,c.m) ){ ok=false; break; }
      prev=d;
    }
    expect("every day number round-trips and months have their days", ok); }
  // leap years
  expect("leap years", leap(2000) && leap(2024) && !leap(1900) && !leap(2026) && leap(0) && !leap(100));
  // reading
  check("2026-12-25","2026-12-25");  check("20261225","2026-12-25");  check("0000-01-01","0000-01-01");  check("9999-12-31","9999-12-31");
  check("2024-02-29","2024-02-29");  check("2026-02-29",std::nullopt); check("1900-02-29",std::nullopt); check("2026-04-31",std::nullopt);
  check("2026-13-01",std::nullopt);  check("2026-00-10",std::nullopt); check("2026-12-00",std::nullopt);
  check("2026-12-25T10:30","2026-12-25T10:30:00");  check("2026-12-25 10:30:15","2026-12-25T10:30:15");
  check("2026-12-25T10:30:15Z","2026-12-25T10:30:15");  check("2026-12-25T10:30:15.500Z","2026-12-25T10:30:15.5");
  check("2026-12-25T10:30:15.000","2026-12-25T10:30:15");  check("2026-12-25T10:30:15.123456789","2026-12-25T10:30:15.123456789");
  check("2026-12-25T10:30:15.1234567890",std::nullopt);  check("2026-12-25T10:30:15.",std::nullopt);
  check("2026-12-25T24:00:00",std::nullopt);  check("2026-12-25T23:60:00",std::nullopt);  check("2026-12-25T23:59:60",std::nullopt);
  check("2026-12-25T23:59:59","2026-12-25T23:59:59");
  // offsets are converted to UTC, across day, month and year boundaries
  check("2026-12-25T01:30:00+05:30","2026-12-24T20:00:00");  check("2026-12-31T20:00:00-08:00","2027-01-01T04:00:00");
  check("2026-12-31T20:00:00-0800","2027-01-01T04:00:00");  check("2026-12-31T20:00:00-08","2027-01-01T04:00:00");
  check("2024-03-01T00:30:00+01:00","2024-02-29T23:30:00");  check("2026-01-01T00:00:00+00:00","2026-01-01T00:00:00");
  check("0000-01-01T00:00:00+01:00",std::nullopt);  check("9999-12-31T23:00:00-02:00",std::nullopt);
  check("0000-01-01T00:00:00-01:00","0000-01-01T01:00:00");
  // not ISO calendar forms
  for( const char *bad : {"","abc","2026-1-5","2026/12/25","2026-12-25T","2026-12-25T10","2026-W52-5","2026-359","+2026-12-25","20261","2026-12-25x",
                          "2026-12-25t10:30:00","2026-12-25T10:30:00z","2026-12-25T10:30:00+","2026-12-25T10:30:00+5:30","2026-1225","202612-25",
                          " 2026-12-25","2026-12-25 ","2026-12-25T10:30:00 Z"} ){ check(bad,std::nullopt); }
  { std::string nul("2026-12-25"); nul.push_back('\0'); check(nul,std::nullopt); }
  check(std::string(70,'1'),std::nullopt);
  // canonical output is a fixed point, and string order is chronological order (compared with the instant computed
  // separately: day, seconds, and the fraction as a nine digit number)
  {
    std::mt19937_64 g(5);
    struct item { std::string text; std::int64_t day, secs; std::string frac9; bool datetime; };
    std::vector<item> items;
    for( int i=0; i<20000; ++i ){
      const std::int64_t day=first_day+(std::int64_t)(g()%(last_day-first_day+1));
      const civil c=civil_from_days(day);
      std::string t=four(c.y)+"-"+two(c.m)+"-"+two(c.d);
      item it{t,day,0,"000000000",false};
      if( g()%3 ){
        it.datetime=true; it.secs=(std::int64_t)(g()%86400);
        t+="T"+two((unsigned)(it.secs/3600))+":"+two((unsigned)(it.secs/60%60))+":"+two((unsigned)(it.secs%60));
        if( g()%2 ){ std::string f; const unsigned nd=1+g()%9; for( unsigned k=0;k<nd;++k ){ f+=(char)('0'+g()%(k+1==nd?9:10)+(k+1==nd?1:0)); } t+="."+f; it.frac9=f+std::string(9-f.size(),'0'); }
        it.text=t;
      }
      const auto canon=canonical_date(it.text);
      expect("random canonical text is accepted unchanged: "+it.text, canon && *canon==it.text);
      if( canon ){ const auto again=canonical_date(*canon); expect("fixed point: "+*canon, again && *again==*canon); }
      items.push_back(it);
    }
    long pairs=0; bool ok=true;
    for( std::size_t i=0; i+1<items.size() && ok; ++i ){
      for( std::size_t j=i+1; j<std::min(items.size(),i+60); ++j ){
        const item &a=items[i], &b=items[j];
        // the order of (day, a date alone before its datetimes, seconds, fraction)
        auto key=[](const item &x){ return std::make_tuple(x.day, x.datetime?1:0, x.secs, x.frac9); };
        const bool by_time = key(a)<key(b), by_text = a.text<b.text;
        if( by_time!=by_text && key(a)!=key(b) ){ ok=false; expect("order: "+a.text+" vs "+b.text,false); break; }
        ++pairs;
      }
    }
    expect("string order is chronological order ("+std::to_string(pairs)+" pairs)",ok);
  }
  // an offset form and its UTC form are the same value, spelled the same after conversion
  check("2026-06-15T12:00:00+02:00","2026-06-15T10:00:00");  check("2026-06-15T10:00:00Z","2026-06-15T10:00:00");
  expect("day_number", day_number("2026-12-25T23:00:00-05:00")==days_from_civil(2026,12,26) && day_number("1970-01-01")==0 && !day_number("nope"));
  if( failures ){ std::cerr << failures << " date test failures\n"; return 1; }
  std::cerr << "date tests PASSED\n";
  return 0;
}
#endif
