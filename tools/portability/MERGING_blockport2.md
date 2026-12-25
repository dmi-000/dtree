# Merging `generalize` (fb3b85e) with questrel/dtree `blockport2` (9cb6d81)

Tried on 2026-12-25 in a scratch worktree (`git merge --no-commit refs/review/blockport2` into `generalize`); nothing was pushed.
Two files conflict.

1. `qtl/lattice.h`, the `BASE_T` macro of `vertex_ptr`. Keep both changes:
   `#define BASE_T std::tuple<qtl::path,qtl::counted_ptr<vertex>>`   (`qtl::path` from generalize, `counted_ptr` from blockport2)

2. `qtl/block.h`, `split_sorted_column0`. generalize now gives each half an exact column 0 range (fb3b85e); blockport2 builds the halves
   through `halves(runs, low_summary, high_summary, in_file)`. Keep blockport2's structure and compute the two summaries first:
   ```
   std::pair<block, block> split_sorted_column0(std::string_view at, bool equal_goes_low, bool in_file = false) const {
     const std::size_t k = equal_goes_low ? upper(at) : lower(at);
     std::vector<run> runs;  add_run(runs, 0, k, true);  add_run(runs, k, sorted_, false);
     std::optional<std::string_view> lo0[2], hi0[2];                       // [0] low half, [1] high half
     auto first_c0 = [&](std::size_t a, std::size_t b){ for( std::size_t i = a; i < b; ++i ){ if( auto c = row_at(i).column_view(0) ){ return c; } } return std::optional<std::string_view>(); };
     auto last_c0  = [&](std::size_t a, std::size_t b){ for( std::size_t i = b; i > a; --i ){ if( auto c = row_at(i-1).column_view(0) ){ return c; } } return std::optional<std::string_view>(); };
     lo0[0] = first_c0(0, k);       hi0[0] = last_c0(0, k);
     lo0[1] = first_c0(k, sorted_); hi0[1] = last_c0(k, sorted_);
     for( std::size_t i = sorted_; i < n_; ++i ){                          // the tail: read to place the row, so counted for free
       const auto c0 = row_at(i).column_view(0);
       const bool low = !c0 || (equal_goes_low ? *c0 <= at : *c0 < at);
       add_run(runs, i, i + 1, low);
       if( c0 ){ const int h = low ? 0 : 1; if( !lo0[h] || *c0 < *lo0[h] ){ lo0[h] = c0; } if( !hi0[h] || *hi0[h] < *c0 ){ hi0[h] = c0; } }
     }
     block_summary part[2] = {summary_, summary_};
     for( int h : {0, 1} ){
       if( part[h].lo.empty() ){ part[h].lo.resize(1); part[h].hi.resize(1); }
       part[h].lo[0] = lo0[h] ? std::optional<std::string>(std::string(*lo0[h])) : std::nullopt;
       part[h].hi[0] = hi0[h] ? std::optional<std::string>(std::string(*hi0[h])) : std::nullopt;
     }
     return halves(runs, part[0], part[1], in_file);
   }
   ```
Then apply `blockport2_macos_sigbus.patch` (macOS only matters, but it is harmless elsewhere: it installs the SIGBUS handler under `__APPLE__`).

## Results of the merged tree (macOS, Apple clang 21)
`make check`, `make harden` and `make soak` (60 seeds x 100 rounds, plain and mixed: 12,098 and 11,983 queries) pass; block, store (including
blockport2's section 61 and generalize's section 55 guard: a one-column prefix evaluates 0 rows once learned), and sql pass;
`mapped_test`, `tx_test unit` (300 rounds), `kill` and `power` (100 rounds each) and `filter_test` (300 trials, 12,000 queries) pass with 0 wrong.
It also builds with g++ 13.4 (syntax check of the engine, the store, block and sql tests, and the three mapped programs).
