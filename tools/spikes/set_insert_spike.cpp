// Spike (throwaway): what would it cost to store rows as a SET (insert is idempotent)?
//
// Today block::insert appends and never looks; a query shows each row once (dedup_search) and DELETE removes every copy.
// Three ways to insert N rows into one leaf-sized block, with a fraction `dup` of the inserts repeating a row already held:
//   0 plain   : block::insert as it is.
//   1 eager   : look first (binary search of the sorted part by framed bytes, a hash set of the tail's rows), append only if absent.
//   4 tail-only : look only in a hash set of the tail's rows (catches a repeat that arrives soon; older copies wait for a merge)
//   5 sorted-only: look only in the sorted part (binary search); no hash set
//   6 lazy, one pass: as 2 but the copies are dropped inside the one rebuild a merge makes (what a real change would do)
//   3 setup only (builds the rows, inserts none: subtract it)
//   2 lazy    : plain insert, and drop adjacent-equal rows when the tail is merged (merge already compares neighbours to set
//               sorted_distinct_); a row stored twice is stored once after the next merge. Done here by rebuilding the block.
// Built with -Dprivate=public so the spike reaches block's framed_bytes()/offsets (a real change would live inside block).
//   clang++ -std=c++20 -O1 -g -w -isystem /opt/homebrew/include -iquote . -Dprivate=public -Dprotected=public -o build/set_insert_spike tools/spikes/set_insert_spike.cpp
//   /usr/bin/time -l build/set_insert_spike MODE LEAF_ROWS DUP_PERCENT [REPEATS]       (instructions retired is the number to compare)
#include "qtl/store.h"
#include <iostream>
#include <random>
#include <unordered_set>
using namespace qtl;

// A block that drops duplicate rows when it merges (mode 2): the merge of block.h plus one pass that removes adjacent-equal rows.
static void merge_dropping_duplicates(block &b){
  b.merge();                                              // sorted; equal rows are adjacent; sorted_distinct_ says whether any are
  if( b.sorted_distinct_ ){ return; }
  std::string nb; std::vector<std::size_t> no; std::string_view prev; bool have = false; std::size_t kept = 0;
  for( std::size_t i = 0; i < b.n_; ++i ){
    const std::string_view cur = b.framed_bytes(i);
    if( have && cur == prev ){ continue; }
    no.push_back(nb.size());
    const std::size_t end = i + 1 < b.n_ ? b.offsets_[i + 1] : b.bytes_.size();
    nb.append(b.bytes_.data() + b.offsets_[i], end - b.offsets_[i]);
    prev = cur; have = true; ++kept;
  }
  // `prev` views the old buffer: it is only compared before the swap, below
  b.bytes_ = std::move(nb); b.offsets_ = std::move(no); b.n_ = kept; b.sorted_ = kept; b.summary_.count = kept; b.sorted_distinct_ = true;
}

// mode 6: block::merge's own rebuild with the copies dropped in the same pass (what a real change would do): no second rebuild
static void merge_in_one_pass(block &b){
  if( b.sorted_ == b.n_ ){ return; }
  std::vector<std::size_t> tail(b.n_ - b.sorted_), prefix(b.sorted_), order;
  std::iota(tail.begin(), tail.end(), b.sorted_); std::iota(prefix.begin(), prefix.end(), std::size_t(0));
  auto less = [&](std::size_t x, std::size_t y){ return b.framed_bytes(x) < b.framed_bytes(y); };
  std::sort(tail.begin(), tail.end(), less);
  order.reserve(b.n_);
  std::merge(prefix.begin(), prefix.end(), tail.begin(), tail.end(), std::back_inserter(order), less);
  std::string nb; nb.reserve(b.bytes_.size()); std::vector<std::size_t> no; no.reserve(b.n_);
  for( std::size_t k = 0; k < order.size(); ++k ){
    const std::size_t i = order[k];
    if( k > 0 && b.framed_bytes(i) == b.framed_bytes(order[k - 1]) ){ continue; }     // a copy of the row just kept
    no.push_back(nb.size());
    const std::size_t end = i + 1 < b.n_ ? b.offsets_[i + 1] : b.bytes_.size();
    nb.append(b.bytes_.data() + b.offsets_[i], end - b.offsets_[i]);
  }
  b.n_ = no.size(); b.summary_.count = b.n_; b.bytes_ = std::move(nb); b.offsets_ = std::move(no); b.sorted_ = b.n_; b.sorted_distinct_ = true; ++b.generation_;
}

// first sorted row whose framed bytes are not below key
static bool sorted_has(const block &b, std::string_view key){
  std::size_t lo = 0, hi = b.sorted_;
  while( lo < hi ){ const std::size_t m = (lo + hi) / 2; if( b.framed_bytes(m) < key ){ lo = m + 1; }else{ hi = m; } }
  return lo < b.sorted_ && b.framed_bytes(lo) == key;
}

int main(int argc, char **argv){
  const int mode = argc > 1 ? std::atoi(argv[1]) : 0;
  const std::size_t leaf = argc > 2 ? std::atoi(argv[2]) : 5000;
  const int dup = argc > 3 ? std::atoi(argv[3]) : 0;
  const int repeats = argc > 4 ? std::atoi(argv[4]) : 40;
  std::mt19937_64 rng(5);
  std::vector<std::string> words; for( int i = 0; i < 1000; ++i ){ words.push_back("w" + std::to_string(rng() % 100000)); }
  std::vector<row> made;                                  // the rows to insert, fixed before timing so every mode inserts the same ones
  for( int rep = 0; rep < repeats; ++rep ){
    std::vector<row> pool;
    for( std::size_t i = 0; i < leaf; ++i ){
      if( !pool.empty() && int(rng() % 100) < dup ){ made.push_back(pool[rng() % pool.size()]); }
      else{ row r{lex::scalar(words[rng() % words.size()]), lex::scalar((int)(rng() % 50)), lex::scalar((int)(rep * leaf + i))}; pool.push_back(r); made.push_back(r); }
    }
  }
  if( mode == 3 ){ std::cout << "mode 3: setup only, rows offered " << made.size() << "\n"; return 0; }   // the cost of building the rows, to subtract
  unsigned long held = 0, appended = 0, found_sorted = 0, found_tail = 0, peak_set = 0;
  for( int rep = 0; rep < repeats; ++rep ){
    block b; b.auto_merge = (mode != 2 && mode != 6);
    std::unordered_set<std::string> tail;                 // eager: the tail's rows
    for( std::size_t i = 0; i < leaf; ++i ){
      const row &r = made[rep * leaf + i];
      if( mode == 1 ){
        std::string key; block::encode_row(key, r); key += block::row_end();
        if( tail.count(key) ){ ++found_tail; continue; }
        if( sorted_has(b, key) ){ ++found_sorted; continue; }
        b.insert(r); ++appended;
        if( b.tail_rows() == 0 ){ tail.clear(); }         // insert merged the tail into the sorted part
        else{ tail.insert(std::move(key)); peak_set = std::max<unsigned long>(peak_set, tail.size()); }
      }else if( mode == 4 || mode == 5 ){
        std::string key; block::encode_row(key, r); key += block::row_end();
        if( mode == 4 && tail.count(key) ){ ++found_tail; continue; }
        if( mode == 5 && sorted_has(b, key) ){ ++found_sorted; continue; }
        b.insert(r); ++appended;
        if( mode == 4 ){ if( b.tail_rows() == 0 ){ tail.clear(); }else{ tail.insert(std::move(key)); peak_set = std::max<unsigned long>(peak_set, tail.size()); } }
      }else if( mode == 6 ){
        b.insert(r); ++appended;
        if( b.tail_rows() > block::merge_min_tail && b.tail_rows() > b.sorted_ / block::merge_fraction ){ merge_in_one_pass(b); }
      }else if( mode == 2 ){
        b.insert(r); ++appended;
        if( b.tail_rows() > block::merge_min_tail && b.tail_rows() > b.sorted_ / block::merge_fraction ){ merge_dropping_duplicates(b); }
      }else{ b.insert(r); ++appended; }
    }
    if( mode == 2 ){ merge_dropping_duplicates(b); }else if( mode == 6 ){ merge_in_one_pass(b); }else{ b.merge(); }   // every mode ends with one full merge, so the totals are comparable
    held += b.size();
  }
  std::cout << "mode " << mode << " leaf " << leaf << " dup% " << dup << " x" << repeats << ": rows offered " << made.size()
            << ", rows held at the end " << held << ", appended " << appended << ", found in sorted part " << found_sorted
            << ", found in tail " << found_tail << ", peak tail set " << peak_set << "\n";
}
