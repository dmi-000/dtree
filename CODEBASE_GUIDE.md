# Codebase Guide — qtl (query template library)

*Written to enable rapid context recovery after a gap. Focuses on non-obvious
relationships, historical context, and active vs dead code. Line numbers are
approximate and may drift; use grep to confirm.*

---

## Build system

```
make <name>.test.out       # compile qtl/<name>.h as top-level TU via test.cpp
make check                 # the incremental gate: the units a change touches, on clang++ and g++ (TEST_SUITE_DESIGN.md 8.5)
make -B check-all          # build and run every test in tests-manifest (exit codes checked): the complete run
make soak                  # randomized store-against-model run (tools/soak/soak.cpp)
make harden                # store test + short soak under ASan, UBSan and the library's own checks
make <name>.asan.test.out  # AddressSanitizer build of one test (also .ubsan., .san.)
```

`test.cpp` just does `#include TEST_H` where `TEST_H` is set on the command line.
Each header contains its own `main()` and test code inside:
```cpp
#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1+defined TEST_H
// test code here — compiled only when this header IS the top-level TU
#endif
```
This is **intentional** — headers are self-testing compilation units. Do not treat
the test code as dead or move it out.

Compiler: `clang++`, `-std=c++20`; Boost headers from `/opt/homebrew/include` (macOS). On macOS set
`ASAN_OPTIONS=detect_leaks=0` (leak detection is unsupported there). The `soak` and `harden` recipes use
`set -o pipefail` and the makefile sets `SHELL := /bin/bash`. The makefile does not look at the operating
system: it finds `clang++` or `g++` with `which`, adds the Homebrew Boost include only if it exists (`BOOST_INC`; set it
yourself if Boost is elsewhere), and `make harden` picks the library's checking by probing which standard library the
compiler uses (libc++: its hardened mode; libstdc++: `-D_GLIBCXX_DEBUG -D_GLIBCXX_ASSERTIONS`; override with `HARDEN_DEFS=`).

---

## Test status (as of 2026-12-23)

`tests-manifest` lists each test and the exit code it must return; `make -B check-all` compares them (`make check` runs the incremental gate, which covers the same units selectively).

| Target | Expected exit | Notes |
|---|---|---|
| out, container, number, interval, expr, sql, store, re_interval, block | 0 | `store` runs sections §37–§59 (see the comments in store.h's test main); `block` is the block's own model test |
| string | 1 | Intentional stub — `exit(1)` before an unreachable second test block; assertions above it pass |

Other checks, none of them part of `make check`:

- `make soak` — random inserts, deletes (single and batch), save/reload, prefix handles and AND/OR range
  queries against a plain model, in Kleene logic; `--mixed` puts numbers and strings in one column.
  A round that makes no progress for 30 s is reported as `SOAK HANG` with its seed.
  About a quarter of the atoms are arithmetic (`col*a + b <op> k`, `col1*col2`, `col1+col2`, `col1-col2`), computed by the model itself in doubles; a query with one is compared on the rows whose
  operand columns hold plain numbers (arithmetic on other bytes is unspecified, DESIGN_NOTES §65). `--no-arith` restores the original query mix. `make soak` also runs the pinned seed 144 with the
  guard of range arithmetic on, and with it OFF (`SOAK_NO_GUARD=1`) as a control that must fail: only about one seed in 150 detects that failure, so the default 20 seeds would miss it.
  The soak also merges leaves (its own random stream; the older `what == 11` merge step was never reached) and adds lookups on the leading columns of stored rows, which are what the leaf seek answers
  (DESIGN_NOTES §66d); `tools/soak/seek_control.py`, run by `make soak`, plants a fault in the seek in a temporary copy and requires the mixed soak to fail on it.
- `make harden` — as above under ASan + UBSan with the standard library's checking (it found a comparator
  that was not a strict weak ordering, §56).
- `tools/bench/` — `bench.py` (the 200,000-row benchmark; `IMPLS=c++O2` skips the slow unoptimised build),
  `covered.cpp` (whole-leaf shortcut), `prefix.cpp` (prefix handles), `erase.cpp` (deletes),
  `prefix_audit.cpp` (what prefixes would save); the numbers are in `tools/bench/BASELINE.md`.
  Time with CPU time and paired A/B runs when the machine is busy: wall-clock was off by 2x here.
- Conformance with the specification, which lives outside the repository (`~/tmp/spec`):
  `python3 ~/tmp/spec/conformance/verify-original/run.py <repo> <outdir>`. Expected: 118 expression cases
  with 8 differing (5 are the checker being unable to print the point at infinity, 3 are the spec's wording
  for `>` and `>=` against infinity), 93 regex cases with 0, and the render-then-reparse check failing for
  all 118 (literals and columns do not keep their kind; a known gap).

The test binaries read `std::cin` only in an interactive tail; run them with `</dev/null` and they finish.

---

## File map

| File | Role | Active? |
|---|---|---|
| `qtl/store.h` | `store`, `lattice` (the map), `lval`, `route`, the coroutine search, splitting, `erase_rows`; its test main holds §37–§59 | Yes — primary work area |
| `qtl/block.h` | `block` (a leaf's rows as their encoded bytes), `row_cursor`, `block_summary` — see "Leaves are blocks" | Yes |
| `qtl/lattice.h` | `vertex` (`variant<block, vector<splits>>`), `splits`, `choose` | Yes |
| `qtl/row.h`, `qtl/path.h` | `row`, `rows`, `sample`; `path`, `segment`, `path::requirements` | Yes |
| `qtl/expr.h` | Expression parsing, building | Yes |
| `qtl/tree.h` | `tree<C>`, `operation<V>`, `lazyvec`, `enum op`, `range_form()`, `hints()`, `covered_columns()` | Yes — awkward partition (see below) |
| `qtl/operators.h` | `OP_TABLE` X-macro defining all op codes | Yes |
| `qtl/sql.h` | SQL parser and executor | Yes |
| `qtl/string.h` | lex::string, string parsing; the iterator finds element ends by scanning bytes (the `std::regex` it replaced is kept as the reference in a test) | Yes |
| `qtl/number.h` | lex::number, `sem` (sign, exponent, digits), `fits()` | Yes |
| `qtl/interval.h` | interval<T>, boundary types, kleen logic, `boundary_order` | Yes |
| `qtl/out.h` | Output formatting, `operator<<` for all types — every type should be printable for tracing; some implementations may predate fold expressions/`std::format` and could be simplified | Yes |
| `qtl/container.h` | Container types (`lex::vector`, `lex::tuple`, …) | Yes |
| `qtl/radix_map.h` | Radix map (used by store internals) | Yes |
| `qtl/std20_recursive_generator.hpp` | C++20 coroutine generator — **active implementation** | Yes |
| `re_and/re_interval.h` | The regex engine (`REGEX_MATCH_DESIGN.md`) | Yes |
| `tools/bench/`, `tools/soak/` | Benchmarks and the randomized soak (see Test status) | Yes |
| `cppcoro.ARCHIVE/` | cppcoro generator — C++17/experimental path, archived 2026-03-30 | Archived (not in active source tree) |

---

## Key types and their roles

### `lex::scalar` (store.h ~line 273)
Union-like type: number, string, or interval. The atomic value type for all rows.
`lex::number::operator double()` exists — **this causes C++20 to synthesize `<=>` via
double comparison**, which breaks `std::set<row>` when NaN is involved (partial_ordering
returns unordered). Fixed by explicit `row::operator<` (see below).

**Internal encoding**: the binary representation is designed so that `memcmp` gives
the correct ordering for both string and numeric values — a fundamental constraint
since trie path comparison is byte-level.

String encoding satisfies three constraints simultaneously: (1) **null-safe** — encoded
strings may contain null bytes, so `\0` alone cannot terminate; (2) **self-terminating**
— end-of-string is detectable without a length field; (3) **hierarchically unambiguous**
— composite and nested tuples use different terminator levels so a decoder can
distinguish end-of-string, end-of-tuple, end-of-outer-tuple, etc. without a schema.
This requires multi-byte terminators with distinct escape levels. Unusual multi-byte
boundary sequences in string values are this scheme, not artifacts.

Numeric encoding is also chosen so that values representable in small C++ types (int,
float, etc.) tend to have short representations, optimising average overhead across a
typical corpus of numeric data. Exponents up to 6144 are encoded; above that a number is the overflow
code `ff ff` (below `-6144`: `01 01`), which sorts above (below) every number. `number::sem::fits()` says
whether a value can be stored exactly; the statement parser refuses a literal that cannot (`number out of
range`). Arithmetic on numbers goes through `double` (about 16 digits, ±1e308): an exact path is a possible
option, not a priority (DESIGN_NOTES §42).

**A scalar holds the *encoded* bytes of its value**, and `lex::string(std::string_view)` makes a string that
only *views* them — it does not copy. `lex::string::_string(s)` returns the encoded bytes untouched, while
converting a `lex::string` to `std::string` *decodes* (that was a corruption bug until 8fcd6d3). Anything
read out of a block is a view into the block's buffer until it is copied (`row_cursor::own`).

**The empty value** is the empty string and, in interval arithmetic, the projective infinity (the pole:
`interval::infinity()`, flagged so a stored `''` is never read as infinity — DESIGN_NOTES §42).

### `row` (store.h ~line 274)
`std::vector<lex::scalar>`. Represents one tuple.
`row::operator<` at ~line 294 uses a lambda to force `lex::scalar::operator<` (not
spaceship-via-double). This was a hard-won fix — do NOT remove it or replace with
default `<=>`.
`row::operator==` at ~line 298 likewise explicit.
`row operator+` concatenates two rows (used for join output).

### `interval` / `basic_boundary` (interval.h)
Two design choices make interval arithmetic uniform with no special cases:

**Projective real line**: intervals live on RP¹ where ∞ is a single point, so they
can wrap around ∞. Division by an interval containing 0 always yields one wrapped
interval rather than two disjoint pieces — `1 / [-1,1]` gives `[1,-1]` (through ∞),
not `(-∞,-1] ∪ [1,+∞)`. Division is always defined, no split-result logic needed.

**±ε boundary displacements**: every boundary point is a value plus a signed
infinitesimal displacement. The `ma` field of `basic_boundary` is that sign:
`infi` (-1) means displaced toward −∞ (value − ε); `supre` (+1) means displaced
toward +∞ (value + ε). All comparisons reduce to a single strict `<` on these
displaced values — the open/closed distinction disappears entirely. Do NOT
describe `ma` in terms of open/closed: whether a displacement is "open" or
"closed" depends on lower-vs-upper context, and the design avoids needing to
know that context.

Two forms of `basic_boundary` exist:
- `lex::basic_boundary` — string-encoded, for persistence and lexicographic comparison
- `qtl::basic_boundary` — in-memory `pair<S,L>`, for computation

### `kleen` three-valued logic (store.h / interval.h)
Two distinct uses of kleen should not be conflated:

**`kleen` as a C++ class**: `kleen::T` (true), `kleen::F` (false), `kleen::U`
(unknown/maybe). A concrete C++ type returned by `admits()` and `satisfies()` during
lattice traversal — the pruning decision type.

**Kleen logic as the conceptual behaviour of `expr` evaluation**: when an expression is
evaluated against an interval of data values, the result behaves according to
Kleene's three-valued logic. The actual C++ return type of an expr evaluation may be
an interval (or other type) that is *interpreted* as T/F/U — this is distinct from
returning the `kleen` C++ class directly.

**Kleen values (conceptually) are degenerate intervals** — the same `&` (intersection)
and `|` (union) operators used for intervals work uniformly on kleen, because:
- `F` = empty interval ∅ — `F & x = F`, `F | x = x`
- `T` = universal interval — `T & x = x`, `T | x = T`
- `U` = any non-empty, non-universal interval

This means the query algebra (intersect intervals, compare, and/or the results) is
uniform across scalars, intervals, and kleen values. The type determines the
representation; the algebra is the same.

**Caution**: different intervals that both map to `U` can intersect to `F` (empty
intersection) or union to `T` (covering the whole domain). The query evaluation order
(intersect/union intervals → compare → and/or kleen results) prevents this from being
a problem in normal use. There is no type barrier enforcing this order; it is a
convention the programmer must respect.

**Lattice pruning**: evaluating a predicate against the interval of values at a trie
node yields a `kleen` C++ value — `T` (include entire subtree), `F` (prune), or `U`
(recurse). `path::requirements::admits()` is this evaluation.

**Design note — `<=>` on intervals (not yet implemented)**: neither a C++ `operator<=>`
nor an OP_TABLE `<=>` entry exists in this codebase. A `partial_ordering` class is
defined in `interval.h` only under `#ifdef TEST` — the design was developed and
prototyped but not pushed to working code. When completed, the natural return type
would be `interval<sign>` where `sign ∈ {-1, 0, 1}`, not a kleen triple or
`std::partial_ordering`. `sgn(a - b)` would map a numeric difference interval to an
interval on the 3-point ordered set `{-1, 0, 1}`, and because intervals live on RP¹,
wrapping is possible:
- Non-wrapping difference → conventional interval on `{-1, 0, 1}`, e.g. `[-1, 0]`
- Wrapping difference (large positive OR large negative, never zero) → wrapping interval
  `[1, -1]` on `{-1, 0, 1}`, the only case that gives "not equal but sign unknown"

All 7 non-empty subsets of `{-1, 0, 1}` would be reachable (6 conventional + 1 wrapping);
the empty subset is the only impossible result. The `&` and `|` operators on `interval<sign>`
would be intersection and union of possible-ordering sets — the same algebra as everywhere
else. Individual relational operators (`<`, `=`, `>`) would extract whether a specific
sign value lies in the result interval, returning kleen.

**Kleen is `interval<data_value>`, not `interval<bool>`**: it is tempting to model kleen
as an interval on the two-point truth domain `{0=F, 1=T}`, but this breaks the algebra.
If `T = {1}` and `U = {0,1}`, then `T ∩ U = {1} = T`, but kleen requires `T & U = U`.
The correct model is that kleen values arise from evaluating a predicate against an
interval of *data values*: `T` = all data values satisfy, `F` = none satisfy, `U` = some
do and some don't. The `&` and `|` for kleen are inherited from AND/OR of predicates over
the data domain, not from interval operations on a boolean domain.

**The interval size tension**: a larger interval simultaneously means two opposite things
depending on context:
- *Value interval* (trie node): wider = more uncertainty about the actual data value.
  Universal interval = completely unknown value.
- *Satisfaction interval* (kleen/predicate): larger set of satisfying values = closer to
  `T`. Universal = predicate is always true.

These run in opposite directions. A narrow value interval (more known about the data)
lets predicates resolve to `T` or `F`; a wide value interval drives results toward `U`.
The sharpest illustration: `x == x` has a universal solution set (`T` — always true,
useless as a filter) while `x` itself is completely unconstrained. Maximum truth,
maximum uncertainty about the actual value. Conversely, a useful filter (`x == 5`) has
a small solution set — "mostly false" for arbitrary `x` — but when it fires, it tells
you exactly what `x` is.

**`kleen` ↔ `interval` bidirectional conversion** (`interval.h` lines 419–442):
`basic_interval` has implicit two-way conversion with the `kleen` enum:

- `basic_interval(const kleen &k)` — promotes kleen to interval:
  `kleen::F` → point interval at 0; `kleen::U` → null interval; `kleen::T` → universal
  (default state, l == u == ∞ pole)
- `operator kleen()` — demotes interval to kleen:
  `l() != u()` (non-point) → `U`; `l() == u()` and `l().is_pole()` (point at ∞) → `T`;
  `l() == u()` not a pole (degenerate point) → `F`

This makes `kleen` and `interval` interchangeable wherever the compiler permits implicit
conversion. The comparison operators on `basic_interval` (`<`, `==`, `<=`, etc.,
`interval.h` lines 517–558) return `kleen` (enum) directly using endpoint comparisons,
not subtraction. When used inside `eval()` dispatch — where the return type is
`operand_t = interval` — the `kleen` result implicitly promotes back to `interval` via
the constructor above.

**Three evaluation phases** (parse → eval → pruning):

1. **Parse** (`expr.h`): builds the expression AST. Chained comparisons like
   `a < x < b` are folded to an `interval` node at parse time by `make_cmp_interval`.
2. **Eval** (`tree.h`, op dispatch via `OP_TABLE`): each node returns `operand_t =
   interval`. Comparison nodes (`Xin2` macro, tree.h line 455) compute
   `interval op interval → kleen`, then the `kleen` implicitly converts back to
   `interval` for the `operand_t` return. Arithmetic and logical nodes operate on
   intervals directly.
3. **Pruning** (`store.h`): `optexpr::admits(v)` (tree.h line 954) calls
   `eval({}, v)` returning `interval`, then the return converts to `kleen` via
   `operator kleen()`. `pathspec::satisfies(r)` (store.h lines 607, 3121) calls
   `admits()` and combines results. Tree iterators skip nodes where
   `satisfies() == kleen::F`.

### `path` (store.h ~line 564)
`vector<interval<lex::scalar>>` — position in the lattice. Each element is a
coordinate range in one dimension.

**Column elision** (`NOELIDECOLUMN`, store.h line 355): as the trie deepens, some
dimensions become "point" intervals — a single determined value encoded in the path
itself. Rows stored at such a node need not repeat that column value; it is already
known from the path. Four operators implement this compress/expand system:

- `row + path` — expand: reconstruct full row by inserting point values from the path
  into an elided row (non-point positions are filled from the elided row in order)
- `row % path` — compress: produce an elided row by dropping point-interval columns
- `int + path` — physical index: map logical column index (counting non-point columns)
  to its physical position in the full path
- `int % path` — elided index: given a physical position, return its index in the
  elided row (subtracting the count of point intervals before it)

At split time (store.h lines 2578–2586), when a new boundary makes a column into a
point, the elision code erases that column from all stored rows at the node being split.

**Current status: disabled.** `#define NOELIDECOLUMN` (top of path.h; until 2026-12-20 it was in store.h after the
include of path.h, so path.h still elided columns and queries read shifted columns — store.h §49) makes all four
operators identities (return their input unchanged) and skips the split-time erasure.
The code is structurally complete. No reason for disabling is recorded in comments.
Enabling would reduce storage at deep trie nodes but would need careful testing against
the dedup and lattice-sharing machinery.

### `path::requirements` (store.h ~line 771)
`tuple<row prefix, optexpr expr>`. The active filter on a query.
`path::requirements::admits(path)` — checks if a path can satisfy the requirements
(interval-based pruning before full row evaluation).
`(path, row).satisfies(requirements)` — full predicate check.

### `lattice` (store.h ~line 1480)
A DAG (directed acyclic graph), not just a trie. Maps `path → shared_ptr<vertex>`.
`vertex` is `std::variant<block, std::vector<splits>>`: a leaf holding a `block`, or an internal node
(`splits`). Rows are stored at leaves; internal nodes partition the space by dimension. `v->leaf()` is the
block (what the engine reads); `v->log()` is an expanded copy as `rows` (tests, printing).
Which leaf a row belongs to is decided in one place, `store::route(lattice, row)`: insert, delete and
`split_leaf` all use it (`below()` is the rule: a row too short for the column, or under the boundary, goes
to the lower child). It creates nothing; inserting creates the leaf.

**Multiple paths to the same node are intentional**: different query paths through the
lattice can converge on the same `vertex` object (sharing is enabled by `shared_ptr`).
This is the mechanism for query-pattern optimisation — common substructure is shared
across paths, amortising traversal cost. The name `lattice` reflects this: it is
mathematically a lattice/DAG, not a tree. The dynamic rebalancing optimisation
(see planned features) would allocate and merge shared nodes based on observed queries.

**`dedup_search` is a direct consequence**: since the same leaf is reachable via
multiple paths, traversal can yield the same row more than once. Deduplication is
required for correctness, not just performance.

**`confluence` map** (store.h ~line 1280): tracks paths where multiple traversal routes
converge on the same splits structure. `^=` is a consensus operator — keep a splits
entry only if every traversal agrees on it, clear it otherwise. Intended for the
adaptive-splitting scheme (database cracking): a path is a good split candidate only
if all traversals consistently see the same structure there. Currently only appears in
TRACE/debug output; never influences control flow. The adaptive splitting that would
use it is not yet complete (see `split()` / `choosesplit()`).

### `radix_map` (radix_map.h)
Persistent radix tree used by store internals. File-mapped; supports `open`/`create`
with a `multiuser` flag (`bit_mask(6)`) and `have_lock` flag (`bit_mask(7)`) for
future thread safety.

**Design intent (confirmed by author)**: designed for single-user speed — a priority
when the code was written. `dtree`/`store` shares this priority, to a greater degree.
Concurrent access was not architecturally excluded: the `multiuser` flag and a TODO
"Make multithreaded using hazard pointers" show it was anticipated as a future project.
There is no reason to gratuitously discard concurrent access support if it is added.

### `store` (store.h ~line 3243 area)
Owns the `lattice`. The user-facing database object.
SQL operations (`INSERT`, `SELECT`, etc.) go through `sql.h` which calls `store` methods.
Tables are row-prefix namespaced: a row in table "T1" is stored as
`{"T1", col1, col2, ...}` — the table name is literally the first column value.

### `model` (store.h — near `store`)
A deliberately simple unindexed database used for **model-based testing**. Stores rows
in a plain container; answers queries via full linear search with no trie or index
pruning. Correct by construction (too simple to have index bugs). Used to validate
`store` by running the same queries against both and checking agreement. The name is the
conventional term: a reference implementation that defines correct external behaviour.

### `lval` — the handle

`store::lval` holds a `path::requirements predicate` (a row prefix plus an optional expression).
`operator[](const expr&)` returns a new handle with that predicate ANDed in (a second filter narrows the
first); `operator[](row)` applies a prefix; `begin()` drives `dedup_search`. `h = row` inserts through
`route()`; `h = nullptr` deletes the rows equal to the prefix. `store::erase_rows(rows)` deletes many rows in
one pass per leaf (deleting one at a time rewrote a leaf per row and was quadratic; SQL `DELETE` uses it).

**The old iterator engine** (`lattice::iterator`, `kve`, `kv`, `section`, `stack`, `split(ki)`, the
non-coroutine `lval`) is fenced behind `#ifdef DTREE_LEGACY_ITERATOR`. It compiled until leaves became
blocks (it takes pointers into a leaf's `rows`) and is **not maintained**; nothing outside the fence uses
it. Delete it when nothing needs it for reference (phase 5 of `PREFIX_COMPRESSION_PLAN.md`).
`co_lval` (member functions `co_search_vertex` / `co_search_leaf`) is also superseded.

### `search_vertex` / `search_leaf` / `dedup_search` (store.h, grep for signatures)

`dedup_search(lattice, path, expr, prefix)` is the outermost entry point (it takes `path`/`optexpr` by
value — C2a). It ANDs `column i == prefix[i]` into the expression the traversal uses, so a prefix handle
prunes and splits on its prefix columns (before 2026-12-23 the prefix was only a filter on yielded rows,
and every prefix query read the whole store); the filter stays as a check. It drops duplicates through an
`unordered_set` of the rows' canonical encoded bytes (F11; memory is O(distinct results); canonical-path
traversal, DESIGN_NOTES §31, remains the designed replacement). Duplicates exist because the lattice can
reach the same row by more than one path.

`search_vertex(lattice, path, expr, range_form)` walks the lattice. `re = e.range_form()` replaces every part
that must not be judged over a range by unknown (only comparisons and MATCH may reject a range; `&&`, `||`
and `~` pass verdicts through; arithmetic and functions are opaque as verdicts, but `+ - *` over columns and constants are allowed as OPERANDS of a comparison: DESIGN_NOTES section 65), and a child is skipped when
`re.admits(child path)` is F. At a leaf it computes a verdict over the leaf's path *narrowed by the values
the leaf holds* (`narrowed_by_data`, using the block's per-column ranges):
- **F** — the leaf cannot contain a match: it is not read (`leaves_skipped`).
- **T** and the predicate is of a kind `optree::covered_columns()` trusts and no row is too short for a
  column it reads (`block::min_columns()`) — the leaf's rows are returned without evaluating each
  (`leaves_accepted`; store.h §54, §59). A short row gives U however the ranges look, which is why the
  length check is needed.
- otherwise `search_leaf` reads it.
`use_leaf_ranges` and `whole_leaf_shortcut` switch these off for tests and timing.

`search_leaf(lattice, path, expr)` evaluates each row, yields those that satisfy `e`, accumulates the
`sample<row>` of rows that passed and failed, and then calls `split_leaf` (adaptive splitting, DESIGN_NOTES
§14c — queries teach the store where to split). **It borrows the leaf's block**: it iterates a view of the
bytes, copies nothing, and checks `block::generation()` after every row it hands out, throwing
`std::runtime_error` if the store was modified while the query was reading it. Do not insert or delete
inside a loop over a query's results; collect first (as SQL `DELETE` does).
A point bound on column 0, narrowed further by bounds on columns 1, 2, ... while the earlier ones are points (the sorted part is ordered by the whole row; `block::lower_in/upper_in`), that leaves at most `leaf_seek_max_run` (256) rows is SOUGHT (`use_leaf_seek`): binary search in the sorted part, the unsorted tail read whole, and no failures sampled, so a
lookup by id does not split the leaf at the id (ascending ids used to build a chain one vertex per lookup). Ranges and wide points are read whole because their failures teach the splits (§54, §55): DESIGN_NOTES §66; the unsorted tail of a sought leaf is filtered by the column bytes before any row is expanded (`use_tail_prefilter`, §66f).

`split_leaf` is *choose, then apply*: `for_each_split_candidate` / `choose_split` pick a column and boundary
from the query's hints and the samples (nothing is changed); `split_at_path(lattice, path, column,
boundary)` and `split_at(lattice, row, column, boundary)` apply one to the leaf at a path or holding a row,
and do nothing (returning false) if the boundary is outside the leaf's range, leaves a side empty, or there
is no leaf. A boundary outside the range used to make one child's path equal its parent's: the parent became
an interior vertex listing itself as a child and the next search recursed until the stack ended (§52).
`store::split_on_read = false` makes a search change nothing and report the split it would have made to
`store::learned_split(row, column, boundary)` (a reader of a mapped file cannot write; it records).

Coroutine parameters: `path` is taken BY VALUE — params bound to caller temporaries dangle (C2a); see the
comment at the signatures before changing any of these. `co_yield nested_gen` is the idiom in use.

---

## Leaves are blocks (`qtl/block.h`)

A **block** is one leaf's rows as their serialised bytes: a plain `std::string` of exactly what
`rows::lex_t` holds for those rows, so a saved leaf is the block's bytes unchanged and databases written
before blocks existed still load (the file format did not change). Alongside the bytes: `offsets_` (where each
row starts), a row count, a `block_summary`, a generation counter. No `shared_ptr`, no `virtual`, no pointer
into itself (a `static_assert` checks the vtable); memory comes from `operator new`.

- **Reads write nothing.** Every const member only reads: the count and the summary are kept up to date by
  insert, erase and split and computed once when a leaf is adopted from a file. Iteration works over a view of
  the bytes (`lex::string(string_view)` only *views* — a scalar read out must be copied before it outlives the
  block: `row_cursor::expand()` does it).
- **`block_summary`**: row count, the fewest columns in any row, and per column the smallest and largest
  encoded value among the rows that have it. A too-wide stale range only prunes less; a too-narrow one is
  unsound (the tests fail if it is). This is the hook for `SUM`/`AVG`/`VARIANCE` (comments mark it).
- **Encoding**: insert writes each column's bytes and its terminator straight into the buffer, then the row's
  terminator; the block test checks the bytes against `lex::vector`'s own. Split copies each row's framed
  bytes; erase compares bytes and compacts in place; `erase_rows` removes many rows in one pass.
- **Order**: the first `sorted_rows()` rows are sorted (column by column on the encoded bytes, a row that
  begins a longer one first), the rest is a tail in arrival order. `lower(key)` / `upper(key)` binary-search
  column 0 of the sorted part; `row_at(i)`, `column(i, c)`, `cursor_at(i)` give random access; `merge()` sorts
  the tail into the sorted part and `insert` calls it when the tail passes a sixteenth of the sorted part (a quarter until 2026-12-29, DESIGN_NOTES section 66c)
  (`block::auto_merge`). The order is not saved; a loaded leaf starts with everything in the tail.
- **No column prefixes.** Prefix compression was measured and not done: prefixes from a leaf's range would save
  0.7% of value bytes (`PREFIX_COMPRESSION_PLAN.md`, `tools/bench/BASELINE.md`).

## The `store::lval::begin()` lifetime trap

**Critical**: `store::lval::iterator::begin()` at ~line 2999 creates a new
`iterator(B, *(B->l), {}, B->predicate.expr())`. The `B` pointer is `const lval*`.
`path::requirements::expr() const` returns **by value** (a temporary `optexpr`).
The non-const overload returns by reference.

If this is ever changed back to `iterator(...).begin()` (double-construction),
the coroutine will hold a dangling reference to the temporary `optexpr`. This causes
silent wrong results (predicate evaluates garbage) rather than a crash.
**The fix is the single-construction form at line 3002: `auto i = iterator(B, ...); return i;`**

---

## `recursive_generator` — history and current state

### cppcoro version (`cppcoro/recursive_generator.hpp`)
Original implementation using `std::experimental::coroutine`. C++17/Clang path.
Still present. Has unconditional `std::cerr` debug traces left in (lines 142, 155, 244,
300, 307, 317) — these fire on every query if this version is used. The C++20 build
does NOT use this file.

### std20 version (`qtl/std20_recursive_generator.hpp`)
**Active for C++20 builds.** Full rewrite (2026-03-28) using cppcoro's
`m_root/m_parentOrLeaf` chain design ported to `<coroutine>`.

Key design: `promise_type` has two pointers:
- `m_root`: always points to the root promise of the generator chain
- `m_parentOrLeaf`: for root = current leaf; for non-root = parent

`yield_value(recursive_generator&)` immediately resumes the child generator
(sets up chain, calls `child.resume()`). This is the key correctness property —
the child starts while the parent's stack frame (and temporaries) are still alive.

`pull()` on root: resumes the leaf, then walks up the chain while leaves are done.
`begin()` calls `pull()` first — so the iterator always starts at the first value.

**Old broken design** preserved as `.OLD` file. Three bugs it had:
1. `begin()` returned `{}` as first value when first yield was a nested generator
2. Parent handle lost when child exhausted (only first child of multi-child node visited)
3. `advance()` crashed when called on a done coroutine handle

---

## `tree.h` / `expr.h` architecture — the awkward partition

`tree.h` contains THREE things that shouldn't all be together:
1. `lazyvec<A,V,P>` (~line 22): lazy iterator adapter; used by `tree::recurse`.
   Predates `std::ranges`. Has two function slots: `p` (per-element transform, analogous
   to `views::transform`) and `f` (whole-vector reduce, no direct `std::ranges`
   equivalent). If ever modernised, preserve the `f` slot — it is not covered by
   `views::transform` alone.
2. `tree<C>` (~line 106): generic tree node that **inherits from C** (not wraps).
   `tree<C>` IS a `C` plus `std::vector<tree<C>> branches`.
   `recurse(member_fn_ptr, args...)` is a bottom-up tree fold (catamorphism) —
   evaluates all branches, passes results to the node's function.
3. `operation<V, V1>` (~line 195): domain-specific expression payload.
   Contains `enum op o`, `optional<V> cachevalue`, `optional<string> identifier`,
   `optional<symbol_table> sym`, `struct methods` (function pointers for eval/stringify),
   and presumably a static `optable` array indexed by `op`.

`enum class op` is defined in `tree.h` by expanding `OP_TABLE` from `operators.h`.
This makes `tree.h` domain-specific despite `tree<C>` being generic.

The `expr` type alias is defined in **`store.h`**, not `expr.h`:
```cpp
using expr = tree<operation<interval<lex::scalar,void>, intvec<lex::scalar>>>;
using optexpr = optional<expr>;
```
Anything that needs `expr` must include `store.h`, dragging in the entire store.

`cachevalue` in `operation`: for `lit` nodes this IS the value (not a cache).
For computed operations the cache update is commented out. The field name is misleading.

There is a dead alternate `OP_TABLE` definition in `operators.h` inside `#else` (uses
short names: `eq`, `ne`, `lt` etc.). Preserved history — ignore it.

---

## `operators.h` — X-macro pattern

```cpp
#define OP_TABLE \
X(lit,0,,lit,lit) \
X(name,0,,name,lit) \
...
```
Column format: `X(name, arity, operator_symbol, fixity, precedence_after, range_capability)`.
The last column (`prunes` / `transparent` / `opaque`, explained in `operators.h`) says
what may be concluded about a range of rows. Use `opaque` unless store.h §45 shows
otherwise. (Added 2026-12-13.)
Used to generate both `enum class op { lit, name, column, ... }` and the `optable`
dispatch array entries. Adding a new operation requires adding one `X(...)` line here.

**OP_TABLE and the parser are loosely coupled — a maintenance trap**: adding an entry
to OP_TABLE does NOT automatically make the parser recognise the operator. The parser
in `expr.h` is a hand-written Boost Spirit grammar where precedence is encoded entirely
in the nesting structure of named rules (`or_rule` → `and_rule` → `not_rule` →
`cmp_rule` → `sum_rule` → `product_rule` → `pre_rule` → `atom_rule`). Each rule calls
only the next-lower level as its operand, enforcing precedence by grammar structure.

The `precedence_after` field (5th column) is **not used by the parser** — it is used
only by the pretty-printer (`par()` in `tree.h`) to decide where to emit parentheses
when stringifying an expression tree.

`pow` (`^`) is the existing example of this gap: it is in OP_TABLE but has no
corresponding parse rule in `expr.h` and cannot be entered by the user.

**`x::x` interval syntax**: the `interval` op uses operator symbol `<= x::x <`, producing
the expression syntax `lo <= x::x < hi`. The `x::x` token is borrowed from mathematical
set-builder notation where `:` means "such that": `{x : lo ≤ x < hi}`. C++'s `::` was
chosen for visual resemblance to that colon — it is not scope resolution in this context.
The syntax was chosen because `[lo,hi)` and `(lo,hi]` do not parse in C++ at all, and
`(lo,hi)` has different meaning depending on context.

---

## SQL layer (`sql.h`)

Statements: `SELECT cols FROM T [WHERE …]`, `INSERT INTO T VALUES …`, `DELETE FROM T [WHERE …]`, `CREATE`,
`USING NAMESPACE`, `SET`/`ALIAS colname = expr`. Keywords and `and`/`or`/`not` are accepted in either case.
Tables are row-prefixed: `INSERT INTO T1 VALUES (a, b)` stores row `{"T1", a, b}`, and
`SELECT … FROM T1 WHERE …` queries `store[{"T1"}][predicate]` (so it uses the prefix pushdown above).

- Names resolve in the table's namespace, then the global one; variables are literals.
- `DELETE` removes exactly what a `SELECT` with the same `WHERE` returns (a row whose condition is unknown
  stays), in one batch (`store::erase_rows`).
- `INSERT` stores single values: a range is refused (`error: a range cannot be stored`); `1/0` is the point at
  infinity, which is the empty value, so it stores an empty value (like `''`).
- Numeric literals are recognised as text (`e_num` in expr.h; digits, point, exponent) and converted by
  `number::sem`, so `1E1000` parses; one the number type cannot hold exactly prints `number out of range` and
  the statement fails (`1E7000`, `1E-7000`). A bare `inf` is a name, not a number.
- `SET colname = expr` / `ALIAS` define computed column aliases that map SQL column names to `_col` literals.

`JOIN` and `LEFT JOIN` of two tables exist (sql.h `select_join_clause`; plan and measurements in `JOINS_DESIGN.md`). No UPDATE, ORDER BY, LIMIT or aggregates yet.

---

## `TRACE` / `NOTRACE` macro semantics

```cpp
TRACE(x)    // expands x only when TRACE/debug mode is on
NOTRACE(x)  // never expands — always a no-op
```
`NOTRACE` is a per-statement "off switch" for individual trace calls. Change
`TRACE(x)` to `NOTRACE(x)` to silence one noisy output without deleting it;
change it back to re-enable. Both are grep-findable, giving fine-grained control
on top of the global trace flag.

Separately: `cppcoro/recursive_generator.hpp` has bare `std::cerr` calls (lines 142,
155, 244, 300, 307, 317) that are not wrapped in any macro — these are unconditional
and fire whenever that code path runs.

---

## Design documents (in project root)

| File | Contents |
|---|---|
| `DESIGN_NOTES.md` | Design rationale by topic; §14c adaptive splitting, §14d aggregate caching, §42 blocks and the current engine |
| `PHASE2_PLAN.md` | The Phase 2 plan and its findings (C2c pruning soundness, with the cause found 2026-12-21) |
| `PREFIX_COMPRESSION_PLAN.md` | The block/prefix plan, what was built (phases 0–2) and why phase 4 was not |
| `REGEX_MATCH_DESIGN.md` | The regex engine |
| `tools/bench/BASELINE.md` | Measurements, with what each number does and does not cover |
| `JOINS_DESIGN.md` | Joins: what is built (hash on a bare equality, substitution into a query on b for other conditions, LEFT JOIN), the measurements, the older pipe-stage plan, open questions |
| `ARCH_RECOMMENDATIONS.md` | Prioritised refactoring recommendations with rationale |
| `CONCEPTS.md` | Higher-level architectural overview (maintained by user) |

---

## Planned but unimplemented features (relevant to near-term work)

- **Row slice/project expressions**: `slice(row, col_list)` for projecting subsets of
  columns. Needed for join transforms. Partially planned.
- **Tuple/pack expression**: packing multiple scalars into one synthetic `lex::scalar`.
  Needed for multi-column join keys and GROUP BY.
- **Regex match/substitute predicates**: pattern matching in `expr` tree.
- **Non-leftmost trie traversal**: trie currently defaults to leftmost-first; traversal
  from arbitrary column is noted as possible but details not confirmed in code.
- **Joins**: see `JOINS_DESIGN.md`. Two-table inner and LEFT JOIN are implemented.
  **Key design insight**: join *logic* requires no new machinery. An interval expression
  `lo <= x::x < hi` with non-constant `lo`/`hi` (e.g., column references from a second
  store) evaluates to `U` at interior trie nodes (bounds unresolved) and to `T`/`F` at
  leaves where the column values are concrete. The existing kleen evaluation and lattice
  traversal already handle this correctly — the traversal descends into all `U` nodes and
  prunes `F` nodes, which is exactly the join-filter behaviour. The implementation work
  is therefore the co-traversal mechanics (how two stores' tries are stepped together)
  and the slice/pack expressions for projecting join keys — not new predicate logic.
- **Dynamic trie rebalancing based on query workload**: as queries accumulate, the trie
  could track which dimensions appear most frequently in predicates and reorganize nodes
  to put high-selectivity dimensions closer to the root, making common queries prune
  more aggressively. Harder than aggregate caching — requires workload statistics per
  node, a restructuring algorithm that preserves data integrity, and a policy for when
  rebalancing is worth the cost. Conceptually related to splay trees and adaptive radix
  trees. Not implemented.
- **Aggregate queries + node-level caching**: SUM, COUNT, AVG, VARIANCE are not yet
  implemented (no statement syntax either). The pieces under them exist: a leaf that a query covers entirely
  is returned whole (`covered_leaf`), `block_summary` holds the row count and the per-column ranges and has
  marked hooks for sum/mean/M2, and `combine()` merges two summaries. Open: how empty values and short rows
  count (decided: a stored `''` counts iff it matches), strings in MIN/MAX, the result over no rows, syntax.
  A further optimisation is possible: once a trie node
  is known to be fully included in a query's range, aggregate quantities for its entire
  subtree can be computed once and cached in the node. Caches would be updated (or
  invalidated) incrementally on insert/delete. The numerical stability of incremental
  mean/variance updates was researched but references not recorded — likely Welford's
  online algorithm (1962) for running variance, and Chan et al. (1979) for combining
  aggregates across subtrees (needed for merge after split). Decremental updates (on
  delete) are harder than incremental ones.
- **Prefix-compressed storage**: measured and not done. Prefixes from a leaf's path range would save 0.7% of
  value bytes (0.4% of the file; the plan's gate is 5%); prefixes from the rows themselves would save about
  18% of value bytes on the benchmark data but need repacking on insert and a format version
  (`PREFIX_COMPRESSION_PLAN.md`, `tools/bench/BASELINE.md`).
- **Using the sorted part in the engine**: `block::lower/upper` exist but search does not call them yet; equality
  and range predicates on column 0 could binary-search a leaf's sorted part.
- **Exact arithmetic**: arithmetic uses `double`; a 34-digit decimal path (cpp_dec_float) for operands past 15
  digits or ±1e300 is a possible option. Lower priority than errors, speed and size.
