# Baseline before the prefix-compression work

Taken 2026-12-20/21 at commit `08fbafb` (code identical to `676496a`), `-O2`, with
`tools/bench/bench.py 200000 3` and `tools/bench/bench.py audit 200000`.
Apple clang 21, macOS 27.2, 32 GB. Timings are medians of 3 runs and vary by about 10%
from run to run; memory and file size are stable.

The data: 200,000 rows of six columns (id string, category string, integer, two-decimal
number, random word, small integer), inserted in shuffled order through
`INSERT INTO t VALUES ...` statements. The 12 queries are listed in `bench.py`.

## Size and speed

| | |
|---|---|
| load 200,000 rows and save | 3.5 s, peak 389 MB |
| saved database file | 9,061,520 bytes (45 bytes a row) |
| open the saved file, run nothing | 2.7 s, peak 655 MB (about 3.3 KB a row) |
| 12 queries, first time in a process | 20.4 s in total (0.5-4.2 s each) |
| the same 12, each further run | 6.1 s in total; 8 of them under 0.3 s |
| peak memory while querying | 1.4 GB for queries that split the index, 655 MB for those that do not |
| file after the queries are saved | 9,075,210 bytes (+14 KB: the index is stored too) |

The queries that never get faster on repeat (arithmetic, column against column, the two
regular-expression ones) are the ones the index cannot split on.

One value is 160 bytes in memory (`sizeof(lex::scalar)`), an interval 344 bytes.

## What prefixes could save (leaf audit)

After loading, the index is one leaf holding all 200,000 rows. After the 12 queries run
twice it has 96 leaves and 95 interior vertices, and the 3 largest leaves hold 42% of
the rows. Of 5,861,510 bytes of column values:

| prefix taken from | saved |
|---|---|
| each leaf's range (both ends bounded) | 39,519 bytes (0.7%) |
| the rows actually in the leaf | 1,089,249 bytes (18%) |

Most of the second figure is the table-name column (identical in every row) and the id and
category columns. Numeric columns save almost nothing.

## Reproducing

    python3 tools/bench/bench.py 200000 3       # timings (builds into build/)
    python3 tools/bench/bench.py audit 200000   # the leaf audit

Set `DTREE_PY_PATH` to compare with another implementation of the statement language,
`IMPLS=c++O2` to run only the C++ build. `build/` is not tracked.

## After phase 2, step 2 (leaves are blocks), 2026-12-21

Same data, machine and command (`IMPLS=c++O2 python3 tools/bench/bench.py 200000 3`). A
single run, so timings carry the usual ~10% noise. Rows are still expanded to
`qtl::row` one at a time to be evaluated; nothing reads columns lazily yet.

| | baseline | blocks |
|---|---|---|
| load 200,000 rows and save | 3.5 s, 389 MB | 5.6 s, 120 MB |
| saved file | 9,061,520 | 9,061,520 (same size) |
| open the saved file | 2.7 s, 655 MB | 2.9 s, 90 MB |
| 12 queries, first time | 20.4 s total | 47.3 s total |
| the same 12, each further run | 6.1 s | 15.0 s |
| peak memory while querying | 1.4 GB / 655 MB | 91-165 MB |
| file after the queries are saved | 9,075,210 | 9,075,213 |

Memory fell about 7x on open and about 9x while querying; the file is unchanged in size.
Queries are about 2.3x slower: every row visited is rebuilt as scalars (160 bytes each)
from the bytes. That is the cost the plan named (section 8, "Evaluation cost"); the next
steps (evaluate through column callbacks, no copy of the row for rows that fail) target it.

## Step 3 tried and dropped; number parsing fixed, 2026-12-21

**Evaluating through column callbacks was slower, so it was reverted.** An `intvec` built
from callbacks (only the columns an expression names are read from the bytes) plus a
sample that builds a failing row only if it is kept. Run alone, same data, back to back
(seconds for one full query, including 2.9 s start-up; lower is better):

| query | blocks, rows expanded | callbacks |
|---|---|---|
| x range | 6.2-6.5 | 6.4-6.6 |
| regex MATCH | 4.5 | 5.0-5.2 |
| arithmetic | 5.1 | 6.3 |

Reading a column walks the row from its start and builds a scalar for each step, and the
callbacks are `std::function`s, so two or three columns cost more than expanding the
whole row once. A cheaper cursor (offsets found once, no scalar per skipped column) was not tried.

**Where the time was.** Profiling (`/usr/bin/sample`) showed most of every query in
`std::regex`, not in blocks: each comparison result is turned into an interval with
`number(int)`, which formats a double and parses it back in `number::sem(string)`, and that
function ran three regular expressions (hex/octal/binary prefixes, `inf`) on every call. They can
only match text starting with `0x`, `0o`, `0b` or `inf` (after a sign), so `sem(string)`
now skips them otherwise. Test: `number.h` `overflow_tests`; with the skip forced off the test fails.

Blocks plus this fix, same command as above (one run):

| | baseline | blocks (step 2) | blocks + number fix |
|---|---|---|---|
| load and save | 3.5 s, 389 MB | 5.6 s, 120 MB | 4.0 s, 120 MB |
| open the saved file | 2.7 s, 655 MB | 2.9 s, 90 MB | 2.9 s, 90 MB |
| 12 queries, first time | 20.4 s | 47.3 s | 35.5 s |
| the same 12, each further run | 6.1 s | 15.0 s | 10.2 s |
| peak memory while querying | 1.4 GB / 655 MB | 91-165 MB | 90-149 MB |

Not measured: the baseline code with the number fix. It would also be faster than 20.4 s,
so the 35.5 s is not a like-for-like slowdown figure. That run (checkout `676496a`, apply the
same change to `number.h`) is the fair comparison for the cost of blocks.

## Cheaper truth values and whole-number parsing, 2026-12-21

`interval(kleen::F)` reuses one zero instead of formatting and parsing two, and
`sem(double)` builds the digits of a whole number below 1e15 directly. Differential test
in `number.h` `overflow_tests` against the text route (about 20,000 values; fails if the
fast path is off by one).

One run: "each further run" total 6.2 s (baseline 6.1 s, blocks 15.0 s, blocks + parsing
fix 10.2 s); all 12 queries run twice in one process, with the save: 24.4 s (39.5 s before this change).
Peak memory 90-156 MB. **The "first time" column of this run is unreliable:** it is the
time minus a start-up measured in a separate run, and the start-up came out 3.64 s here
(2.9 s earlier), which made five of the twelve negative. Compare the "further run" and the
all-in-one-process times; do not quote 9.9 s as a first-run total. A fair first-run figure
needs the start-up taken inside the same process, which the harness does not yet do.

## The regex in the byte iterator, and the fair comparison, 2026-12-21

The 7x slowdown that was still left was one function. `lex::string::_iterator::operator+=(regex)`
found the end of every element of an encoded value (every column of every row read from
bytes, and every element read while loading) with `std::regex_search`: 64% of one profile
was under `block::split` for this reason alone. It is now a hand-written scan with the
same rules (`string.h`, `operator+=(const eof_re&)`); the regex stays as the reference.
`container.h` runs a differential test of the two on 440,000 random byte strings (276,776
with an end found, 0 differ); the test fails if the scan is wrong (checked with a mutation).

Three trees built from the same `bench.py` (which now subtracts a start-up measured in the
same repetition), run one after the other, 200,000 rows, `-O2`, one run each:

| | original `676496a` | + number fixes and scan | blocks + the same fixes |
|---|---|---|---|
| load and save | 4.2 s, 657 MB | 3.6 s, 388 MB | 3.8 s, 115 MB |
| open the saved file | 4.2 s, 657 MB | 0.29 s, 659 MB | 0.08 s, 90 MB |
| 12 queries, first time | 25.6 s | 4.3 s | 3.7 s |
| the same 12, each further run | 6.7 s | 1.15 s | 1.18 s |
| all 12 twice in one process, with save | 24.4 s, 1356 MB | 3.6 s, 1420 MB | 3.8 s, 103 MB |
| peak memory while querying | 1.4 GB / 659 MB | 1.4 GB / 659 MB | 90-155 MB |
| saved file | 9,061,520 | 9,061,520 | 9,061,520 |

So against the same code with the same fixes, blocks cost nothing measurable in time and
use about 7x less memory at open and about 14x less while querying. Compared with the
original, the three changes made everything 5-7x faster. (The earlier step 2 figure of "2.3x
slower" was the regex in the iterator, not blocks, and the earlier "back to baseline" figure
compared fixed blocks with an unfixed baseline.)

Not run: a second repetition of any row of this table; the timings carry the usual ~10%.

Profile after this (arithmetic query, repeated): no single hotspot. The largest items are
`lex::number` copying (about 17% of samples), `snprintf` in `sem(double)` for values that are
not whole numbers, and `lex::string` temporaries.

## Functions over ranges (2026-12-24, `tools/bench/rounded.cpp`)
200,000 rows, 300 queries `FLOOR(col0) == k`: off 119.8 s CPU, 60,000,000 rows evaluated; on 4.4 s, 2,172,996 rows
evaluated (answers and checksum identical). See DESIGN_NOTES.md section 43.

## Joins (2026-12-24, `tools/bench/join.cpp`)
- `ON a.k == b.k`, 200 x 100,000: hash 0.14 s, scan 12.0 s (identical output). 5,000 x 200,000: hash 0.36 s.
- band `b.k >= a.k && b.k < a.k + 2`, 300 x 50,000: substituted query on a pre-split b 0.84 s, scan 58.4 s.
- `FLOOR(b.k) == a.k`, 300 x 50,000: 0.82 s against 40.6 s. Band 5,000 x 200,000: 5.7 s.

## COUNT without reading rows (2026-12-26, `tools/bench/count.cpp`, -O2)
200,000 rows (two columns), each query run three times first so the store has split on it, then 5 timed counts, CPU time, one run on a busy
machine (so the ratios mean more than the seconds). `count_rows()` against counting the rows a loop visits; the counts are equal.
- no predicate: loop 0.0785 s, count_rows 0.0066 s (11.8x); one leaf counted whole (200,000 rows), 0 rows read.
- `col0 >= 500` (100,018 rows): 0.0345 s against 0.0029 s (11.9x); `col0 >= 500 && col1 < N/2` (49,852 rows): 0.0171 s against under 0.1 ms;
  `col0 == 7` (202 rows): 0.0001 s. In each the warm-up had split the store so that one leaf held exactly the rows of the query.
- The 12x is the tail: a freshly loaded leaf has an unsorted tail, which `distinct_rows` sorts as views (n log n) to count the different rows;
  a merged leaf with no equal rows would cost nothing. The shortcut applies to COUNT(*) alone; `COUNT(x)` and expressions still read rows.

## Prefix search across branches, by instructions retired (2026-12-27, `tools/bench/prefix.cpp`, -O2)
200,000 rows, 500 one-column and 500 two-column prefix queries. Other projects share this machine, so the measure is INSTRUCTIONS RETIRED (`/usr/bin/time -l`;
it barely moves with load: spread 0.1% to 0.7% over 6 to 8 alternating runs) with the fastest and median wall times beside it. Answers (checksums) are identical in every build.
- generalize alone: merge base c2f7ea9 31.57 G, 37064b0 31.65 G, 1855d65 31.59 G (rows evaluated 2,411,449 / 2,411,449 / 2,405,325): no extra work from generalize.
- blockport2 (9cb6d81) alone: 5.16 G instructions, 0.115 s for the 1-column queries, 0 rows evaluated: about 6x fewer instructions and 12x faster than generalize on this benchmark
  (its prefix lookups search the sorted leaf, so no row is evaluated once the store has learned the split).
- blockport2 merged with generalize 1855d65 (merge done in a scratch worktree by MERGING_blockport2.md; the same two conflicts): 5.19 G, instructions +0.62% over blockport2,
  cycles +0.2%, fastest 1-column time 0.109 s against 0.101 s (+7.5%) but the medians differ by 2.3% (0.1158 against 0.1132); rows evaluated and answers identical.
  So there is a real but small cost in instructions (under 1%); a 6% wall-time difference measured on a shared machine is mostly noise, and the instruction count is the number to compare.

### Where the +0.6% goes (2026-12-28, blockport4 e80c417 against blockport2 9cb6d81, `tools/bench/prefix.cpp`, -O2, 200,000 rows, 500 queries)
Chris's blockport4 is blockport2 plus the mapped file and transactions, merged with generalize af16a7d, so it is not the pure merge measured above; it is what was available to take apart.
Instructions retired, 3 runs each, spread under 0.1%: blockport2 5.158 G, blockport4 5.244 G (+1.7%). Load alone (queries 0): 2.277 G and 2.314 G (+0.04 G, +1.6%); so the queries add 2.881 G and 2.930 G (+0.049 G, +1.7%).
- `qtl::use_function_ranges = false` (generalize's range-exact functions) changes nothing: 5.246 G.
- Exact call counts, from clang's source-based coverage (`-fprofile-instr-generate -fcoverage-mapping`, -O0, 30,000 rows, 200 queries; identical answers): the sum of all function entries is +286,370 (+0.96%) in blockport4, of which
  `block::framed_bytes` is +283,110 (1,006,550 to 1,289,660). Every one of those calls is in the LOAD phase (load only: the same counts; the queries alone: 0 difference). They are the adjacent-equal loop of `merge()` that sets
  `sorted_distinct_` (two calls per merged row). 37 M instructions over 283 k calls is about 131 instructions a call, which is the whole load-phase difference. So the load-phase cost is the price of that flag, and half of it is avoidable:
  the loop calls `framed_bytes` twice per row where the previous row's view could be kept (not done; saves about 0.35% of this benchmark).
- The search-phase +1.7% (+49 M instructions, about 98 k per query) is NOT explained: the queries call the same functions the same number of times, except `optree::hints` and one constructor, which are called a handful of times per
  query (3 to 6 calls) in blockport4 and were absent from blockport2's profile. The extra instructions are inside calls, or in code generation (inlining differs between the two trees); call counts cannot show either.
  Tools that would: per-function instruction counts (Instruments or Linux `perf record -e instructions`), which this machine does not have. Chris has Linux and `perf`; the measurement to ask for is `perf record -e instructions` of
  `prefix.cpp` on blockport2 and blockport4, and the difference per symbol.
- The earlier merge of 1855d65 (before `sorted_distinct_` existed) had load +0.16% and search +1.0%, so the search-phase part was already there before the flag and the flag's cost was added to load later.
Scratch trees: blockport2 and blockport4 extracted with `git archive`, nothing added to the repository's refs except the read-only fetch of `upstream/blockport4`.
