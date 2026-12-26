# Plan: Join Implementation for qtl store

## UPDATE 2026-12-24 — plan on top of blocks (supersedes the pipe/fork plan below; kept for reference)

Status: proposal by Claude, not yet decided by the owner. Nothing is implemented. Written after the block
rework (leaves are `block`s; prefix handles are pushed into the traversal; per-leaf column ranges and the
whole-leaf shortcut exist). The old plan below predates all of that.

### What changed
- A table is a first-column prefix (DESIGN_NOTES §8): rows are `{"customers", name, age}`. Column 0 is the
  table name, so a leaf's sorted part orders rows by table, then by the first data column, and so on.
  `block::lower/upper` search column 0 only (the table name); they are not a probe on a join key.
- A prefix query `(T2, key)` IS an index probe: the handle becomes `column i == prefix[i]` in the traversal
  and prunes whole leaves by their column ranges (measured 13-67x faster than before; `tools/bench/prefix.cpp`).
- DESIGN_NOTES §37 showed a cross-column predicate (`column(0) == column(2)`) prunes a stored cross product
  to about |T1| work. That needs the cross product stored, which is not a join of two stored tables.

### Recommended approach: nested-loop join with an index probe, in process
1. Parse `FROM t1 JOIN t2 ON t1.a = t2.b [AND ...]` into: left query (t1 with its own WHERE conjuncts),
   and for each left row a right query `t2 WHERE b = <left value> AND <t2's own conjuncts>`.
2. Conjuncts that mention only one table are pushed to that table's query. Conjuncts that mention both are
   evaluated on the concatenated row `left + right` (`row::operator+` already exists) after the probe.
3. The probe is a prefix handle when b is the leading data column of t2; otherwise it is an ordinary
   equality predicate and leaf ranges prune what they can. (Whether traversal can enter from a later
   column cheaply is unverified: CODEBASE_GUIDE only says the path can be traversed from any column.)
4. Order of tables: probe the table with the better key. A planner rule can start with "left of JOIN is the
   outer loop"; choosing by estimated size needs per-leaf counts (`block_summary.count`) and is a later step.
5. LEFT JOIN: if the probe returns nothing, emit `left + NULLs`. Needs a NULL decision (below).
6. Do not modify the store while the loops run: a query borrows leaf bytes and throws if the store changes.
   Both loops only read, so this holds; collect results before any DELETE.

Why not the pipe/fork plan: its costs (row serialisation, expression serialisation, a sort process) buy
parallelism, but the in-process probe already skips whole leaves and needs none of them. The pipe plan stays
available later for joins with no usable key (hash or sort-merge on large inputs).

### Measured (2026-12-24), first implementation: `SELECT ... FROM a JOIN b ON cond [WHERE cond]` in sql.h
- The recommended store probe (a query on b per row of a) was built first and measured: 200 x 100,000 rows,
  11.6 s against 11.7 s for scanning b each time. A freshly loaded table is one big leaf not split on the key,
  so every probe read it whole; adaptive splitting cannot keep up with 20,000 distinct keys in 200 queries.
  The index-probe idea needs leaves already split on the key (a table that has been queried on it before, or
  a sorted/clustered load); it does not hold in general. Do not rely on it.
- Replaced by a hash of b's key column built in one pass (equal stored values have equal bytes; the whole
  condition is still checked on every pair): 0.14 s for the same join, 85x faster, identical output
  (`tools/bench/join.cpp`; 5,000 x 200,000 rows in 0.36 s). It holds b's rows in memory.
- What it covers: inner join; ON/WHERE any expression of the two tables' qualified names; the hash path is used
  when ON is exactly `a.x == b.y` (either order), else a nested loop. Rows of a are collected first, so
  nothing modifies the store during the loops. A missing column is unknown, so the pair is not returned.
- LEFT JOIN (added the same day): a row of a with no match is kept once, with b's columns missing, so they are
  unknown (printed NULL). ON decides the match; WHERE is applied afterwards, so it removes NULL rows unless it
  holds for them (as in SQL). `ISNULL(x)` (T when x is unknown) finds the unmatched rows. No NULL value is
  stored: a NULL in the middle of a row would need the reversible-transform design discussed with the owner
  (order-preserving `enc`, a code outside the data, `DEC` returning the null interval).
- What it does not: RIGHT/FULL JOIN, more than two tables, table aliases, unqualified names for b's columns,
  hashing when ON is a conjunction with other terms (those take the nested loop, correct but O(|a||b|)).
  Select-list evaluation pads a short row of a with the empty value (the condition treats it as unknown).
- Unevaluated: the two-table predicates with infinity and with strings against numbers beyond the tests in
  sql.h (join cases, equal spellings 1 / 1.0 / 1e0 / 0.2e1, strings, the empty value, a short row).

### Second step (2026-12-24, branch `generalize`): any ON, by substitution
- When ON is not a bare `a.x == b.y` (a band, a function of either side's columns, several terms), and b has at
  least `join_substitute_min_rows` (2000) rows, each row of a is put into the condition as constants, b's columns
  are renumbered from 0, and the result is an ordinary query on b. The whole condition is still checked on every
  pair, so the query only has to return a superset. Controls: wrong renumbering, wrong source column for a's value.
- It needs b's leaves split on the columns the condition reads. Adaptive splitting is far too slow for this (a few
  cuts per query: 300 x 50,000 took 34 s against 54 s for the scan, and at 1,000 x 1,000 it was slower than the scan,
  5.6 s against 3.6 s). So before the outer loop b is cut at about N/32 evenly spaced values of each such column,
  median first (`store::split_at`, N log B row copies). Then: band join 300 x 50,000: 0.84 s against 58.4 s for the scan;
  `FLOOR(b.k) == a.k`: 0.82 s against 40.6 s; identical answers. Band 5,000 x 200,000: 5.7 s. Below 2,000 rows the scan.
- Pruning through `FLOOR`/`CEIL`/`TRUNC`/`ROUND` is what lets a function of b's column prune (DESIGN_NOTES section 43).
- Also added: the hash is used on one equality term of a conjunction in ON (the rest is checked per pair);
  `RIGHT JOIN` (the two tables exchanged, LEFT JOIN; `SELECT *` still prints the tables as written, and a row with no
  match prints only its own table's columns); `STRING_TO_NUMBER(s)` (a plain decimal number, else unknown).
  FULL JOIN (added with the wide rows, which can hold unknown columns anywhere): the LEFT JOIN rows plus each row of the
  new table that no wide row matched, with the earlier columns unknown; `OUTER` and `INNER` are accepted and ignored.
  Works in chains.
- Table aliases (`FROM j1 x JOIN j1 y ON x.k == y.k`: a self join) and chains of any number of tables
  (`a JOIN b ON .. LEFT JOIN c ON ..`, left to right). The executor now works on "wide rows": the columns of the
  tables so far as intervals (a point, or the null interval where a column is missing), table by table at offsets;
  so an unmatched LEFT JOIN row carries unknown columns through later joins. RIGHT JOIN stays two tables only.
  Models for three tables in all three modes; controls: names of the third table shifted wrongly, LEFT only on the
  first join, WHERE dropped. Cost of the wide rows: the plain hash join 200 x 100,000 went from 0.14 s to 0.30 s
  (the other measurements are unchanged, identical answers).
- RIGHT JOIN in a chain (2026-12-25): with wide rows a RIGHT JOIN needs no exchange of tables. It keeps the rows of its table that
  no wide row matched, with every earlier column unknown, and drops the earlier rows that matched nothing; FULL is both, LEFT keeps
  the earlier unmatched rows only. All four types run left to right as written, so `SELECT *` prints the tables as written without
  special handling. Tested: every pair of types on the two joins of a chain of three (16), two shapes of ON (one reads the first
  table from the third join, so a missing first row makes it unknown), three execution modes, against a nested-loop model;
  controls (RIGHT also keeps unmatched left rows; RIGHT forgets the unmatched right rows) fail.
- Order of the rows in the answer is not promised (the hash path returns b's rows in store order; the others in query order).

### Later, if needed
- Sort-merge join for equi-joins with no useful index: both inputs are produced in trie order, which is
  not key order unless the key is the leading data column; otherwise a sort is needed. Use the old
  Stage 4 algorithm unchanged.
- Hash join for large unsorted inputs. Needs a hash of encoded scalar bytes (equal values encode equally).
- Whole-leaf shortcut for joins: a leaf of t2 whose key range does not overlap t1's key range can be skipped
  by comparing `block_summary` ranges (zone-map join); this needs no new machinery beyond reading the ranges.

### Steps
0. Decide the open questions below. Add `table.col` scoping to the SQL parser (old Stage 6; colN in SQL is
   still unbound, see memory note), since a join cannot be written without it.
1. In-process `join_rows(left_query, probe_fn, on_extra)` generator in store.h; model test against a
   brute-force nested loop over the model (the soak's pattern), including empty tables, duplicate keys,
   short rows, and the empty value / infinity as a key.
2. Parser: `JOIN ... ON` and `FROM a, b WHERE ...` as the same plan.
3. Benchmark against cross product + filter (the §37 approach) on 10^3 x 10^5 rows; CPU time, paired A/B.
4. LEFT JOIN, then planner choice of outer table.

### Owner decisions needed
- NULL for outer joins: no NULL type exists. Options: the missing column (a short row; fits "rows with fewer
  columns"), or the empty value (collides with the infinity point).
- Key equality: `=` on encoded bytes, so `1` and `1.0` must encode equally (they do if numbers normalise;
  to be checked with a test), and a stored `''` joins only another `''`.
- Whether `JOIN` result rows keep both tables' name columns (`{"t1",...,"t2",...}`) or drop them.
- Syntax scope: INNER and LEFT only first? USING? multiple joins (chains of probes)?

### Risks / unevaluated
- No measurement of join cost exists. Everything above about speed is an expectation from the prefix-query
  numbers, not a result.
- Soundness of pushdown with infinity and short rows is untested for two-table predicates.

---

# Older plan (2026-05, pipe stages) — superseded above, kept as written

## Summary

Implement SQL-style joins as a pipeline of composable process stages.
User-facing syntax is familiar SQL (`JOIN … ON`); the planner translates it into
row-transform stages plus a dumb merge-join process that always operates on col[0].

---

## Design decisions and rationale

### 1. Composable pipe stages over join-aware iterators

**Decision**: A join is assembled from independent processes connected by pipes:
`left-query | transform-left | sort | merge-join | transform-left | sort | right-query`

**Rationale**: The existing store already produces sorted `row` streams via coroutine
generators. A pipe stage has a well-defined interface (reads rows from stdin, writes
rows to stdout) with no knowledge of its neighbours. This means:
- Each stage can be tested and developed independently
- 3-way and N-way joins compose naturally (pipe pairs)
- Sort elimination is a planner optimisation, not an algorithmic special case
- The same infrastructure serves aggregation, dedup, projection, etc.

Alternative considered: join-aware iterator inside the store (cppcoro-style nested
generators). Rejected because it entangles join logic with the trie data structure and
makes parallelism harder to achieve.

---

### 2. Join key always in col[0]; planner emits transforms

**Decision**: The merge-join process compares col[0] of the left stream with col[0]
of the right stream. The planner rewrites `ON f(T1.x) = g(T2.y)` into:

```
T1-query  →  project [f(x), rest…]  →  (sort?)  ─┐
                                                    ├─ merge-join  →  unpack
T2-query  →  project [g(y), rest…]  →  (sort?)  ─┘
```

**Rationale**: Keeping the merge-join process dumb means it has one well-defined
contract and zero configuration surface. All the complexity of "which column is the
join key" lives in the planner, where it can be reasoned about statically.

Multi-column join keys (`ON T1.a=T2.a AND T1.b=T2.b`) are handled by packing them
into a single synthetic col[0] using the existing (planned) tuple/list expression.
This fits the existing architecture: packing expressions are independently useful for
projection, GROUP BY, and complex sort keys anyway.

Alternative considered: parameterise merge-join with key column indices.
Rejected because it leaks planner knowledge into the runtime stage and complicates
the pipe interface.

---

### 3. Sort elimination when trie order matches join key

**Decision**: The planner checks whether the trie traversal order for a query already
delivers rows sorted by the transform output. If so, the sort stage is omitted.

**Rationale**: The trie always delivers rows in lexicographic path order. For a simple
equi-join `ON T1.name = T2.name` where `name` is the leftmost trie dimension, both
sides already arrive sorted by the join key — no sort needed. This is the common case.

The planner detects this by checking: is `f` a simple column projection? Is that
column a trie dimension? Is the trie traversal left-to-right on that dimension?
If all yes: elide the sort stage.

For more complex `f` (computed expressions, packed tuples), a sort stage is always
inserted. Adding it is cheap in the pipe model.

---

### 4. Cross-row predicates (`h(T1.x, T2.y)`) fall back to cross-product + filter

**Decision**: If the `ON` clause cannot be split into `f(T1.cols) = g(T2.cols)`, emit
a cross-product stage followed by a filter stage.

**Rationale**: Genuinely cross-row predicates (e.g., range joins, regex matches across
tables) are uncommon and inherently O(N·M) in the worst case. Making cross-product a
first-class pipe stage (rather than a special case in merge-join) keeps the algorithm
uniform. The planner tries the decomposition first; if it fails, it emits cross-product.

Future optimisation: detect `f(T1.x) <= T2.y AND T2.y <= g(T1.x)` patterns (range
joins) and convert to a trie-range probe, but this is not needed for the initial
implementation.

---

### 5. SQL surface syntax and column scoping

**Decision**: Standard SQL join syntax:

```sql
SELECT T1.col1, T2.col2
FROM T1 JOIN T2 ON T1.name = T2.name
WHERE T1.col3 > 5
```

Column references in `ON` and `SELECT` are scoped by table alias prefix
(`T1.name` → column `name` in table `T1`). The parser resolves these using the
existing alias→`_col` mapping system, extended to support `table.alias` notation.

**Rationale**: Familiar syntax reduces learning curve. The scoping system already
distinguishes table names as row prefixes; extending it to qualify column references
in expressions is a natural continuation.

`LEFT JOIN`, `RIGHT JOIN`, `FULL OUTER JOIN` follow the same planner path, with the
merge-join process parameterised only on null-handling behaviour (emit unmatched left
rows / right rows). The transform and sort stages are unchanged.

---

## Implementation stages

### Stage 0 — Prerequisites (may already be partially done)

- **Row slice/project expression**: `slice(row, col_list)` or `row[i:j]` expr that
  projects a subset of columns. Needed to build the transform stage output.
- **Tuple/pack expression**: packs multiple values into a single `lex::scalar` for
  multi-column join keys. Needed for compound `ON` clauses.
- These are planned independently; join implementation blocks on them.

### Stage 1 — Pipe row serialisation

Define a binary (or line-oriented text) format for transmitting `row` objects through
a pipe. Options:
- Reuse existing `operator<<` / `operator>>` on `row` (text, already works for SQL I/O)
- New compact binary format (faster but requires new codec)

Recommendation: start with text format (reuse existing), switch to binary if profiling
shows it matters.

Files: `qtl/out.h` (already has row output); add corresponding row parser if absent.

### Stage 2 — Sort process

A standalone process that reads rows from stdin, sorts by col[0], writes to stdout.
Uses `std::sort` on an in-memory vector (acceptable for result sets that fit in RAM).

For large result sets: external sort (write sorted runs to temp files, merge). Defer
until needed.

### Stage 3 — Transform process

A standalone process that reads rows and applies an `expr` to each, writing the
transformed row to stdout. The expr is supplied via command-line argument (serialised
expression AST) or a shared descriptor.

This is essentially `store` query output piped through an expression evaluator — the
existing expr evaluation machinery applies directly.

### Stage 4 — Merge-join process

Reads two sorted row streams (left on fd 3, right on fd 4, or via named pipes).
Compares col[0] of each; emits `left_row + right_row` for matching pairs.

```
while not (left_done or right_done):
    if left[0] < right[0]: advance left
    elif right[0] < left[0]: advance right
    else:  # equal — emit all pairs with this key
        collect all right rows with current key (may be multiple)
        for each left row with current key:
            for each collected right row: emit left + right
        advance both past current key
```

For LEFT JOIN: emit `left_row + null_row` when left has no match.
For cross-product fallback: nested loop with no key comparison, emit all pairs.

### Stage 5 — Planner (SQL → pipe graph)

Extend `sql.h` `select_clause` to:
1. Detect `FROM t1 JOIN t2 ON expr` syntax
2. Parse the `ON` expression and attempt to decompose into `f(T1) = g(T2)`
3. Emit the pipe graph: query processes + transforms + (optional sorts) + merge-join
4. Wire together via `pipe(2)` / `fork(2)` / `exec`

The planner output is a process tree, not a single coroutine. The top-level process
waits for the merge-join child and reads its output as the query result.

### Stage 6 — Column alias scoping for joined queries

Extend the alias resolution pass in the SQL parser to handle `T1.colname` and
`T2.colname` as scoped references, resolving to the correct `_col` index within each
table's row schema.

After a join, the output row is `T1_row + T2_row`. Output column references in
`SELECT` need to know the offset of `T2`'s columns in the concatenated row.

---

## Files to modify

| File | Change |
|---|---|
| `qtl/sql.h` | Parse `JOIN … ON`; emit pipe graph; extend alias scoping |
| `qtl/store.h` | Add `merge_join` / `cross_join` generator functions (for in-process use) |
| `qtl/expr.h` (or new file) | `slice`, `pack` expressions for row projection/packing |
| `qtl/out.h` | Row deserialisation (if not already present) |
| New: `qtl/join.h` | Merge-join and cross-product process entry points |
| New: `qtl/sort_rows.h` | Sort-rows process entry point |

---

## Open questions

1. **In-process vs out-of-process**: The pipe/fork approach gives parallelism but adds
   serialisation cost. For small result sets, an in-process coroutine join (no fork)
   may be faster. Should the planner choose based on estimated cardinality, or always
   use one model?

2. **Expression serialisation**: How is the transform expr passed to the child process?
   Command-line string (reparse), shared memory descriptor, or inherited fd? Shared
   memory is fastest but most complex.

3. **Null handling**: What is the `lex::scalar` representation of SQL NULL for outer
   joins? Currently `lex::scalar` may not have a null state.

4. **Sort stability**: The merge-join assumes total order on col[0]. If col[0] values
   are equal across multiple rows, are all combinations emitted? (Yes, per the
   algorithm above — this is the standard behaviour.)

5. **Trie traversal order control**: The note that "the path can be traversed from any
   column" suggests the trie supports non-leftmost traversal. If so, sort elimination
   applies more broadly — worth documenting which traversal orders are available.
