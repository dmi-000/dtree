// Replay a recorded workload (qtl/recorder.h) under several engine settings and compare what it costs (2027-01-01; DESIGN_NOTES 75). The log is the inserts, queries and deletes of a real run
// (DTREE_RECORD=FILE in the environment of the process that ran them); each replay starts from an EMPTY store and plays the log in order, so the rows returned and the counters are exact and repeat
// every time. One line per setting: rows returned, an order-free checksum (must be the same for every setting: the answers do not depend on the settings), vertices visited, leaf rows evaluated, leaves and vertices at the end,
// and the replay's time (advisory: single timings).
//   build/replay LOG [SETTING ...]      a SETTING is a comma list of name=value (no spaces); no SETTING: one run with the defaults
//   names: waste (store::split_waste_factor), minrows (split_min_rows), vertexrows (split_vertex_rows), rangefrac (leaf_seek_range_fraction), tailmerge (tail_merge_rows), seek (use_leaf_seek 0/1), splitonread (0/1)
//   example: build/replay my.log waste=0 waste=1 waste=2 waste=1,minrows=1000
#include "qtl/store.h"
#include <chrono>
#include <cstdio>
#include <iostream>
#include <sstream>
using namespace qtl;
int main(int argc, char **argv){
  if( argc < 2 ){ std::cerr << "usage: replay LOG [SETTING ...]   (see the top of tools/bench/replay.cpp)\n"; return 2; }
  const std::string log = argv[1];
  std::vector<std::string> settings; for( int i = 2; i < argc; ++i ){ settings.push_back(argv[i]); } if( settings.empty() ){ settings.push_back("defaults"); }
  const auto d_waste = store::split_waste_factor; const auto d_min = store::split_min_rows; const auto d_vertex = store::split_vertex_rows; const auto d_range = qtl::leaf_seek_range_fraction;
  const auto d_tail = store::tail_merge_rows; const auto d_seek = qtl::use_leaf_seek; const auto d_sor = store::split_on_read;
  std::printf("%-28s %10s %18s %10s %12s %8s %9s %8s\n", "setting", "rows", "checksum", "visited", "evaluated", "leaves", "vertices", "seconds");
  unsigned long long first = 0; bool have = false; int differ = 0;
  for( auto const &st : settings ){
    store::split_waste_factor = d_waste; store::split_min_rows = d_min; store::split_vertex_rows = d_vertex; qtl::leaf_seek_range_fraction = d_range; store::tail_merge_rows = d_tail; qtl::use_leaf_seek = d_seek; store::split_on_read = d_sor;
    std::stringstream ss(st); std::string kv;
    while( st != "defaults" && std::getline(ss, kv, ',') ){
      const auto eq = kv.find('='); if( eq == std::string::npos ){ std::cerr << "bad setting " << kv << "\n"; return 2; }
      const std::string k = kv.substr(0, eq); const double v = std::atof(kv.c_str() + eq + 1);
      if( k == "waste" ){ store::split_waste_factor = v; } else if( k == "minrows" ){ store::split_min_rows = (std::size_t)v; } else if( k == "vertexrows" ){ store::split_vertex_rows = v; }
      else if( k == "rangefrac" ){ qtl::leaf_seek_range_fraction = (std::size_t)v; } else if( k == "tailmerge" ){ store::tail_merge_rows = (std::size_t)v; }
      else if( k == "seek" ){ qtl::use_leaf_seek = v != 0; } else if( k == "splitonread" ){ store::split_on_read = v != 0; }
      else{ std::cerr << "unknown setting " << k << "\n"; return 2; }
    }
    const auto t0 = std::chrono::steady_clock::now();
    const auto r = store::replay(log);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if( !have ){ first = r.checksum; have = true; } else if( r.checksum != first ){ ++differ; }
    std::printf("%-28s %10lu %018llx %10lu %12lu %8lu %9lu %8.2f\n", st.c_str(), r.rows, r.checksum, r.visited, r.evaluated, r.leaves, r.vertices, secs);
    if( r.unreplayable ){ std::printf("  (%lu lines could not be replayed)\n", r.unreplayable); }
  }
  if( differ ){ std::printf("ANSWERS DIFFER between settings: %d\n", differ); return 1; }
  return 0;
}
