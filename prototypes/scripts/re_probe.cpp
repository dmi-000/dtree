#include <regex>
#include <iostream>
int main(){
  for( const char *p : {"(.)(?=.*\\1)", "(.)(?=\\1)", "(.)\\1", "(.).*\\1", "(?=.*(a))"} ){
    std::regex re(p, std::regex::ECMAScript); std::smatch m; std::string s = "contralto"; int n = 0;
    for( auto it = std::sregex_iterator(s.begin(), s.end(), re); it != std::sregex_iterator(); ++it ){ ++n; }
    std::cout << p << " : " << n << " matches in 'contralto'\n";
  }
}
