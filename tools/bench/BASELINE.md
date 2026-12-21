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
