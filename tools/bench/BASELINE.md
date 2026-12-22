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
