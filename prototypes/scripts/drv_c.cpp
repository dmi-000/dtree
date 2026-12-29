#define TEST_H "qtl/sql.h"
#define main sql_test_main
#include "qtl/sql.h"
#undef main
#include <iostream>
int main(){ std::string line; while( std::getline(std::cin,line) ){ std::cout << ">>> " << line << "\n"; qtl::hints_seen.clear(); parse_test(line+"\n"); for( auto &h : qtl::hints_seen ){ std::cout << "HINT ends@" << h.first << " [" << h.second << "]\n"; } } }
