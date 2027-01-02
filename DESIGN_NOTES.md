# Design Notes — Non-obvious things in qtl

*Tutorial-style explanations of design patterns and decisions that are not
immediately apparent from reading the code. Aimed at someone who knows C++ but
is new to this codebase.*

---

## 1. Headers as self-testing compilation units

Each `qtl/*.h` file contains both library code and its own test suite. The test code
is guarded by:

```cpp
#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1 + defined TEST_H
int main(...) { /* tests */ }
#endif
```

`__INCLUDE_LEVEL__` is 0 when the file is the top-level translation unit (compiled
directly), and >0 when it is `#include`d. `TEST_H` is defined on the command line
when compiling via `test.cpp`.

The effect: a header's `main()` is compiled only when that header is the top-level TU.
This means you can test a header two ways:

```bash
clang++ -std=c++20 qtl/interval.h        # compile directly
make interval.test.out                   # compile via test.cpp with -DTEST_H=...
```

The second form is what `make all` uses. The first form is useful for quick iteration.

This is intentional. It keeps tests physically co-located with the code they test —
there is no separate `test/` directory to get out of sync.

---

## 2. `tree<C>` inherits from `C`, not wraps it

```cpp
template<class C>
class tree : public C {
public:
    std::vector<tree> branches;
    ...
};
```

`tree<C>` IS a `C` — it inherits all of `C`'s interface. The only thing `tree` adds
is the `branches` vector and the `recurse` method.

The consequence: you can call methods of `C` directly on a `tree<C>` object.
For `tree<operation<V>>` (the expression tree), `t.eval(...)` calls
`operation::eval` directly — no `.value()` or `.payload()` indirection required.

Why inheritance instead of composition? The expression tree needs to be passed to
functions that expect `operation<V>` (e.g., the output formatting code). Inheritance
means `tree<operation<V>>` is implicitly convertible to `operation<V>` and can be
passed anywhere an `operation<V>` is expected without explicit casting.

The recursion: `tree<operation<V>>` has `branches: vector<tree<operation<V>>>`.
`operation<V>` does not contain `tree` — the tree structure lives entirely in `tree`.
This avoids a circular dependency between the two types.

---

## 3. `recurse` — a tree fold

`tree<C>::recurse` is a bottom-up tree fold (a catamorphism in functional programming
terms). It evaluates the entire subtree and reduces it to a single value:

```cpp
template<class A, class... Args>
A recurse(A (C::*f)(const std::vector<A>&, Args...) const, Args... args) const;
```

You pass a pointer to a `C` member function, and `recurse`:
1. Recursively calls itself on each branch, collecting results in `vector<A>`
2. Calls `(this->*f)(results, args...)` to compute this node's value from its children

Example: evaluating an expression tree over a row.
```cpp
// f is operation::eval — takes evaluated children, returns interval result
auto result = expr_tree.recurse(&operation<V>::eval, symbol_table, row_values);
```

The `lazyvec` overload of `recurse` is lazy — child branches are not evaluated until
the parent function asks for them. This enables short-circuit evaluation (e.g.,
`false && expr` avoids evaluating `expr`).

---

## 4. The X-macro `OP_TABLE` pattern

`operators.h` defines operations via an X-macro:
```cpp
#define OP_TABLE        \
X(lit,    0, ,   lit,  lit)        \
X(column, 0, col,column,lit)       \
X(plus,   2, +,  left_,multiplies) \
...
```
Columns: `X(name, arity, symbol, fixity, precedence_after)`.

This single definition is used in multiple places by re-defining `X`:

```cpp
// Generate enum values:
enum class op {
#define X(n,a,o,f,p) n,
    OP_TABLE
#undef X
};

// Generate dispatch table entries (in operation's optable):
#define X(n,a,o,f,p) { eval_##n, stringify_##n, #n, a, PREC_##p },
    static const methods optable[] = { OP_TABLE };
#undef X
```

Adding a new operation: add one `X(...)` line to `OP_TABLE`. The enum, dispatch
table, and any other generated structures update automatically.

There is a dead alternative definition in `operators.h` inside `#else` (short names:
`eq`, `ne`, `lt`). This is preserved history and can be ignored.

---

## 5. `operation<V>` — one struct, three roles

`operation<V>` serves as the payload for every node in an expression tree. It
carries fields for three distinct roles, only some of which apply to any given node:

**Role 1 — Operation identity**: `enum op o` (which operation this node represents),
looked up in the static `optable` for arity, eval function, and stringify function.

**Role 2 — Literal value storage**: `optional<V> cachevalue`. For `lit` nodes, this
holds the literal's value directly. It is NOT lazily computed — for literals it is
set at construction and never changes. The name "cache" is misleading for this use.
For computed operations, result caching now lives in a separate `memo` slot
gated by the structural `constant_subtree` flag (Phase 2 B1; see §35) — the
old commented-out `cachevalue` write is gone, and per-row expressions can
never be frozen by construction.

**Role 3 — Name/scope binding**: `optional<string> identifier` (for `name` and
`column` nodes — which named variable or column number), and `optional<symbol_table>
sym` (for nodes that introduce a local binding scope).

This multi-role design means you can always check `cachevalue` to get a literal's
value, `identifier` to get a column reference's name, and `o` to know the operation —
without needing a variant or virtual dispatch. The downside is that every node carries
fields it doesn't use.

---

## 6. `TRACE` / `NOTRACE` — per-statement debug control

```cpp
TRACE(x)    // expands x only in debug/trace mode (globally controlled)
NOTRACE(x)  // never expands — always a no-op
```

`NOTRACE` is a way to selectively disable individual `TRACE` calls without deleting
them. If a particular debug output is too noisy, change `TRACE(x)` to `NOTRACE(x)`.
The output stays in the source, is easy to find by grep, and can be re-enabled by
changing it back. It gives fine-grained control on top of the global trace flag.
The suppression is typically temporary (for a debugging session) rather than permanent,
but there is no runtime distinction — `NOTRACE(x)` is always a no-op regardless.

The naming reads as: "TRACE = active trace statement; NOTRACE = trace statement that
is currently turned off." Both are findable with the same grep pattern.

Note: `cppcoro/recursive_generator.hpp` contains some bare `std::cerr` calls (not
wrapped in any macro) left from debugging sessions. These are unconditional and should
be wrapped in `TRACE()` or removed.

---

## 7. The lattice — a DAG, not a trie

The name `lattice` is precise: the index is a directed acyclic graph (DAG), not a
tree. Multiple paths through the lattice can converge on the same `vertex` object.
This is intentional and is the mechanism by which the index optimises for query
patterns — common substructure is shared across paths, amortising traversal cost.
The `shared_ptr<vertex>` throughout the implementation is what enables this sharing.

Each **path** is a vector of interval coordinates, one per dimension. A path identifies
a position in the multi-dimensional space. For a 3-column table, a path might be
`[["A","B"), ["1","2"), ["10","20")]` — a box in 3D column-value space.

The lattice has two node types:
- **Leaf** (`block`, since 2026-12-21; was a `vector<row>`): the rows whose coordinates fall in this path's box, held as their encoded bytes (§42)
- **Internal node** (`splits`): a set of sub-interval divisions for one dimension,
  pointing to child vertices

Querying traverses the lattice top-down, pruning branches that cannot satisfy the
predicate (`path::requirements::admits(path)` does interval-based pruning before
fetching actual rows).

`path::requirements` holds two things:
1. A **row prefix** — the query must match rows that start with these values
2. An **optexpr** — an expression predicate evaluated per-row

A path is pruned if its coordinate box is inconsistent with either the prefix
or the expression (interval arithmetic determines this without touching rows).

**Why `dedup_search` exists**: because the same leaf vertex is reachable via multiple
paths, traversal can yield the same row more than once. Deduplication is a correctness
requirement, not a performance optimisation — without it, queries return duplicates.

**Planned**: dynamic allocation of shared nodes based on observed query patterns (see
section 14c). The current implementation has the DAG structure but does not yet
adaptively reshape it.

---

## 8. Table naming via row prefix

There is no separate table registry. Tables are a convention:

```sql
INSERT INTO customers VALUES ("Alice", 30)
```
stores the row `{"customers", "Alice", 30}` in the lattice.

```sql
SELECT name, age FROM customers WHERE age > 25
```
queries `store[{"customers"}][age_predicate]` — the `{"customers"}` prefix prunes
the trie to the sub-space where the first column is "customers".

This is elegant: the trie's prefix pruning naturally scopes queries to a table
without any special-casing. It also means tables can overlap in column-value space
if their name prefixes differ, and a "join" is just a query that spans two prefixes.

---

## 9. `lval` — the query result type

`lval` (logical value) is the result of `store[predicate]`. It is lazy — it holds
a reference to the lattice and the accumulated predicate, but does not execute the
query until iterated.

Predicates are chained with `operator[]`:
```cpp
store["customers"_s]["age"_col > 25_n]  // prefix then expression
```
Each `operator[]` returns a new `lval` with the predicate updated, leaving the
original unchanged.

`lval::begin()` materialises the query by constructing an iterator that drives
`dedup_search`. The iterator holds the coroutine generator internally.

**Important lifetime rule**: the expression passed to `lval` must outlive the iterator.
`path::requirements::expr()` has two overloads — const returns by value (temporary),
non-const returns by reference. If you construct an iterator via a temporary `lval`,
the expression stored in the temporary dies and the coroutine holds a dangling
reference, producing silent wrong results (predicate evaluates garbage). This is an
easy mistake to introduce when refactoring. The active code avoids it by constructing
the iterator directly from the `lval` whose lifetime is controlled by the caller.

---

## 10. `recursive_generator` — the C++20 coroutine design

`qtl/std20_recursive_generator.hpp` implements a generator that supports both
`co_yield value` and `co_yield nested_generator`. The latter is what makes it
"recursive" — a generator can delegate to a sub-generator and its values appear
seamlessly in the parent's output stream.

The key design is a **linked chain** in the promise objects:

```
root_promise
  m_root = &root_promise      (always points to root)
  m_parentOrLeaf = &child_promise   (root tracks the current deepest active leaf)

child_promise
  m_root = &root_promise      (all nodes know the root)
  m_parentOrLeaf = &root_promise    (non-root nodes point to their parent)
```

When `co_yield nested_gen` happens:
1. The parent's `yield_value(recursive_generator&)` updates the chain
2. **Immediately resumes the child** (starts it while the parent's frame is live)
3. If the child isn't empty, suspends the parent (awaitable returns false)

When the iterator calls `++`:
1. `root.pull()` resumes the current leaf (`m_parentOrLeaf`)
2. If the leaf is done, walks up: `m_parentOrLeaf = m_parentOrLeaf->m_parentOrLeaf`
3. Resumes the parent, which continues past its `co_yield nested_gen` point
4. Repeats until a live value is found or the root itself is done

Why immediately resume the child in step 2? Because the child generator is a local
variable in the parent coroutine. If we don't start it immediately, the parent
suspends and the local variable (the child generator object) is still on the parent's
coroutine frame. Starting the child while the parent is still at the `co_yield` point
guarantees the child's handle is valid and the parent's frame is still alive.

`begin()` calls `pull()` before returning — so the iterator is always positioned at
the first value (never at a `co_yield nested_gen` suspension point).

---

## 11. `dedup_search` — why it exists

The lattice can yield the same row from multiple paths. This happens when the trie's
interval partitioning places a row's coordinates in an overlap region between two
sibling nodes (possible during incremental insertion before the trie rebalances).

`dedup_search` wraps `search_vertex` with a `std::set<row> seen` filter:
```cpp
for (auto r : search_vertex(l, p, e))
    if (seen.insert(r).second) co_yield r;
```

This requires `row::operator<` to be defined correctly. The default C++20 spaceship
operator synthesized for `row` (a `vector<lex::scalar>`) would use `lex::number`'s
`operator double()` conversion, producing comparisons via double — which gives
`partial_ordering::unordered` for NaN, breaking `std::set`. The explicit `operator<`
using a lambda (`lexicographical_compare` with direct `lex::scalar::operator<`)
bypasses this. Do not remove it.

---

## 12. The `search_vertex` flattening — history

`search_vertex` currently uses:
```cpp
co_yield search_leaf(v->log(), e);       // nested generator
co_yield search_vertex(l, path2, e);     // recursive nested generator
```

This is the natural, idiomatic form. Before the `std20_recursive_generator` was
rewritten (2026-03-28), the generator was broken for nested yields (only the first
child of a multi-child node was visited; the parent handle was lost). As a workaround,
`search_vertex` was temporarily flattened to:
```cpp
for (auto r : search_leaf(...)) co_yield r;
for (auto r : search_vertex(...)) co_yield r;
```

After the generator rewrite, the idiomatic form was restored. The flattened version
is preserved in a `#if 0` block with a comment explaining the history. It is NOT dead
code to delete — it is a documented fallback if the generator ever needs to be
replaced with a simpler implementation.

---

## 13. `lex::string` — dual-field lazy view

`lex::string` (string.h ~line 264) maintains two mutable members:
- `_opt`: an `optional<std::string>` — the owned storage
- `_this`: a `std::string_view` — a view into either `_opt` or external memory

The pattern is lazy materialisation combined with copy-on-write. `_this` is the fast
read path (no allocation); `_opt` is populated on-demand by `std_()` when owned
storage is needed. After any mutation, `view_()` reassigns `_this` to point into the
updated `_opt`, keeping the two in sync. The invariant is: `_this` always reflects the
current value, but `_opt` may not exist yet.

A reader seeing `mutable` on both fields and a `const operator=` may think this is
thread-unsafe COW. The mutability is purely for lazy initialisation; the
sync discipline is implicit and distributed across operator overloads (defined via a
`#define inherit` macro block).

---

## 14. `lex::number` — three lazy caches for one value

`lex::number` (number.h ~line 700) holds three separate `optional` fields:
- `S`: semantic form (mantissa/exponent decomposition)
- `D`: `double`
- `DF`: `cpp_dec_float_34` (arbitrary precision)

Only one is populated at a time, on demand. `operator double()` (~line 825) selects
which to fill/read based on which is already available. Negation (~line 746) preserves
whichever is present.

The field names are intentionally short (`S`, `D`, `DF`) — they are private
implementation details. The hierarchy exists because some callers only need a `double`
(fast, lossy), while others need full precision (`DF`), and others need the symbolic
decomposition (`S`) for exact arithmetic. Lazy conversion avoids paying for precision
you don't need.

**Critical gotcha**: `operator double()` returns `std::numeric_limits<double>::quiet_NaN()`
for null numbers (~line 838). Since `NaN != NaN` in IEEE 754, any code that compares
numbers with `==` will silently fail if either is null. This is why `row::operator<`
in store.h uses a direct `lex::scalar::operator<` lambda rather than the default
spaceship operator, which would synthesize comparisons via `double`.

---

## 14a. String and tuple encoding — null-safe, self-terminating, hierarchical

The string encoding is designed to satisfy three constraints simultaneously:

1. **Null-safe**: encoded strings may contain null bytes, so a single `\0` cannot serve
   as a terminator.
2. **Self-terminating**: the end of a string can be detected without a separate length
   field — the encoding itself signals where the string ends.
3. **Hierarchically unambiguous**: composite tuples (and nested tuples) use different
   levels of terminators, so a decoder can unambiguously distinguish end-of-inner-string,
   end-of-tuple, end-of-outer-tuple, etc., without a schema.

The solution is multi-byte terminators with different escape levels. A terminator for a
string within a tuple is distinguishable from a terminator for the tuple itself, which
is distinguishable from a terminator for an outer tuple containing that tuple. This is
why the encoding is more complex than a simple null-terminated or length-prefixed
scheme: those approaches fail when the data can contain nulls and when keys are
composite or nested.

A reader who sees unusual multi-byte sequences at the boundaries of string values —
this is the hierarchical terminator scheme, not an artifact or bug.

---

## 14b. `memcmp`-ordered encoding with corpus-optimised numeric representation

The internal binary encoding of both `lex::string` and `lex::number` is designed so
that `memcmp` gives the correct total ordering for all value types. This is a
fundamental constraint imposed by the trie: trie path comparison is essentially a
byte-level comparison, so the encoding must be order-preserving across the full value
domain.

For numeric values, the encoding goes further: the mapping is chosen so that values
representable in small C++ numeric types (int, short, float, etc.) tend to have short
byte representations. This is a corpus-level optimisation — the goal is to minimise
average representation length across typical numeric data, reducing storage and
comparison overhead. It is not merely about type correctness; it reflects an assumption
about what values appear frequently in practice.

A reader who sees the numeric encoding and wonders "why this particular mapping?" — the
answer is: order-preserving for `memcmp` correctness, and compact for small common
values.

---

## 14c. Dynamic trie rebalancing based on query workload — IMPLEMENTED (first cut, 2026-07-04)

**Status update (Phase 2, C2b — see PHASE2_PLAN.md)**: the adaptive scheme is
now live. It had been fully disabled since the C++20 migration (30911f3
commented out the committing `split()` call, and the coroutine query engine
never carried over the old iterator's pass/fail sampling — every store was a
single leaf, all queries linear scans). As of commits 2140957/7634db6:
`search_leaf` accumulates per-leaf `sample<row> pass/fail` as the predicate
tests rows, and on leaf exhaustion `split_leaf()` partitions the leaf at the
boundary `partcount()` chooses from the query's hints — queries teach the
store where to split, per the original design below. Not yet ported:
the confluence merge case (shape-only difference); `choose()` uses a
first-populated-dimension heuristic, not workload frequency.


The trie currently partitions on dimensions in a fixed order (defaulting to leftmost).
A harder optimisation would have nodes dynamically restructure themselves as information
about the query workload accumulates.

**The idea**: track, per node, which dimensions appear most frequently in query
predicates. If queries consistently filter on dimension 3 but the node currently splits
on dimension 1, the node could reorganize to split on dimension 3 instead — placing the
high-selectivity predicate earlier in the traversal and allowing more aggressive pruning.

**Why it is hard**:
- Requires per-node workload statistics (query counters per dimension) accumulating
  over time, not just a snapshot.
- The rebalancing operation must restructure the node without corrupting the data or
  invalidating concurrent queries.
- Policy decisions: what threshold triggers rebalancing? How to avoid thrashing if the
  query mix changes?
- The benefit depends on the query distribution being stable enough to predict — a
  random or adversarial workload could make rebalancing counterproductive.

**Related work**: conceptually similar to splay trees (self-adjusting to access
patterns) and adaptive radix trees (ART), but applied to a multi-dimensional trie
rather than a single-key index.

Not implemented. The aggregate caching optimisation (below) is a prerequisite or at
least a natural companion — nodes that cache aggregates also need to track which queries
cover them, which overlaps with the workload-tracking needed for rebalancing.

---

## 14d. Aggregate caching in trie nodes — envisioned, not implemented

SQL aggregate functions (SUM, COUNT, AVG, VARIANCE) are not yet implemented. When
they are, a trie-level caching optimisation is possible:

**The insight**: when a query's range fully covers a trie node (everything below the
node satisfies the predicate), aggregate values for the entire subtree can be computed
once and stored in the node rather than traversing every leaf on each query. This turns
an O(n) subtree scan into an O(1) cache read for fully-covered nodes.

**Incremental maintenance**: once a node is known to participate in aggregate queries,
its cached values need to be updated (or invalidated) on each insert or delete within
that subtree. The challenge is doing this without numerical drift.

**Numerical stability**: naive incremental updates to mean and variance accumulate
floating-point error. The numerically stable approaches are:
- **Welford's online algorithm** (1962): computes running mean and variance in one
  pass with good numerical properties. Suitable for incremental inserts.
- **Chan et al. parallel algorithm** (1979): combines aggregate statistics from two
  groups — needed when merging subtree caches after a trie split, or when computing
  node aggregates from child node caches.
- **Decremental updates** (removing a value from a running aggregate): harder than
  incremental, and less well-studied for numerical stability. May require recomputation
  from children rather than direct subtraction.

The specific references were researched but not recorded. Welford and Chan are the
most likely starting points.

**Status 2026-12-22 (first stage built, aggregates not):** a leaf whose range makes the predicate T is
returned whole, without evaluating its rows (`store::covered_leaf`, store.h section 54). It is sound only
if the predicate is of a kind `optree::covered_columns()` trusts (comparisons of columns and constants,
`+ - *`, AND/OR/NOT; not MATCH, functions, names or division) and no row in the leaf is shorter than the
columns the predicate reads, because such a row gives U whatever the leaf's ranges say (the router
puts short rows in the lowest child). The leaf keeps `block_summary` (row count, fewest columns and, since 2026-12-23, the range of each column) in
block.h; it is computed once, updated on insert, dropped on erase.

**Where the aggregate hooks are** (marked `HOOK` in the code): (1) `block_summary` in block.h gets the
per-column statistics (n, sum, min, max, Welford mean and M2) and `combine()` gets Chan's formula;
(2) the covered-leaf branch of `store::search_vertex` is where a query would add a leaf's summary to an
accumulator instead of yielding its rows, and fold in the passing rows of a leaf that is only partly
covered; (3) an interior vertex could cache the combined summary of its children so that a fully covered
subtree needs no descent. Decided by the owner so far: a stored `''` is counted iff it matches the
query. Open: whether `''` and missing columns take part in SUM/AVG/MIN/MAX, MIN/MAX on strings, the
result of an aggregate over no rows, and the statement syntax.

---

## 14d. Prefix-compressed string storage — envisioned, not implemented

Within a trie node, every value stored there shares the node's path prefix by
construction — the trie structure guarantees it. Storing that prefix redundantly in
each value wastes space and comparison time.

A `prefixed_string` class was envisioned to make this transparent: it would store only
the suffix (the part beyond the shared prefix) plus a lightweight reference to the
prefix, reconstructing the full value on demand. The calling code would see a normal
string interface; the compression would be invisible.

The same mechanism extends naturally to intervals: when an interval's lower and upper
bounds share a common prefix (which they often do within a node, since they bound a
narrow range), the prefix would be stored once and only the diverging suffixes kept for
each endpoint.

This optimisation has not been implemented. The encoding design (`memcmp`-ordered,
self-terminating, hierarchically terminated) was chosen partly with this in mind —
prefix sharing is well-defined because the encoding is order-preserving and
byte-comparable.

**Connection to column elision (§33)**: both optimisations exploit the same principle —
the trie path encodes constraints, so stored values need not repeat what the path already
says. They operate at different granularities across a compression spectrum:

| Path constraint on a column | Optimisation |
|---|---|
| Point interval (fully determined) | Column elision — drop the column entirely |
| Narrow interval (bounds share prefix) | Prefix compression — store only the diverging suffix |
| Wide interval | No compression — store the full value |

The point case is the zero-suffix limit of prefix compression: `common_prefix(lo, hi) = lo`
and the suffix is empty. This means `prefixed_string` generalises both optimisations into
one mechanism.

**Implementation path**: implement `prefixed_string` first (general case); column elision
falls out as the degenerate case where the stored suffix is empty. The explicit
`NOELIDECOLUMN` machinery in store.h would become obsolete — `prefixed_string` handles the
full spectrum uniformly. See §33 for the shared-node correctness consideration.

### `prefixed_string` design

**Stored representation**: only the suffix — bytes after `common_prefix(lo.value(),
hi.value())` for the column's path interval. The prefix is derived from the path at
read time and is not stored.

```cpp
class prefixed_string {
    lex::scalar _suffix;   // stored; prefix comes from path context at read time
public:
    // Compress: strip the common prefix
    static prefixed_string from(const lex::scalar& val, const lex::scalar& prefix);
    // Expand: reconstruct full value
    lex::scalar full(const lex::scalar& prefix) const;  // prefix + _suffix
    // Compare within same node — prefix cancels, compare suffixes directly
    auto operator<=>(const prefixed_string&) const = default;
    bool empty() const;   // true for point-interval case (elided column)
};

// Prefix for column i from path: common_prefix(p[i].l().value(), p[i].u().value())
// For a point interval this equals lo itself; suffix is empty → column elision
lex::scalar node_prefix(const path& p, int i);
```

**Key performance property**: two `prefixed_string` values at the same node can be
compared by comparing only their suffixes — the shared prefix cancels. No
materialization needed for comparison or sort. This is the main performance gain beyond
storage reduction.

**Correctness with `lex::scalar` encoding**: the encoding is `memcmp`-ordered,
self-terminating, and hierarchically terminated. The byte prefix of a valid encoded
string is valid as a prefix; appending a valid suffix produces a valid encoded string.
Prefix sharing is well-defined because the encoding is order-preserving — every value
`v` in `[lo, hi)` must share `common_prefix(lo, hi)` (any byte difference at that
position would place `v` outside the interval).

**Integration with store.h**: the four `NOELIDECOLUMN` operators are replaced by one
compress/expand pair using `node_prefix`:

```
row % path  →  compress: prefixed_string::from(v[i], node_prefix(p, i)) per column
row + path  →  expand:   ps[i].full(node_prefix(p, i)) per column
```

The integer index operators (`int + path`, `int % path`) become unnecessary — there
are no missing columns, only shorter ones.

**Two-layer integration model** (least invasive): store `vector<prefixed_string>` at
trie nodes; expand to `vector<lex::scalar>` (full row) at the iterator boundary where
the path is always available. Calling code above the iterator sees only full rows.

**`prefix_len` caching**: `common_prefix_len(lo, hi)` is constant between splits for
a given node. Caching it as a field in `splits` (one value per column) avoids
recomputing on every row read, paying for itself quickly on deep tries.

---

## 15. Intervals on the projective real line with ±ε boundaries

Two design choices combine to make interval arithmetic uniform, with no special cases:

**1. Projective real line — ∞ is a single point, intervals wrap**

Intervals live on the projective real line RP¹, where +∞ and -∞ are the same point.
This means intervals can wrap around ∞. The key consequence: division by an interval
containing 0 always produces a single valid interval rather than two disjoint pieces.

On the extended reals, `1 / [-1, 1]` would give `(-∞, -1] ∪ [1, +∞)` — a split
result that requires special handling. On RP¹, this is a single wrapped interval
`[1, -1]` (reading "from 1, going through ∞, to -1"). Division is always defined,
always returns one interval, no exceptions, no split-result logic.

**2. ±ε boundary displacements — no open/closed flags**

Rather than tracking open vs closed endpoints with boolean flags and writing case
logic for every combination (`[a,b]`, `(a,b)`, `[a,b)`, `(a,b]`), boundaries encode
the open/closed distinction as an infinitesimal ±ε displacement from the value.
A closed lower bound `a` (meaning `x >= a`) is represented as `a - ε`; an open lower
bound (meaning `x > a`) is `a + ε`. Similarly for upper bounds.

The result: all interval comparisons reduce to a single strict `<` ordering on a
linearly ordered field. `[a,b]` is `a-ε < x < b+ε`, `(a,b)` is `a+ε < x < b-ε`,
and mixed cases fall out automatically.

`lex::basic_boundary` (interval.h ~line 120) and `qtl::basic_boundary` (~line 148)
represent this same concept in two forms:

- `lex::basic_boundary` inherits from `lex::string`: the boundary (value + ε
  displacement) is encoded as a string, suitable for persistence and lexicographic
  comparison.
- `qtl::basic_boundary` inherits from `std::pair<S,L>`: an in-memory pair for
  computation.

There is a conversion constructor in one direction. The design decouples serialisation
(`lex::`) from computation (`qtl::`): deserialise via `lex::`, compute via `qtl::`.
A `#if 0` block (~line 134) shows a disabled conversion from a tighter coupling.

---

## 16. `cmp_rule` in `expr.h` — interval notation that enables query optimisation

The comparison rule (~line 619) does more than build a comparison AST node. When it
detects the pattern `lower_bound <= x::x <= upper_bound` (where `x::x` is the special
"self" symbol representing the value being tested), it **immediately constructs an
interval literal** rather than building a subtree of two comparisons.

The `lower <= x <= upper` syntax is the natural notation for expressing an interval
value — it reads as a range constraint. The resulting `expr(op::interval, {a,b})`
representation is also what enables trie pruning: the `admits()` check can use an
interval node directly without per-row expression tree evaluation. The optimisation
is a consequence of using the right representation, not the motivation for it.
The pattern check looks for the `x::x` identifier in the fusion attribute and constructs
the interval if found; otherwise falls through to standard comparison node construction.

A reader will see what looks like a parser semantic action that is also the natural
representation for range values, which happens to be exactly what the query engine's
interval-arithmetic path needs.

---

## 17. `fold()` in `expr.h` — constant folding at construction time

`fold()` (~line 274) constructs an expression node but immediately evaluates it if all
children have `cachevalue` set (i.e., are literals). If so, it returns a `lit` node
containing the precomputed result instead of the operation node.

This is compile-time constant folding: `2 + 3` in a SQL expression becomes `lit(5)`
before query execution begins, not during per-row evaluation. Almost all operator rule
actions use `fold()` rather than `expr()` directly — the difference is invisible at
the call site but significant for query performance.

---

## 18. `symtab`/`valtab` — nested and flattened namespace storage

`sql.h` maintains symbol tables keyed by a namespace prefix. Qualified column
references are stored in *both* a nested form (`symtab[table][col]`) and a flattened
form (`symtab[""][table + "." + col]`). The default (unqualified) namespace uses the
empty string `""` as the key.

This is intentional flexibility: lookups work whether or not the caller provides a
table prefix. The flattened form allows `customers.age` to resolve in the global
namespace without knowing which table it belongs to; the nested form allows iterating
all columns for a given table. Both are populated during `CREATE TABLE` parsing.

Note: if you see specific table/column names like `"customers"` or `"age"` in the
relevant code, those are test strings, not part of the generic mechanism.

---

## 19. `set_clause` in `sql.h` — uncertain status

The `set_clause` handler (~line 103) has a `#if 0` block where the active code stores
the parsed result without updating `valtab`, while the disabled code *would* have
updated it. Whether this is:
(a) a pre-existing incomplete implementation,
(b) a C++20 / Spirit x3 compatibility workaround from a recent port, or
(c) intentional deferral

is uncertain. Do not assume `SET colname = expr` followed by `SELECT colname` works
end-to-end without testing. If fixing this, check whether the Spirit x3 attribute
passing semantics changed between the C++17 and C++20 builds.

---

## 20. `plength()` `#if 0` — reference-preserved old implementation

`string.h`'s `plength()` (~line 269) has a `#if 0` block enclosing an older
implementation that manually walked the string parsing NUL escape sequences, replaced
by a Boost.Spirit x3 parser-based approach. The old code is probably preserved for
reference (as with `search_vertex`'s flattened form), but unlike that case there is no
comment explaining why it was kept. It may be safe to delete; verify first that the
two implementations were equivalent before discarding.

---

## 21. `radix_map.h` TODO list — explicit design boundary

The TODO list at the top of `radix_map.h` (~lines 13–40) documents features that were
considered and deliberately deferred in favour of single-user speed — a priority when
the code was written. `dtree`/`store` shares this priority, to a greater degree.
Notably absent:

- No `erase()` / node shrinking / coalescing allocate
- No regular expression support
- No multithreading (the `multiuser` flag and "Make multithreaded using hazard pointers"
  TODO show it was anticipated, not ruled out — per the author: "there's no reason to
  gratuitously throw away concurrent access")
- No byte-order conversion

Do not assume any of these features exist or will be added without a deliberate design
decision, but concurrent access in particular is not architecturally excluded.

---

## 23. `class model` in `store.h` — model-based validation

`class model` is a deliberately simple, unindexed database used for testing. It stores
rows in a plain container and answers queries via full linear search — no trie, no
interval pruning, no index structures. Every query visits every row.

Its purpose is model-based testing: `store` (the complex, indexed implementation) is
validated by running the same queries against both `store` and `model` and checking
that the results agree. If the trie is built or searched incorrectly, `store`'s output
will diverge from `model`'s, which is always correct by construction (it's too simple
to have index bugs).

The name `model` is the conventional term for this pattern — a reference implementation
that defines correct external behaviour, used to validate a more complex one. Without
this context, a reader might mistake it for a data-model or schema class.

---

## 22. Boost.Spirit fusion attribute indexing in `expr.h`

Spirit x3 semantic actions receive parsed attributes as fusion sequences. `expr.h`
accesses them by position: `at_c<0>(_attr(ctx))`, `at_c<1>(_attr(ctx))`, etc. For
compound rules like `product_rule`, `at_c<0>` is the first operand and `at_c<1>` is a
vector of `(op, operand)` pairs (~lines 488, 524).

These positional indices are tied to the grammar rule structure. If a rule's attribute
type changes (e.g., by reordering alternatives or adding an optional), all downstream
`at_c<N>` accesses break silently — the wrong value is read with no compiler error,
because the types often remain compatible. When modifying parser rules, check all
`at_c` usages in the corresponding action.

---

## 24. `operator<<` convention — everything is printable; cleanup opportunities

**Design intent**: every type in the codebase is supposed to have an `ostream <<`
output operator, primarily to make tracing and debugging easier. `out.h` is the
dedicated home for these operators on complex types.

**Historical complexity**: implementing `operator<<` for composite and recursive
types was awkward in early C++ (pre-C++17). Some implementations may reflect that
era — verbose, manual recursion, or workarounds that are no longer necessary.

**Cleanup opportunities with modern C++**:
- **Fold expressions** (C++17, already available): can simplify `operator<<` over
  parameter packs and tuple-like types — replacing manual recursion with a single
  `(os << ... << args)` fold.
- **`std::format`** (C++20, already available): type-safe, locale-independent
  formatting; cleaner than `<<` chains with `setw`/`setprecision` manipulators.
- **`std::print`** (C++23, not yet available): wraps `std::format` with direct output;
  would replace `std::cout << std::format(...)` patterns if the standard is bumped.

Some updating may already have been done. Where `operator<<` implementations look
more complex than the type warrants, fold expressions or `std::format` may be the
right simplification. `out.h` is the first place to look.

---

## 30. OP_TABLE / parser coupling — maintenance trap and options

`OP_TABLE` in `operators.h` and the expression parser in `expr.h` are **loosely
coupled**. Adding an entry to `OP_TABLE` does NOT automatically make the parser
recognise the operator. `pow` (`^`) is the existing proof: it is in `OP_TABLE` but
has no parse rule and cannot be entered by a user.

The reasons are structural:

- **OP_TABLE** drives: `enum class op` ordinals, the `optable` dispatch array
  (eval/stringify function pointers), and the pretty-printer's parenthesization logic
  (`par()` in `tree.h`, which uses the `precedence_after` integer).
- **`expr.h` parser** is a hand-written Boost Spirit grammar. Precedence is encoded
  entirely in the **nesting structure** of named rules:
  `or_rule → and_rule → not_rule → cmp_rule → sum_rule → product_rule → pre_rule → atom_rule`.
  Each rule calls only the next-lower level as its operand, enforcing precedence by
  grammar structure. The `precedence_after` field plays no role here.

### Options for tighter coupling

**Option A — Table-driven Pratt parser (replaces Spirit)**

A Pratt parser uses a runtime table of operators with *binding powers* (precedences)
and null/left denotation functions. The `precedence_after` chain already encodes the
right information: an operator's position in the chain determines its binding power.
The `fixity` column (`left_`, `right2`, `preop`, `in2`, etc.) maps directly to Pratt's
null denotation (prefix) vs left denotation (infix/postfix) distinction.

With this approach, adding an `X(...)` line to `OP_TABLE` and a denotation function
would be sufficient to add a fully working operator — no separate grammar change.

*Pratt vs Spirit*: Spirit is declarative and composable but the grammar structure is
encoded in C++ types (template metaprogramming), making it resistant to table-driven
generation. Pratt parsers are procedural and data-driven — the table IS the grammar
for operator expressions — and are well-suited to domains where the operator set is
defined by a table. The trade-off is that Spirit grammars are more readable for
complex non-operator syntax (function calls, interval syntax, SQL fragments), while
Pratt handles operator precedence more cleanly. A hybrid — Pratt for the operator
tower, Spirit for atoms and special forms — would be natural here.

**Option B — Use OP_TABLE to populate Spirit symbol tables (partial coupling)**

Spirit already uses a `cmp_sym` symbols table for comparison operators. Extend this:
use the OP_TABLE X-macro to populate `symbols<>` tables for all operator levels, so
the mapping from operator strings to `op` enum values is always table-driven. The
grammar nesting would still be hand-written, but adding an operator to OP_TABLE would
at least make it tokenizable without a separate edit. Manual grammar rule changes would
still be needed to wire the new operator into the precedence ladder.

**Option C — Assertion / test (cheapest)**

Add a compile-time or test-time check that the set of non-zero-arity, parseable
operators in OP_TABLE matches a known set in the parser. Fails loudly when they drift.
Not true coupling, but catches the `pow` class of bug early.

Option B is the best incremental improvement given the existing Spirit codebase.
Option A is the right long-term design if the parser needs significant extension.

---

## 31. Dedup, canonical-path traversal, and parallel search

### Why dedup exists

`dedup_search` is a direct consequence of the lattice being a DAG: shared `vertex`
nodes (via `shared_ptr`) are reachable via multiple paths, so traversal can yield the
same leaf rows more than once. The current fix is a per-traversal visited set.

### Making dedup unnecessary: canonical-path traversal

Define for each shared node a *canonical parent* (e.g., the path that created it, or
the lexicographically smallest parent). During traversal:

```
visit(node, via_parent):
    if node.canonical_parent ≠ via_parent: return   // non-canonical, skip
    result = predicate.admits(node)
    if result == F: return                           // prune
    if result == T: emit all rows; return            // include all
    for child in children sorted by efficiency_criterion:
        visit(child, node)
```

Non-duplication becomes structural (one immutable field per node, one comparison per
visit) rather than algorithmic (a visited set allocated per traversal).

Maintenance cost: when a split restructures the lattice (database cracking), canonical
parents of reparented nodes must be updated. This is exactly the bookkeeping `confluence`
was intended to support.

### Choosing traversal order for efficiency

With canonical-path dedup, the order children are visited is a free policy choice,
independent of correctness. Candidates:

- **Dense subtrees first** — for K-result queries, find results sooner
- **High-selectivity first** — subtrees where the predicate is tightest, more likely
  to resolve to T or F, less likely to yield U and require recursion
- **Estimated match density** — if row counts are stored at interior nodes, use them
  to rank children

### Parallel traversal

Canonical-path traversal is naturally parallel because the "should I process this
node?" check reads an immutable field — no synchronization needed. Multiple threads
can traverse different subtrees simultaneously:

- When a U node has multiple children, dispatch them to a thread pool in
  efficiency-priority order
- Each thread checks its canonical-parent independently, skips non-canonical arrivals
  without coordination
- Only output collection requires synchronization

**Advantages**: broad queries that generate many U nodes benefit significantly on
multi-core hardware. Dispatching in efficiency order means results and early-termination
conditions are reached sooner.

**Complications to resolve before implementing**:
- The coroutine-based `recursive_generator` is inherently sequential; parallel traversal
  needs a different output mechanism (thread-safe queue, callback, or futures)
- K-result queries need a shared cancellation signal so threads stop when enough
  results have been found
- Result ordering becomes non-deterministic; post-sort or priority-queue collection
  required if order matters
- The lattice was designed single-user; none of this infrastructure currently exists
  (though concurrent access is not architecturally excluded — see note 31 on radix_map)

Tight queries that resolve to T or F at high levels see little benefit from
parallelism; the gain is real for broad queries over large datasets.

---

## 32. `kleen` ↔ `interval` interconversion — the evaluation glue

The `kleen` C++ enum (`{F, U, T, N}`) and `basic_interval<S>` are **bidirectionally
interconvertible** via implicit conversion:

```cpp
// interval.h line 419
basic_interval(const kleen &k);  // kleen → interval

// interval.h line 432
operator kleen() const;          // interval → kleen
```

The `operator kleen()` mapping encodes the three-valued semantics directly:

```
l() != u()            →  kleen::U  (non-point interval = some values in, some out)
l() == u() && l().is_pole()  →  kleen::T  (point at ∞ = universal interval = always true)
l() == u() && !l().is_pole() →  kleen::F  (degenerate point at finite value = false/empty)
```

The reverse constructor maps:
```
kleen::F  →  point interval at 0  (non-pole finite point → converts back to F)
kleen::U  →  null interval        (null → l() != u() → converts back to U)
kleen::T  →  universal interval   (default state, l == u == ∞ pole → converts back to T)
```

### Why eval() uses `operand_t = interval`, not `kleen`

Every node in the expression tree (tree.h) evaluates to `operand_t = interval`. This is
deliberate: logical operators (`&&`, `||`, `!`) compose their operands using interval set
operations (intersection, union, complement), which require intervals as inputs. If
intermediate comparison results were `kleen` enums, they would need to be expanded back
to intervals for logical composition. Keeping `operand_t = interval` throughout avoids
that round-trip.

The `Xin2` macro (tree.h line 455) shows how comparisons fit into this:

```cpp
#define Xin2(n,o)  T(n,o, return ((operand_t)(v[0]) o (operand_t)(v[1])); )
```

`interval op interval` calls, e.g., `interval::operator<` which returns `kleen`.
The function's declared return type is `operand_t = interval`, so the compiler applies
`basic_interval(kleen)` implicitly. The `kleen` value is immediately re-wrapped into
an interval that can then be combined with `&&` or `||`.

The comparison operators use **direct endpoint comparison**, not subtraction:
- `<`: T if hi_self ≤ lo_other; F if lo_self ≥ hi_other; else U
- `==`: T only for identical point intervals; F if intervals are strictly ordered; else U
- others derived from `<` and `==`

### The "observe" step — admits() and satisfies()

At the store/traversal boundary the interval result must collapse to a three-way pruning
decision. This happens in:

- `optexpr::admits(v)` (tree.h line 954): calls `eval({}, v)` → `interval`, returned as
  `kleen` via `operator kleen()` in the return statement.
- `pathspec::satisfies(r)` (store.h lines 607, 3121): calls `admits()` on path prefix and
  full expression, combines with `&`, returns `kleen`.
- Tree iterators (store.h lines 1699–1775, 3201): `while (path.satisfies(req) == kleen::F) ++it`

There is no third phase beyond these two. `admits()` is the first-pass prefix check;
`satisfies()` is the full check. The iterator loop is the only caller.

### Summary

```
Parse:    expr AST built; a<x<b folded to interval node
Eval:     every node → operand_t = interval
          comparison: interval op interval → kleen → interval (implicit via ctor)
          logical:    interval & interval → interval  (set intersection)
Prune:    admits()/satisfies() → interval.operator kleen() → kleen enum
          iterator: skip on F, recurse on U, accept on T
```

The bidirectional conversion is the glue. `kleen` the enum and `interval` are two views
of the same abstract three-valued value; the conversion makes them interchangeable at
the type boundaries where the compiler needs one specific form.

---

## 33. Column elision — disabled storage optimisation (`NOELIDECOLUMN`)

### The idea

As the trie deepens, split boundaries narrow each dimension's interval. When a
dimension's interval becomes a "point" — a single determined value — that value is
fully encoded in the path itself. Rows stored at nodes below that split need not
repeat the column: the path already tells you what it is.

Column elision removes such columns from stored row data, reducing per-row storage
proportional to how many dimensions have become point intervals along the current path.

### The four operators (store.h lines 894–966)

```
row + path   →  expand:  insert point values from path into elided row → full row
row % path   →  compress: drop point columns from full row → elided row
int + path   →  physical index: logical non-point column index → position in full path
int % path   →  elided index: physical path position → index in elided row
```

`+` and `%` are inverses: `(v % p) + p == v` for a full row `v` and path `p`.
The index operators handle the position arithmetic caused by the "holes" left by elision.

### At split time (store.h lines 2578–2586)

When a split boundary `b` is inserted at column `i` and `p[i].l() == b` (the column
becomes a point at this node), the elision code computes `n = i % p` and erases
`row[n]` from all rows being assigned to the split children. This is the compress step
applied inline during database cracking.

### Current status: disabled

`#define NOELIDECOLUMN` (top of path.h since 2026-12-20; before that it was at store.h:355,
after path.h was included, so path.h's four operators were NOT disabled: store.h §49) makes all four operators return their input
unchanged and skips the split-time erasure. The conditional is `#ifndef NOELIDECOLUMN`
throughout.

**The implementation is structurally complete.** The reason it is disabled is not
recorded anywhere in comments or git messages visible in the current branch. Possible
reasons:

- Not yet tested against the dedup/lattice-sharing machinery: rows at a shared node are
  reachable from multiple paths; if those paths have different point intervals at the
  same position, the elided representation would differ per path — this is a potential
  correctness issue.
- The optimisation may not be worth the complexity until the lattice is larger or the
  storage layer is under real memory pressure.

### Shared-node correctness

A vertex shared by multiple paths (via `shared_ptr`) may have different point-interval
profiles per incoming path. Binary elision (drop column / keep column) is unsafe here
because the same stored row must serve all incoming paths — a column that is a point
on one path may not be on another.

The safe rule is: elide only columns that are points on *every* incoming path
(intersection of point sets). Or conservatively: do not elide at shared nodes at all.

### Connection to prefix compression (§14d) and implementation path

Column elision and prefix compression (§14d) are the same idea at different granularities:

| Path constraint | Compression |
|---|---|
| Point interval | Elision — 0 bytes stored |
| Narrow interval (bounds share prefix) | Prefix compression — store diverging suffix only |
| Wide interval | No compression — store full value |

A point interval is the zero-suffix limit of prefix compression (`common_prefix(lo, hi)
= lo`; the suffix is empty). This means a `prefixed_string` type (§14d) would subsume
column elision as a special case.

**Recommended implementation order:**

1. Implement `prefixed_string` — the general mechanism. For each non-point column,
   store only the suffix after `common_prefix(lo, hi)` of the path's interval bounds.
   For point columns the suffix is empty, so elision falls out automatically.
2. Apply `prefixed_string` as the column value type in rows stored at trie nodes.
3. Retire `NOELIDECOLUMN` and the four explicit operators — `prefixed_string` handles
   the full spectrum and the shared-node case naturally (each path decodes using its
   own bounds; the stored suffix is valid for all paths whose bounds contain it).

**Why `prefixed_string` resolves the shared-node problem that blocks binary elision:**
Binary elision is path-specific in both storage and interpretation — a column is
either present or absent in the stored row, and the choice must be consistent across
all paths to a shared node. `prefixed_string` separates these concerns: the
*representation* (the stored suffix bytes) is path-agnostic; the *interpretation*
(prepend `common_prefix(lo, hi)` for the current path) is path-specific and happens
at read time. A suffix that is empty for a narrow path (point interval, fully
determined) is still a valid zero-length suffix for a wider path — no inconsistency.
The stored data is the same; each path reads it through its own lens.

This reverses the current code order (elision coded first, prefix compression never
started), but the general mechanism subsumes the special case rather than requiring a
separate `#ifdef` toggle.

### Column index implication

If elision is enabled, `1_column`, `2_column`, etc. must be interpreted as logical
indices (counting non-point columns) not physical indices. The `int + path` operator
provides this mapping. Currently all column-index code uses physical indices because
elision is off.

### Highest-value elision target: the table-name column

SQL tables are namespaced by storing the table name as the literal first column value
of every row (see CODEBASE_GUIDE.md `### store`). In any single-table query, column 0
is always a point interval — the predicate pins the table name exactly. This means
every trie node below depth 0 carries a redundant first column in every stored row.

Column elision (or `prefixed_string`) would strip this from every stored row in
single-table queries — the most common case. The benefit is immediate and proportional
to the table name length, requiring no deep trie structure to realise. This is the
strongest concrete motivation for enabling the feature.

---

## 34. `kleen::N` — the fourth value

The `kleen` enum is defined as `{F=0, U=1, T=2, N=3}`. However, `basic_interval::operator
kleen()` only returns F, U, or T — never N. No path through the interval-to-kleen
conversion produces N.

N is the natural candidate for **SQL NULL semantics** — a missing value that is distinct
from U (unknown but present). In standard SQL three-valued logic, NULL propagates
differently from UNKNOWN in some contexts (e.g. `NULL = NULL` is NULL, not TRUE).

**Current status**: unknown whether N is intentional future work, vestigial from an
earlier design, or reserved. No code that produces or consumes N has been found outside
the enum definition itself. Before implementing SQL NULL handling, clarify: should NULL
be represented as `kleen::N` at the C++ level, or as a sentinel interval value, or
handled entirely at the SQL parsing layer?

---

## 35. `cachevalue` — disabled eval caching — RESOLVED (Phase 2 B1, 2026-07-04)

**Status update**: the "static analysis pass" this section called for now
exists: `compute_constant_subtree()` (tree.h) marks nodes with no columns,
no unresolved names, and only pure functab calls (`functab` entries carry a
`pure` flag; PRINT is impure); `operation::eval()` memoizes exactly those
nodes in a separate `memo` slot, while `cachevalue` remains the binding/
literal slot. The original analysis follows.


In `tree.h`, the `operation::eval()` method contains:

```cpp
if (auto t = (*optable.at(o).eval)(*this, v, s_...); t.is_null()) {
    return t;
} else {
    //cachevalue = t;   // ← disabled
    return t;
}
```

The infrastructure for caching the result of evaluating an expression node is present
but the write is commented out. The read path (`if (cachevalue) return *cachevalue`)
is still active — it just never fires.

**Why it is likely correct to leave this disabled**: expression nodes in the AST are
shared objects (the same `operation` can appear in multiple expressions or be evaluated
against different inputs). Caching the first result and returning it for all subsequent
evaluations would be wrong whenever the inputs differ (e.g. different column values
from different rows). Caching would only be safe for sub-expressions that are constant
(contain no column references or free variables) — a pure expression evaluated once
could be cached. Implementing this safely requires a static analysis pass to identify
constant sub-expressions before evaluation begins.

**If ever enabled**: the caching would need to be keyed by the input operands, or
restricted to nodes provably free of column references.

---

## 36. `lazyvec` and short-circuit evaluation

The eval dispatch signature uses `lazyvec<operand_t>` for the operand vector. Whether
this type defers evaluation of individual operands (enabling short-circuit) is not yet
confirmed from the code read in this session.

**The question**: does `logical_and` (`&&`) stop evaluating operands when it encounters
`kleen::F`? Does `logical_or` (`||`) stop at `kleen::T`? The `Xleft_` macro (tree.h
line 457) iterates all operands unconditionally — if `lazyvec` does not defer, logical
operators are always eager. This would mean evaluating `expensive_expr && false_expr`
in full even when `false_expr` is already known to be F.

**Why this matters**: in trie traversal, pruning expressions are evaluated at every
node. Short-circuit evaluation of `&&` and `||` could save significant work for complex
predicates. Confirm `lazyvec` behaviour before assuming it.

---

## 37. JOIN semantics from kleen evaluation

The claim (noted in CODEBASE_GUIDE.md planned features) is that SQL JOIN logic falls
out naturally from expression evaluation with kleen pruning, without special JOIN
implementation. The argument: a two-table cross-predicate evaluated against the
combined lattice of both tables uses the same interval-based kleen pruning as a
single-table query — the mechanics are identical; only the predicate spans both tables'
columns.

**Verified 2026-05-03.** The concrete test (in `qtl/store.h` §37 JOIN block):

```
T1 = {("A","1"), ("B","2"), ("C","3")}
T2 = {("A","x"), ("B","y"), ("C","z")}
```

Store the 9-row cross product as `[t1_key, t1_val, t2_key, t2_val]`.
Query with expression `column(0) == column(2)` (T1.key == T2.key).
Result: exactly the 3 matching rows `{("A","1","A","x"), ("B","2","B","y"),
("C","3","C","z")}`. The `test` harness (model vs store cross-validation) passes.

**Why pruning works**: `column(N)` in `tree.h` returns `V(nullptr)` (kleen::U) when
`N >= path.size()`. At depth 2 in the trie (path = `[t1_key, t1_val]`), `column(2)` is
U, so the predicate is U — the iterator descends without pruning. At depth 3
(path = `[t1_key, t1_val, t2_key]`), both operands are known: the predicate evaluates
to T or F. F-branches are pruned. For each of the 3 T1 rows, only 1 of 3 T2-key
branches is explored, not all 3 — the cross-product traversal collapses to O(|T1|)
rather than O(|T1| × |T2|) for an equi-join on a unique key.

**Implications for JOIN implementation**:
1. No new traversal or merge-join machinery is needed.
2. The store must hold the concatenated cross-product rows
   `[t1_cols..., t2_cols...]`. These can be pre-materialized (as in the test) or
   generated lazily by a nested-loop coroutine that yields T1+T2 pairs.
3. JOIN syntax reduces to: (a) parse `T1.col = T2.col` into a cross-column
   expression, (b) project the result row to the desired output columns.
4. The same kleen pruning that handles range queries on single-table columns
   handles join predicates — no special case.

**Open design question**: lazy vs materialized cross product. The test materializes
all T1×T2 pairs upfront. A lazy coroutine that generates pairs on demand would avoid
the O(|T1|×|T2|) storage cost; kleen pruning would then act as an early-termination
signal to the inner loop. This is the natural fit for the existing coroutine iterator
architecture.

---

## 38. `<=>` as the foundation for all comparison operators

Once `<=>` is implemented (returning `interval<sign>`, see §32), the six comparison
operators `<`, `>`, `==`, `!=`, `<=`, `>=` become derived: each checks whether a
specific sign value lies in the `interval<sign>` result:

```
a < b   ↔  -1 ∈ (a <=> b)
a == b  ↔   0 ∈ (a <=> b)
a > b   ↔  +1 ∈ (a <=> b)
a != b  ↔   0 ∉ (a <=> b)   (i.e. the set does not include 0)
a <= b  ↔  +1 ∉ (a <=> b)
a >= b  ↔  -1 ∉ (a <=> b)
```

Currently the six operators are implemented separately in `interval.h` with duplicated
endpoint-comparison logic. Deriving them from `<=>` would unify and simplify the
implementation. The subtraction-based approach (`sign(a - b)`) is the natural
foundation for `<=>` on numeric intervals; direct endpoint comparison would become a
performance optimisation of the general case.

This is a future refactor opportunity that also resolves the OP_TABLE/parser gap (§30):
`<=>` as a first-class OP_TABLE entry would be paired with its parse rule, and the
derived operators could remain as syntactic sugar backed by the same implementation.

---

## 39. `RLIKE` / regex match operator — design and implementation path

**Status in branches**: `dmi-000/dtree:coroutine` adds `X("RLIKE",rlike)` to `cmp_sym_`
in `expr.h` (the x3 symbol table for comparison operators). This gives the parser a token
for `RLIKE`, but no eval implementation exists (no corresponding `Xin2(rlike,...)` in
`tree.h` or `OP_TABLE` entry in `operators.h`). The stub `qtl/re_and.h` in that branch
implements regex intersection via `fork()` + `execl("re_and.py", ...)` — functional as
a proof-of-concept, not viable for production.

**The pruning problem**: `col RLIKE 'pattern'` must prune trie branches efficiently.
When evaluating at a node whose path constrains column *i* to an interval `[lo, hi]`,
the expression is U (unknown/possible) unless we can determine that no string in `[lo, hi]`
can match `'pattern'` — in which case it is F (prune). This requires computing whether
the intersection of the DFA for `[lo, hi]` (a range automaton over lexicographic order)
with the DFA for `'pattern'` is empty.

**`re_and` = regex intersection emptiness test**: given two regular expressions r0 and r1,
`re_and(r0, r1)` returns true iff `L(r0) ∩ L(r1) ≠ ∅`. The coroutine branch's
`re_and.py` performs this via a Python regex library. The right C++ approach:
- **RE2** (`re2::RE2`) supports computing DFA product construction; intersection
  emptiness can be tested by constructing the product automaton and checking reachability.
- **Alternatively**: convert the interval `[lo, hi]` to a regex (or directly to an NFA),
  then test intersection with the query pattern's NFA. The existing `re_and/` directory
  in this repo contains a C++ regex intersection library — this is likely the intended
  production implementation.

**Integration path**:
1. Add `op::rlike` to `OP_TABLE` in `operators.h`
2. Add `X("RLIKE",rlike)` (or `"~="`) to `cmp_sym_` in `expr.h`
3. Implement `Xin2(rlike, re_and)` in `tree.h`: `operand_t v0 RLIKE operand_t v1`
   evaluates by extracting the string value from v0's interval and testing it against
   the literal regex pattern in v1
4. For pruning: when v0 is an interval (not a point), call `re_and(interval_regex(v0), v1_pattern)`
   — return U if non-empty, F if empty
5. `interval_regex(interval)` converts a lexicographic string interval `[lo, hi]` to a
   regex; this is non-trivial but can be built from the prefix-tree structure of the trie

**Note on syntax**: the existing codebase uses `~=` in comments/docs as the match
operator. `RLIKE` is MySQL-compatible. Either or both can be registered in `cmp_sym_`.

---

## 40. SQL namespaces and `CREATE TABLE` — coroutine branch design

`dmi-000/dtree:coroutine` significantly extends `sql.h` with a two-level symbol table:

```cpp
map<string, map<string, expr>>     symtab;  // namespace → name → column-expr
map<string, map<string, interval>> valtab;  // namespace → name → value
```

Key additions:
- **`CREATE TABLE t (col1 double, col2 varchar, ...)`**: auto-registers aliases
  `symtab["t"]["col1"] = expr(op::column, "1")` and `symtab[""]["t.col1"] = same`.
  Also creates `symtab["t"]["*"]` as a PRINT expression over all columns.
- **`ALIAS name = expr INTO ns`** and **`SET name = val INTO ns`**: namespace-qualified
  assignment with cross-namespace flattening (`ns.name` in the global namespace).
- **Dotted names**: `id_char` extended to include `.`, so `table.column` parses as a
  single identifier looked up in `symtab[""]`.
- **`INSERT INTO table VALUES (...)`**: evaluates values in the table's namespace
  (`symtab[table]`, `valtab[table]`).

**Relation to §37 (JOIN from kleen)**: this design approaches multi-table queries from
the parser side — columns are aliased to expressions at parse time, so the evaluator
sees only column indices. The JOIN predicate (`t1.col = t2.col`) resolves to a
cross-column comparison expression before evaluation. This is consistent with the
kleen-pruning JOIN claim: the evaluator does not need to know it is doing a JOIN.

**What this branch does not have**: the `RLIKE` token is added to `cmp_sym_` but there
is no eval implementation. `CREATE TABLE` registers aliases but does not create a
`store` schema. The design is at "parser wiring" stage.

---

## 41. `shared_memory_allocator` — cross-process persistent store

`dmi-000/dtree:dmi-000-patch-2` adds `shared_memory_allocator/shared_memory_allocator.h`
(Copyright 2019 Questrel, Inc.) — a complete `std::allocator`-compatible allocator backed
by an `mmap`'d file:

- **Power-of-2 freelist**: maintains per-size-class free lists in the mapped file header,
  so allocation state persists across process restarts.
- **OFD locks** (`F_OFD_SETLKW`): uses open-file-description locks (POSIX, Linux ≥3.15)
  for safe concurrent access across multiple processes.
- **Root pointer**: the header stores a typed root pointer (`_Tp* __root`) allowing the
  mapped region to be treated as a persistent object graph.
- **Drop-in**: `shared_memory_allocator<T>` inherits `std::allocator<T>` and can be
  passed as the allocator template argument to `std::map`, `std::string`, etc.

The `dmi-000-patch-2` branch experiments with wiring this into `store.h`'s `lattice`
(the top-level trie map) and `string.h`'s string type, using
`std::basic_string<char, char_traits<char>, shared_memory_allocator<char>>` as the
key type. This work is at prototype stage (extensive `#if 0` guards, incomplete
`path_key` class).

**Future direction**: a persistent `store` backed by `shared_memory_allocator` would
allow multiple processes to read/write the trie concurrently without serialisation
overhead. The allocator infrastructure is complete; the integration work is substantial.

---

## 42. Blocks, borrowed reads and the current engine (2026-12-23)

This records what the engine does now and why. Measurements are in `tools/bench/BASELINE.md`; the plan that
led here is `PREFIX_COMPRESSION_PLAN.md`; the soundness history is in `PHASE2_PLAN.md` (C2c).

### Leaves are blocks

A leaf is a `block` (`qtl/block.h`): the leaf's rows as one `std::string` of exactly the bytes `rows::lex_t`
holds, so the saved format did not change and older databases load. Why: a row used to be a `vector` of
160-byte scalars (about 3.3 KB a row in memory against 45 B on disk); a block is the disk form. On the
200,000-row benchmark, opening a saved database went from 655 MB to 90 MB and querying from 1.4 GB to 90-155 MB
at the speed of the same code with rows (once the unrelated slowness below was fixed). Things that were
learned on the way and are easy to lose:
- Most of the time in every query was not in the leaves: `number(int)` parsed text with three regular
  expressions, and `lex::string`'s iterator found every element end with `std::regex_search`. Both are now
  direct code (the regex iterator path is kept as the test's reference). Profile before optimising.
- The machine can be busy: wall-clock timings were off by 2x once. Use CPU time and paired A/B runs.

### Rules the engine relies on

- **Reads write nothing.** Every const member of `block` only reads; the count and summary are kept current by
  the writers and computed once at adoption. (A mapped-file reader maps privately, and a read that wrote would
  turn into a page to journal.) Test: store.h §57 compares every byte of the lattice before and after
  read-only queries.
- **A query borrows a leaf.** `search_leaf` iterates a view of the block's bytes and checks `generation()`
  after each row; modifying the store while a query reads it throws `std::runtime_error`. The caller collects
  results first (SQL `DELETE` does).
- **`route()` is the single decision of which leaf holds a row**; `split_leaf` is *choose a boundary, then apply
  it* (`split_at(row, column, boundary)` is a no-op if the boundary does not divide the leaf), so a read-only
  reader can record what it learned (`store::learned_split`) and a writer apply it later.
- **No column prefixes.** Measured: 0.7% of value bytes from ranges, under the plan's 5% gate. A prefix list
  would be a format change; not planned.

### What a leaf knows about itself

`block_summary`: the row count, the fewest columns in any row, and per column the smallest and largest encoded
value among the rows that have it. Used by `search_vertex` in two ways: the leaf's path is *narrowed by those
ranges* before the predicate is judged over it (a leaf with no lower bound whose smallest value is 0 answers
`x >= 0` whole; one that holds nothing below 100 is not read for `x < 50`), and `min_columns` guards the T
verdict (a row too short for a column the predicate reads gives U however the ranges look). Ranges that are
stale and too wide only prune less; too narrow would be unsound, and the tests fail if they are. The summary is
also where SUM/AVG/VARIANCE would live (hooks are marked).

The first `sorted_rows()` rows of a block are sorted and the rest is a tail; `lower`/`upper`/`column`/`row_at`/
`cursor_at` give a port to a mapped file (or a later engine change) what it needs, `merge()` folds the tail in.
Framed rows compare as bytes in the order of their columns for any bytes (tested on the framing's own bytes), so
sorting is a plain byte comparison. The engine itself does not call `lower`/`upper` yet.

### Soundness of range evaluation

- **Unbounded ends.** A range such as `(-inf, 3)` has an end with no value, and interval `+`, `*`, `/` read that
  empty value as the number 0 (`(-inf,3)+0` came out `[0,3)`; `[3,+inf)+0` wrapped to `x<0 || x>=3`). That was
  the cause of the C2c finding that arithmetic rejected ranges with matching rows. Arithmetic with such an
  operand now answers the universal interval (a sound superset); the boundary operators return the pole. Over
  bounded ranges arithmetic was sound. store.h §50 sweeps nine expressions over bounded, half-unbounded and
  universal boxes. Arithmetic is still `opaque` in `OP_TABLE` — making it prune needs the index to have
  something to split on, which a predicate with no constants does not give.
  **Corrected 2026-12-29:** arithmetic as an operand of a comparison now prunes (section 65); the operators themselves stay `opaque` in `OP_TABLE`, because a sum has no truth value to pass up.
- **Sets of boundaries** for split candidates use `boundary_order` (value bytes, then the sign of the end),
  because `basic_boundary::operator<` is the evaluator's ordering, in which a pole is below everything and
  everything is below it — not a strict weak ordering, which `std::set` needs (§56). libc++'s hardened mode
  found it; with libstdc++ it is undefined behaviour.
- **A boundary outside a leaf's range** must not split it (§52): one child's path would equal the parent's.

### The empty value and the projective infinity

The empty value is the empty string, and in the range code it is also the projective infinity (the pole).
They must not be confused: `col > ''` and equality lookups on `''` depend on string order. So
`interval::infinity()` (what `1/0` and arithmetic with infinity return) carries a flag (`inf_`); stored values and
literals never have it. (Marking the stored value by an end sign does not work: a boundary's copy constructor
maps sign 0 to `infi`, and split hints rely on the empty value's lower end being the pole.) Decided by the owner:
- Arithmetic: `inf+-inf`, `inf*0` and `inf/inf` are the universal range; `inf` with anything else is `inf`;
  `x/inf` is 0; `x/0` is `inf` unless `x` contains 0, then universal.
- Comparison, by position: on the *left* of any comparison infinity is the lowest value, on the *right* the
  highest, so `<` and `<=` with infinity are T and `>` and `>=` are F; `inf == inf` is T. (`SPEC.md` §5.2
  in `~/tmp/spec` words this by greater and lesser side and says T for all four; that differs for `>`/`>=` and
  has not been changed.)
- `INSERT … VALUES 1/0` stores the empty value. Infinity read back from a row is the empty string.

### Numbers

Literals are recognised as text and converted by `number::sem`, so any exponent parses; `fits()` says whether
the value is representable (exponent up to 6144; nonzero values down to 1e-6175; 1e-6176 does not fit) and the statement
parser refuses one that is not (`number out of range`), because it would be stored as the overflow code or as 0.
The ceiling an application uses ("larger than anything stored") is the application's choice.
Arithmetic goes through `double`: results are correct to about 16 digits and ±1e308; past that it saturates
(`1E1000*2` is the overflow code) or loses digits (`12345678901234567+1`). An exact path (cpp_dec_float, 34
digits, only when operands exceed 15 digits or ±1e300) is a possible option; lower priority than errors,
speed and size.

### How it is tested

`make -B check` (store §37–§59, block model tests, sql statement tests); `make soak` (store against a plain
model in Kleene logic, with the whole-leaf shortcut switched on and off at random; `--mixed`); `make harden`
(ASan + UBSan + the library's checks); the conformance cases in `~/tmp/spec`. Every test that guards a
fix was also run against the code without the fix and fails there; several soak and block controls break the
code on purpose (a short-row check, a split guard, an off-by-one move) and are caught within the first trial.
Not covered: Linux/libstdc++ by the author (another party runs it), tables beyond a few hundred rows in the
soak, and arithmetic/MATCH/NOT predicates in the soak.

### Known gaps

- Rendered expressions do not read back (literals and columns do not keep their kind).
- Explicit `(std::string)` casts of a `lex::string` still decode (a named `decode()` was suggested).
- `MATCH`-only queries never split the index (MATCH gives no hints).
- The old iterator engine is fenced behind `DTREE_LEGACY_ITERATOR` and no longer compiles.
- A single delete is linear in the leaf (batch delete is one pass); using the sorted part would fix lookups.


## 43. Functions over ranges: `range_exact` (2026-12-24)

**What changed.** A comparison whose operand is a call of FLOOR, CEIL, TRUNC or ROUND can now be evaluated over a
leaf's column ranges, so leaves that cannot hold a match are skipped. Before, every function call was opaque: the
range form (`optree::to_range_form`) turned it into "unknown". The switch is the per-function flag `range_exact`
in `functab` (tree.h), set on those four only. `op::function` itself stays `opaque` in OP_TABLE: PRINT, ISNULL and
NUMERIC_TO_STRING answer for the range, not for the values in it, and must never be evaluated that way.

**What the flag promises.** Called with a range, the function returns a range that holds its answer for every value
in it (never too narrow). A too-wide answer only prunes less.

**The trap (found by test, not by thought).** Numbers and strings share the byte space; a string is not tagged. Byte
order equals numeric order only among well-formed numbers, so a range whose end is a string says nothing about the
numbers between its ends, and rounding such an end as if it were a number loses rows. `rounded` therefore asks
`lex::is_canonical_number` of both ends: a point that is not a number is unknown, a range with such an end is the
universal range. `tests/interval.h` `rounded_tests` (mixed ends) fails without that guard (13M number points checked,
about 50,000 ranges with a non-number end); store §45b alone did NOT catch its removal, so it is not the evidence.
The decoder `sem(string)` is total (2026-12-25): any bytes decode to something. It used to throw `std::out_of_range`
(the mantissa `std::string(s,pos)` of a value shorter than its prefix claims; the p255 prefix digits were already read as 0),
assert on a NUL byte (`string::operator-`), step before the start of the schema for an unknown prefix, and, once the
NUL assert was avoided, recurse forever on a leading NUL. (An earlier note here said it read past the end of a short
string; that was wrong: it threw.) `is_canonical_number` asks whether the bytes are what a number is written as: it
decodes, encodes the magnitude, and compares (the complement for negatives is done there, not by the library). Fuzzed with 400,000 random byte strings; every number the library writes
(about 250,000, including the extremes) is accepted.

**ABS (added later the same day).** `interval::absolute` replaces the old `abs` for the function: |x| falls then rises
across 0, so a range with lo < 0 < hi answers [0, max(-lo, hi)]; same guards as `rounded` (unbounded, wrapped or non-number
ends say nothing). Tested on every eighth for every pair and kind of ends, and in the mixed-ends test; the control (a
zero-crossing answer without the negative side) fails. Split hints isolate +c and -c. `ABS(col) > c` now prunes.

**Not done (and why).** `hints()` (split boundaries) and `covered_columns()` (whole-leaf accept) ignore functions:
`FLOOR(x)==0` giving the split hint `0 <= x < 1` is a separate soundness argument.

**Measured (`tools/bench/rounded.cpp`, 200,000 rows of numbers, 300 queries `FLOOR(col0) == k`, CPU time).**
Function ranges off (every call opaque, no split hints): 119.8 s, 60,000,000 rows evaluated, 0 vertices pruned.
On: 4.4 s, 2,172,996 rows evaluated, 5,118 vertices pruned; 59,812 answers and the same checksum in both. About 27x.
The range answer alone would have bought nothing here: a freshly loaded table is one leaf, and a leaf is only split
where a query's split hints say. So `hints()` now isolates the integers around the constant for `f(column) <op>
constant` with a range-exact f (hints choose where to split and cannot change an answer). `qtl::use_function_ranges`
switches both off for measuring.

## 44. Dates are ISO 8601 strings (2026-12-25)

A date is not a type. It is a string in a canonical form whose byte order is chronological order, so `d >= '2026-01-01'`
already works, with range pruning, through string order. Canonical date `YYYY-MM-DD`; canonical datetime
`YYYY-MM-DDThh:mm:ss[.f...]` in UTC (years 0000..9999, proleptic Gregorian, fraction 1..9 digits with no trailing 0).
**No trailing `Z`**: with it string order breaks, `..:00.55Z` sorting before `..:00.5Z` ('5' < 'Z'); UTC is implied, an input
with an offset is converted to UTC, an input with none is taken to be UTC. A date sorts before the datetimes of its day.

`qtl/date.h` (`canonical_date`, day numbers by Hinnant's algorithm; self-testing: every day 0000-01-01..9999-12-31 round
trips, calendar and offset cases, 20,000 random canonical texts are fixed points and in chronological order, and each of the
four deliberate bugs - offset sign, trailing Z, leap rule, trailing zeros - fails the test). SQL functions (functab):
`DATE(s)` canonical form or unknown; `DATE_TO_DAYS(d)` days since 1970-01-01 of the date part; `DAYS_TO_DATE(n)` the date n
days after 1970-01-01 (unknown for a non-integer or outside the years). Date arithmetic is `DAYS_TO_DATE(DATE_TO_DAYS(d)+30)`.
None is range_exact: a non-canonical input is not in order with its output. A comparison with a constant `DATE(...)` prunes
through string order as it is. A string that is not a date sorts by bytes like any string (above every date when it starts
with a letter). Rejected: week and ordinal dates, lowercase t/z, 24:00, leap seconds, a day the month lacks, text after the end.

## 45. A fast sorted split keeps column 0 exact (2026-12-25)

Found by Chris's review of `c2f7ea9`: store 55's one-column prefix query evaluated 2,699 rows on its fourth pass where
`c412b45` (before the fast split) evaluated 0. The fast split (`split_sorted_column0`) gave each half the parent's whole
summary, so a leaf holding the single value `w5` of column 0 had a range wider than `[w5, w5]`, no longer looked like a point
range, and the whole-leaf shortcut (return the rows without evaluating them) was lost. Now column 0 of each half is exact: the
sorted part is ordered by column 0, so a run's smallest and largest values are those of its first and last rows that have the
column (O(1)), and each tail row's column 0 is read anyway to place it. The other columns still inherit the parent's range
(wider, never narrower; they would need a pass over every row). Cost: none measurable (paired, 200,000 rows: 0.23-0.28 ms
before, 0.24-0.28 ms after). Tests: the block model test now requires column 0 to be EXACT in both halves (fails with the
inherited range and with the tail left out; the second also loses rows in store 46, which is what too-narrow ranges do);
store 55 asserts a one-column prefix evaluates 0 rows once learned.

## 46. One-sided ranges through the monotone functions (2026-12-25)

`FLOOR(x::x > 5)` answered "anything" (the universal range), which is safe but gives pruning nothing when a leaf's path range
is a ray. Now a range with ONE unbounded end keeps it: the functions never decrease, so `x >= v` gives `f(x) >= f(v)` (a ray
`[f(v), +unbounded)`), and `x <= v` gives `(-unbounded, f(v)]`. ABS of a ray is unbounded above, from `0` if the ray reaches
across zero and from `|v|` otherwise (`[v,+inf)`: 0 if v<0, else v; `(-inf,v]`: 0 if v>0, else -v). A bounded end that is not a
number, both ends unbounded, a range that wraps through infinity, and the universal range still answer universal. Tests: every
ray with a bounded end of -6..6 by eighths, open and closed, on both sides, for the five functions, against 943,810 points
(eighths and huge numbers up to 1e6000); the answer must stay one-sided and hold f(p); controls (the bounded end rounded the
wrong way, ABS starting at |v| when v < 0) fail. (A control that makes the answer too WIDE does not fail, correctly.)
Benchmark (rounded.cpp): rows evaluated 2,172,996 -> 2,108,918, same answers; vertices pruned halves (parents pruned instead of
children, so the count of pruned vertices is not a measure of work).

## 47. POWER (2026-12-25)

The `^` operator is in OP_TABLE but the grammar has no rule for it, so it cannot be parsed. `POWER(x, y)` is a function (functab), by
double arithmetic like every other arithmetic here (about 16 digits; a result beyond about 1e308 is the overflow code, so
`POWER(10,400) > 1e308` is true). Unknown when an argument is not a single number or is not the encoding of one (note that a
short string such as 'a' IS the encoding of some number: strings carry no type tag), for a negative base with a fractional
exponent (std::pow gives NaN; the explicit test is documentation), and for a range argument. `0^0` is 1; `0` to a negative power is
the projective infinity (as 1/0 is). Not range_exact: not monotone in either argument over its whole domain. An exact integer power
(digit-string arithmetic) and interval versions for the monotone cases (x^n for n even, x >= 0) are possible later.

## 48. Aggregates: summaries as a cache that queries ask for (design, 2026-12-26; nothing built yet)

**Two kinds of per-node summary.** Smallest and largest do not depend on what the bytes mean (byte order is value order by design);
they are kept for every leaf and are always valid. Count, sum, average and variance depend on the interpretation, and a query that
asks for one asserts that the column's values are numbers (or whatever the statistic needs). If they are not, the answer is the
program's undefined behaviour, as multiplying bytes that are not numbers is.

**The query is the hint.** Split hints already work this way (a query says which boundaries are worth keeping). The same mechanism
carries "this query wants these statistics of this column, read as numbers", and the engine keeps them per node as a cache.
- Cache key: (column, interpretation, statistic). A sum computed under "numbers" must never answer a query that reads the column
  another way.
- Statistics are mergeable: count, mean and the sum of squared deviations (Chan's combination), not a raw sum of squares, which
  loses precision by cancellation. An interior node keeps the combination of its children, so a query whose region a subtree covers
  entirely is answered without visiting its leaves (the whole-leaf shortcut, one level up; `leaves_accepted` today).
- Rows without the column are skipped (as for smallest and largest). A stored empty value is counted if it matches the query (owner).
- Writes drop a leaf's cached statistics; the next query that wants them recomputes them. Incremental maintenance is a later step.
  The summaries are in memory only (block_summary is not saved).
- Reading writes nothing: a read-only mapped store cannot fill the cache, so it records what it would have kept (as `learned_split`
  does for splits).
- Open (owner): is a sum exact decimal arithmetic or double?

**Empty sets (owner, 2026-12-26).** `AVG` over no rows is `0/0`, which is unknown: the engine's arithmetic already makes `x/0` the
projective infinity unless `x` contains 0, and `0/0` the universal range, so `AVG = SUM / COUNT` needs no special case, and neither do
variance or standard deviation. `COUNT` of nothing is 0 and `SUM` of nothing is 0 (what `0/0` presumes). Suggested, not decided:
`MIN`/`MAX` of nothing is the universal range too, and `ISNULL` is true for it (today it is true for a missing value only).
**Superseded 2026-12-26 (owner's proposal, which I think is better):** `MIN` of nothing is `(∞,-)` and `MAX` of nothing is `(∞,+)`, the
two ends of the order (the boundary just below and just above the projective infinity). They are the identities of min and max, so
the aggregates merge: an empty leaf contributes the identity and `MIN(A∪B) = MIN(MIN A, MIN B)` holds with no special case for empty
leaves (a universal answer would poison every merge). Unlike the overflow codes of §49 they are above/below EVERY value including
strings (`\xff\xff\xff\xff` sorts above the positive overflow code). Consequences: `MIN(empty) > 5` is true and `MAX(empty) > 5`
false (vacuous truth, where SQL has NULL); `ISNULL` is false, and `COUNT` tells whether there was anything; `AVG` of nothing stays 0/0.
Open: how an end-of-order boundary is carried as a value (a boundary is not a point), and what storing or printing it gives (the
`MAX` one would be the stored empty value, the lowest; the `MIN` one has no stored form). To be tested before it is built.
Still open: the SQL syntax (`SELECT AVG(col) ...`, `GROUP BY`).

## 49. Storing infinity: which one to use (owner, 2026-12-26; checked by running it)

A stored projective infinity is the empty value, so it orders as the LOWEST value: below every number, and below the negative
overflow code too. Treat it as a negative affine infinity. Tested: with 5, 100, a stored `1/0`, and the positive and negative
overflow codes, `col1 > 50` returns 100 and the positive code; `col1 < 50` returns 5, the stored `1/0` and the negative code;
`col1 < -1e300` returns the stored `1/0` and the negative code; `col1 == 1/0` returns nothing (the computed infinity carries a
flag the stored empty value does not; find stored ones with `col1 == ''`).
So tell users:
- For a BOUND or an IDENTITY (valid-until, a price cap, a quota, a running minimum or maximum, an upper fence of a scan), store a
  SIGNED infinity: the overflow codes (`\xff\xff` above every number, `\x01\x01` below every number; `lex::number("inf")` in C++,
  `POWER(10,400)` in SQL until there is a literal). They already order correctly, so `x >= lo AND x <= hi` needs no case for a missing
  bound.
- For a value whose sign is meaningless (a ratio with a zero denominator, the slope of a vertical line), store the unsigned
  projective infinity as the empty value, and read it as infinity by context (as everything here is read by context).
- Position-dependent behaviour (the computed infinity is lowest on the left of a comparison and highest on the right) is a property
  of EVALUATION. Stored values are bytes with a total order.
Possible convenience, not built: an `inf` / `-inf` literal in SQL (the number recogniser refuses a literal beyond the range today).

## 50. PACK: the spike (2026-12-26; tools/spikes/pack_spike.cpp)

Question: can a pack of scalars be one scalar whose byte order is the lexicographic order of its components? Design tried: the
pack's content is `lex::vector<lex::scalar>`'s own framing (each component's encoding followed by its terminator); that content is
the CONTENT of a string scalar (`lex::scalar(std::string(content))`), so the library's string escaping makes it safe inside a column.
Results (all hold): (A) the wrapped value's byte order equals the lexicographic order of the components on 300,000 pairs (45,524
equal; 160,623 where one is a prefix of the other; components include numbers, strings with NUL, \x01, \x7e, \x7d, \xff, the empty
string and the column terminator itself as content); (B) the engine's own `<`, `>`, `==` on two such scalars agree; (C) all
100,000 packs unpack, through the library's reader, to the same components; (E) 3,000 packs stored as one column of rows in a block
sort in component order after merge; (D) the library's reader took 300,000 arbitrary byte strings (NUL, \x01, \x7e, \x7d heavy)
without a throw or abort. D is a random sample, not a proof. So the principle "a packed value is an ordinary scalar" holds: order,
equality, hashing and storage fall out with no special case.
Two traps found on the way (both mine): `lex::vector<lex::scalar> v{lex::raw(x)}` picks the initializer_list constructor and builds a
vector of ONE element; `T v(U(x))` is a function declaration (most vexing parse). Use `auto v = lex::vector<lex::scalar>(lex::raw(x));`.
Next: `PACK(a, b, ...)` / `UNPACK(p, i)` in functab (a non-pack is unknown), the range version (the enclosure
[pack(lows), pack(highs)], exact when all but the last component are points) with the usual random-range soundness test, then
multi-column hash-join keys, `GROUP BY` and `DISTINCT`.


## 51. PACK: framing cost, flattening, the hull (2026-12-26; tools/spikes/pack_overhead.cpp, pack_flatten_spike.cpp)

**Cost of the wrapper (§50).** The wrapped scalar is the vector framing plus ONE byte per NUL byte in the content: each inner terminator
`\0\x7e` has one NUL, which the outer string escapes. Measured over 20,000 random packs per kind: +2 B for 2 components, +3 B for 3
(+10% to +29%, 12-16% for realistic words/numbers/dates); random bytes add only +0.06 B. The vector framing itself equals the same
components as separate columns (each carries the same 2-byte terminator), so the wrapper is the only extra.
**Why no untagged framing avoids it for a dynamic pack:** the bytes `e1 T1 e2 T1 T2` (one pack) and `e1 T1 e2 T1` (two columns) differ
only at the end, so a reader that finds a column's end without a type cannot tell them apart; the terminator must start with NUL (to sort
a shorter value first), so a nested NUL is escaped. Free nesting exists only with a static type (`lex::tuple`, the scalar/row/leaf depths
in block.h). Writer knowledge is not enough; the reader of a stored column would need it.

**Flattening and non-flattening (spike F).** One pack value, two ways to store it: as adjacent columns (flat) or as one wrapped scalar.
Rows stored both ways in real blocks, with an id column after the pack, sort the same in 20 of 20 runs of 600 rows for fixed arity 1, 2
and 3, and in 0 of 20 runs when the arity varies from 0 to 3 (the following column leaks into the comparison when the arity varies; a
nested pack also loses its grouping when flattened). Each stored form also sorted as its own model said. So: flatten is correct for a
fixed arity; wrap is needed for nesting and for a variable arity.

**The evaluator takes the wrapped form (source reading, not a measured spike).** The expression value type is `qtl::interval` (a
`basic_interval<lex::number>`), and every function is `std::function<operand_t(const std::vector<operand_t>&)>` in `functab`. A row-valued
pack would be a new value kind through `operation<V>`, `interval`, the range code and `store.h` §45. A wrapped pack is an interval of
string scalars: no new kind. So the wrapped scalar is the VALUE inside the evaluator, and flattening belongs at the boundary that stores
or returns it (a `PACK(...)` item of a select list expanding to its arguments syntactically, `UNPACK` over a stored wrapped column).
This sharpens the earlier idea of a row-valued pack: that is the right concept for storage, the wrapper is the right one for evaluation.

**The hull (spike H).** Over 2,000 random component-range boxes (1,061 with every component but the last a point), 120,000 random packs:
packs inside the box but outside `[pack(lows), pack(highs)]`: 0 (sound). Packs inside the hull but outside the box: 9,174, none of them in
boxes whose prefix components are points (exact there). A pool with duplicate values broke my first exactness count (a test bug: the
box test must compare encoded values, not indices); fixed before the numbers above. Controls: the variable-arity runs show F can fail,
and the 9,174 wider-hull packs show H's membership tests are exercised both ways.

Not covered: nested packs, hash-join/GROUP BY use, the select-list rewrite, `UNPACK` on flattened columns (needs the start column known
from the query), pack of ranges whose component encodings are prefixes of each other beyond the specials the pool holds.

## 53. Ideas noted, not built (2026-12-26)

**A range enclosure for NUMERIC_TO_STRING (the owner's idea).** Where the text order follows the number order (same sign, same number of
integer digits, plain notation: `decimal_text` switches to d.ddde±n at about 1e34 and 1e-7), the texts of all numbers in a range lie
between the endpoint texts, so the answer can be the string range [text(lo), text(hi)] (any string between two strings shares their
common prefix); for negatives the common `-` leaves the rest of the strings in their own order, so the range is "-"+text(smaller
magnitude) to "-"+text(larger magnitude). A range across digit counts or zero splits into such pieces and answers the hull; a piece in
exponent form or an end that is not a canonical number answers universal. It would let `NUMERIC_TO_STRING(col) == '1234'` skip leaves.
Conflict: today a range argument returns ONE string describing the range (`1 <= x::x < 3`, the print path, sql.h wraps result columns in
it), which is why the function is not range_exact; the enclosure would replace that, or the print path needs its own name. Test, when
built: ranges with ends in eighths from -6 to 6 and across 9/10 and 99/100, against the text of every point inside, with a too-narrow
control that must fail.

**Hints to `stringify()` for the preferred form of output.** `tree::stringify()` takes no arguments and the leaf printer sees only the
bytes of a literal, which it prints as encoded bytes (`"\x8c"_s`). A canonical-number literal could be printed as its decimal text
(parsing it back gives the same bytes), but a string that happens to be a canonical number (`'a'`) would print as a number. Either a
stream flag in `ios_base::fmtflags` (global) or a hint argument per column or subtree (number, string, date, pack), inferred from the
expression (a literal under `+`, `ROUND`, `POWER` is a number; under `DATE`, a string). Defaults unchanged, so existing tests that compare
`stringify` output need no new expected strings unless a caller asks. NUMERIC_TO_STRING would then be, in effect, a hint to the printer.
Not tested.

**Ranges outside the evaluator (potential, nothing requested).** Ranges already live in the engine beyond the evaluator: each leaf's
`block_summary` ranges, a query's path ranges as the cache's keys, the band join's pre-split ranges. First-class range VALUES would
serve: interval-valued attributes (bookings, validity periods, address ranges, version ranges, genomic spans) with overlap and
containment queries; uncertain values (the universal range as "unknown", consistent with AVG of nothing); aggregate results (MIN/MAX,
the column's range, the hull of a pack's components); and a bounds calculator (`1/(x::x)`, `FLOOR(x::x)`; the `interval` operator and
the range printing of NUMERIC_TO_STRING suggest this works in expression tests, not checked through SQL). There is no way today to take
a range apart (`LOWER`/`UPPER` and an open/closed reader would be two functions, never range_exact). Design point: scalars are totally
ordered and ranges are not, so a stored range would be a tuple (pack of lo, hi, flags) whose sort order is only an index key; overlap
and containment would prune through per-leaf aggregates (the largest upper end per leaf, §48), not through the sort. Not built; no
requirement yet.

**Type mistakes, a lint, and string operators (owner's discussion, 2026-12-26; nothing built).** Arithmetic on a string is not refused
by the engine (`'12'+1` prints `"32"`, `'a'+1` prints `"d"`: the bytes are read as a number encoding), which is right for a program that
means it (fast inverse square root) and wrong for a mistake. The mistake can be caught ABOVE the engine, in the SQL layer, and as a
warning, not an error: (a) at parse time when an operand is a string literal under an arithmetic operator (suggest
`NUMERIC_TO_STRING(STRING_TO_NUMBER('12')+1)` when `'13'` was expected); (b) for `col2+1`, from declared column types where CREATE TABLE
gave them (the create clause already records `is_numeric`), or from inferred usage (a column used under `+` and under `DATE` is a
conflict), which needs a table of function signatures (kinds: number, string, any) in `functab`; the same kinds would serve the
`stringify` hints and the NUMERIC_TO_STRING enclosure above. A lint is a program over the statements, not a change to the engine
(interpretation is up to the program). Lower priority than the whole-leaf shortcut for COUNT.
String concatenation: `||` is taken (logical or) and `+` is the temptation; `&` is free (the bit-and is commented out in OP_TABLE) but
reads like `&&`; `.` clashes with `table.column`. `++` (Haskell, Erlang, Elm append) is free in the grammar (no unary plus exists, so
`a++b` is not a valid `a+(+b)` today); it would bind looser than `+`. The vector framing makes concatenation of two packs' content the
pack of all the components, so one operator would append strings AND lists. Candidates for notation beyond that, by ubiquity in
predicates: concatenation, MATCH/SEARCH (exist), prefix test (a range, so it can prune); the rest as functions (SUBSTR/slice, REPLACE,
FORMAT with a pack of arguments, UPPER/LOWER, LENGTH, TRIM).

## 54. COUNT: aggregates, distinct rows, counting a leaf without reading it (2026-12-26)

**Aggregates in a select list.** `COUNT(*)`, `COUNT()` and `COUNT(x)` in a single-table SELECT (no GROUP BY, no join yet). An aggregate is a
per-row function in `functab` (COUNT: 1, or 0 when its argument is unknown) and the select layer folds the per-row values by summing; `COUNT(*)`
parses as an empty argument list (`args_rule` in expr.h). Every item of the list must be an aggregate (mixing needs GROUP BY: refused with an
error). My first version pulled the argument out of the call node and evaluated it separately; that gave wrong answers for functions of strings
(`COUNT(STRING_TO_NUMBER(col2))` was 0) and a crash for `COUNT(col1 > 0)`. I did not find the cause (converting a branch of the tree into an
expression); the per-row function avoids it, and sql.h's COUNT tests cover both cases. Treat the cause as unexplained.

**Finding: the store may hold a row twice.** `INSERT` does not refuse a row that is already there (`lval::operator=` calls `block::insert`
unconditionally), `DELETE` removes every copy, and a query shows each row once (`dedup_search` keeps a set of the encoded rows it has returned).
Owner's decision: COUNT is the number of DIFFERENT rows, as SELECT shows them. A leaf's size is then not its count.

**Counting a leaf without reading it (the hook that was commented in `search_vertex`).** `block` keeps `sorted_distinct_`: merge() checks the merged
order for equal neighbours, splits copy the flag (a subset of different rows is different), insert and erase leave it alone. `block::distinct_rows()`
answers without reading a column or writing: the sorted part counts as its size when the flag holds, the tail rows are sorted as views, counted
once and only if the sorted part lacks them; nothing when the sorted part may hold a row twice. In `search_vertex`, while a `count_sink` is set
(`lval::count_rows()`), a leaf the predicate covers (store §54), or any leaf when there is no predicate, adds `distinct_rows()` to the sink and is not
read; a leaf that cannot say is read as before. A leaf reached by a second path is skipped in sink mode (the lattice is a DAG on paper). SQL:
`COUNT(*)` alone uses it; `COUNT(x)` and expressions read rows (extending it needs the column's presence per leaf: `min_columns`).
Tests: block.h (distinct_rows against a model over 2,762 blocks, 1,523 answered, 900 held a row twice, 0 wrong), store.h §45d (count_rows equals
a row-by-row count and a model, rows stored once and up to three times, no predicate, 35 predicates, prefix handles, 4 passes while the store splits;
thousands of leaves counted whole), sql.h (COUNT against a model over a 400-row table that has split, rows inserted twice).
Controls: `distinct_rows` returning the stored count (copies included) fails the block test (27 wrong) and §45d (2,666 against 2,521 for the
no-predicate count). The control that drops the "reached by a second path" skip does NOT fail: no test reaches a leaf by two paths (the
`confluence` comment says the DAG sharing is not complete), so that guard is untested; it is kept because it is cheap and `dedup_search` was
written for it.
Caveat for tests: `store::root` is ONE static lattice shared by every store in the process, so a section's rows are in view of every later
section (the §45d "all rows" set includes strings, packs and rows stored twice from earlier sections); compare with a model made from the same
view, as §45b does.

**Idea (owner, mid-turn): store everything with a distinct operator (the store as an ordered SET).** Insert of a row already present does nothing.
Then COUNT of a leaf is its size always, `sorted_distinct_` is only for old files, `dedup_search` no longer needs a set of every row it returns
(its own comment says that defeats streaming; a set of visited leaves, as many as leaves, would do), DELETE is unchanged, and a bag is a program-level
choice (a row id or count column). Cost: the insert needs a membership test; the sorted part is a binary search, the unsorted tail is not (a linear
scan is up to a quarter of the leaf), so a hash index over the tail's offsets, dropped at merge, would be needed; old files may hold copies (merge
would drop them); and the transaction journal in blockport2 must not journal an insert that does nothing. To measure before deciding.

## 55. SUM and AVG (2026-12-26)

`SELECT SUM(x), AVG(x), COUNT(*) ... [WHERE ...]` (single table, all items aggregates, as in section 54). An aggregate is a per-row function in
`functab` plus a finish in `sql.h` (`aggregate_table()`); the select layer evaluates the whole call node for every row (never an extracted
argument: section 54), adds the values that are not unknown and counts them, so the state is the pair (sum, number added), and the finish
turns it into a value: COUNT the sum of its 1s and 0s, SUM the sum (0 of nothing), AVG `interval(sum) / interval(added)` by the engine's own
division, so AVG of nothing is 0/0, the universal range, with no special case (section 48), and no NaN is ever built (a C++ double 0.0/0.0 would be
one, and a NaN in `lex::number` breaks the ordering, AGENTS gotcha 1). The per-row SUM and AVG return the argument only when it is a canonical
number point; a string, a missing column and an unknown value are skipped and are not in the divisor, so AVG is the sum over the values added,
not over the rows or over COUNT(x). Strings carry no tag: a one-character string such as 'x' IS the encoding of some number and is added as one
(the test uses a string that is not). A row stored twice is one row, as for COUNT. SUM() and AVG() with no argument are refused. The state is
double: that is where higher precision plugs in later (a compensated pair, or exact decimal, as part of the interpretation; section 48).
Not built: sums in `block_summary` (a leaf's sum without reading it), a registry `merge` (trivial for this state, left until something merges),
aggregates in the join SELECT, MIN and MAX (identities `(inf,-)` and `(inf,+)`, section 48: how an end-of-order boundary is carried as a value is
to be tested first), GROUP BY.
Tests (sql.h): a table with a string, a missing column and a stored duplicate; WHERE; an expression argument; several aggregates in one pass;
nothing selected; only a string; SUM() refused; a 300-row table that has split, with values in eighths so every sum is exact in any order,
against a model for 8 thresholds. Controls, each failing the checks it should: SUM not skipping non-numbers (3 checks), AVG divided in C++ doubles
(the empty and all-string cases and 2 cases of the larger table), AVG counting strings in its divisor (3 checks).
Not a cause but worth knowing: three of my statement-test failures during this step were my own data (a one-character string that is a number;
a helper that counted an echoed WHERE line); the tests that fail should be read before the code.

## 56. MIN and MAX; the identity is the projective infinity (2026-12-26; tools/spikes/end_of_order_spike.cpp)

**The question** (section 48, the owner's proposal): MIN of nothing is `(inf,-)`, the end of the order above every value, and MAX of nothing is
`(inf,+)`, the end below every value, the identities of min and max. How is an end of the order carried as a value? The spike printed and
compared the candidates against 5, a string, and the empty value:
- both ends `(inf,-)`: the universal interval (`is_universal`): every comparison is U. Unusable as a value.
- both ends `(inf,+)`: prints `( TRUE )`, is below 5 and 'zzz' but ABOVE the stored empty value, so `max` of it and `''` would be it, not `''`:
  not an exact identity.
- the number overflow codes (`\xff\xff`, `\1\1`): points that sort correctly against numbers, but strings can be above `\xff\xff`.
- `interval::infinity()`, the computed projective infinity: prints `""_s`, a point; as the left operand of a comparison it is the lowest (`inf < 5`
  T), and as the right operand the highest (section 49's position rule). It is the single point at infinity seen from either side, which is what
  `(inf,-)` and `(inf,+)` are, so ONE value is the identity of both: `min(x, inf)` is x and `max(inf, x)` is x. That is what MIN and MAX of
  nothing return. (Printed, MIN of nothing and MAX of nothing look the same, `""_s`; the stored empty value prints the same way.)

**MIN and MAX of a column are byte order** (the owner: the smallest and largest do not depend on the implementation): the per-row function in
`functab` returns the argument when it is a single value, else unknown (a missing column; the computed infinity, which is not a value to
compare); the select layer keeps the smallest or largest ENCODED value. Numbers compare by their value because the encoding orders them; strings
by their bytes (a string that begins another is the larger); a column of both by bytes, so a string is below a positive number. No number is read
or converted. The stored empty value is the lowest value, as everywhere (section 49). Comparison by the decoded double would not do: strings
that differ only after the double's digits compare equal (control c below).
Tests (sql.h): numbers with a missing column, a column every row has, strings, a string and a number, long strings that differ only at the end,
WHERE, an expression argument, several aggregates, nothing selected, only unknown values, MIN() refused, and a 300-row table that has split
against a model. Controls, each failing the checks it should: MIN keeping the larger (6+ checks), the answer for nothing being the universal
range (3 checks), comparison by the decoded double (the long-strings check; it passed before that check existed: the first set of strings could
not tell the two apart, which is why the check was added).
Not built: MIN and MAX from a leaf's `column_range` without reading its rows (the summary holds exactly the smallest and largest encoded value of
a column, but a covered leaf must also have every row carry the column; the same condition as COUNT(col)), aggregates in the join SELECT, GROUP BY.

## 57. Warnings that pointed at defects (2026-12-27)

`-Wall -Wextra` on our headers (Boost excluded with `-isystem`) gives about 230 warnings; almost all are unused parameters, signed/unsigned index
comparisons and dead fields. Three kinds were read: `-Winfinite-recursion` (6) and `-Wreorder-ctor` (7) in full, `-Wsign-compare` (33) by sampling.
`-Winfinite-recursion` found three real defects, each a function that called itself and ran the stack out, each confirmed by calling it (exit 139) and
none reached by a test or, as far as a search showed, by the code:
- `number.h`, `lex::scalar`'s comparison macro: the form `operator o(const base_t &s, const scalar &n)` returned `static_cast<base_t>(s) o n`, the same
  overload again (a copy of the scalar-first form without swapping the cast). `number == scalar`, `!=`, `<` and `<=` crashed; `>` and `>=` are commented out.
  Now `s o static_cast<base_t>(n)`.
- `number.h`, the namespace-level `_string(const lex::number&)` called `_string(n._this)`, which found itself again through the implicit conversion. Now
  `lex::string::_string(n._this)`.
- `lattice.h`, `parts::operator lex_t()` did `ret = *this`, which converted back through the same operator. Now `lex_t(static_cast<const base_t &>(*this))`, as `splits` does.
Regression tests that crashed before the fixes: number.h `number_scalar_comparison_tests` (729 pairs in both orders, and `lex::_string`), store.h section 45e (`parts`).
Read and found harmless: the seven constructor-order warnings (no initializer reads a member that is not yet constructed; the one at store.h:1917 was judged from the
warning, not read); the two `-Wdeprecated-copy` ones (`tree`'s copy constructor does what the implicit assignment does; `basic_boundary`'s normalises a zero sign and
assignment would not, a problem only if a boundary with a zero sign is ever assigned, none seen); the signed/unsigned ones sampled (indexes that cannot be negative),
except `path.h:61` `while(size() <= s.d)`, which would grow without end for a negative column. Not done: the 160 unused-parameter/variable/function warnings; the
`-isystem` change to the makefile (it takes the default build from four warnings to one, the `operator"" _r` spelling in out.h); `-Wall` in the normal build.
Lesson: a warning that says "all paths call itself" was worth reading before anything else; two of the three sat in copy-pasted operator macros.

## 58. GROUP BY and DISTINCT (2026-12-27)

`SELECT items FROM t [WHERE cond] [GROUP BY k1, k2, ...]` and `SELECT DISTINCT items FROM t [WHERE cond]` (single table; refused in the join SELECT, which has no
aggregates either). GROUP BY is the operator on lists of sections 48 and 54: the rows that satisfy WHERE are split by the key list and each group is folded as an
aggregate list is (COUNT, SUM, AVG, MIN, MAX share one state per group). DISTINCT is GROUP BY every item, so it needs no code of its own (it refuses an aggregate).
- **Order.** Groups come out in the order of their keys, the engine's byte order (a `std::map` on the framed key; no sort step). It is part of the semantics: a
  group whose key is unknown comes first; strings sort below positive numbers, as everywhere (MIN and MAX, section 56).
- **The key is framed.** Each key expression contributes two scalars, a flag (0 unknown, 1 known) and the value, framed by `lex::vector` as PACK frames its
  components, so ('a','bc') and ('ab','c') are different groups, and an unknown key is a group of its own, not the stored empty value. A key that is the computed
  infinity is unknown too.
- **What a select list may hold.** With GROUP BY a plain item must be one of the key expressions (the same text); anything else is an error ("is neither an aggregate
  nor in GROUP BY"), not a value from some row. With no aggregate it is DISTINCT. Without GROUP BY every item must be an aggregate and there is ONE result row, even
  for no rows; with GROUP BY, no rows is no result rows. `SELECT COUNT(*) ... GROUP BY k` is one count per group; the COUNT(*) leaf shortcut of section 54 is for the
  ungrouped query only. An empty GROUP BY is an error.
- **Rows stored twice are one row** (the rows the query sees are distinct, section 54), so a count per group is a count of different rows.
Grammar: `KW("GROUP") > KW("BY") > list_rule` after WHERE (`KW` now defined before `select_clause`, so GROUP is a keyword and not the start of a name); the join rule,
which is tried first, backtracks on it. The body of the SELECT rule is `run_select(list, from, where, group)`, called by the SELECT rule and by SELECT DISTINCT.
Tests (sql.h): a count, SUM and AVG, MIN and MAX per key, only aggregates (one row per key, not one total), no aggregate, WHERE, an expression key (FLOOR(col1 / 2)),
an unknown key, nothing selected, a plain item that is not a key, an empty GROUP BY, keys that join to the same bytes, the whole key against its first column, and a
300-row table that has split against a model (count, SUM, MIN, MAX per key; totals; DISTINCT); DISTINCT of one column, two columns, an unknown value, rows stored twice,
WHERE, an expression, an aggregate refused. Controls, each failing the check it targets: the COUNT(*) fast path not gated on GROUP BY, the key being its first
expression only, the key components joined without framing, a row with an unknown key dropped, DISTINCT without grouping. Two of my first controls were not controls
(one crashed on a printed key that was not there; one regrouped the unknown rows the same way): a control that passes or crashes for another reason proves nothing.
Not built: HAVING, ORDER BY (the order is the key order), GROUP BY or aggregates in the join SELECT, a per-group shortcut from leaf summaries (a group key that is a
prefix of the row order would stream, one run of adjacent rows per group, and a covered leaf of one key could add its count), GROUP BY of a computed infinity as a value.

**Advisory column declarations for a lint (owner's idea, 2026-12-27; nothing built).** A type alone does not say that a number is not a quantity (an id, a zip code,
a phone number): a per-column hint names OPERATOR CLASSES the column is not for: `arithmetic` (+ - * /, POWER, the rounding functions), `ordering` (< > <= >=, band
joins), `summation` (SUM, AVG), `text` (concatenation, MATCH, SEARCH, the prefix test). Equality, COUNT, MIN/MAX, GROUP BY, DISTINCT and equality joins stay allowed.
Possible spelling, after the type in CREATE TABLE (which already records a type per column in `is_numeric`, used only to print `table.*`):
`CREATE TABLE people ( id double NOT arithmetic, zip varchare NOT arithmetic, age double, born date );`, and a statement to attach the same clause to an existing
table (tables made without CREATE TABLE have no declarations). It lives in the SQL layer beside the column aliases (`symtab`), not in the engine. The lint walks the
expression trees and WARNS (never refuses); an explicit conversion (`STRING_TO_NUMBER(zip)`) or a no-op marker (`AS_NUMBER(x)`) is the "I mean it" gesture; undeclared
columns get no warning (inference from usage is a later option). The kinds of a column declaration and the argument and result kinds proposed for `functab` are one
table, which would also serve the `stringify` hints and the NUMERIC_TO_STRING enclosure above.

**Refinement (owner, 2026-12-27): "arithmetic" is too coarse.** A zip code may be stored and printed as a number and be meaningless to sum, yet `zip - 90000` as an index into a
table is meaningful. The distinction is POINT versus QUANTITY (an affine scale: dates, temperatures, positions, indexes, zip codes taken as positions): point - point is a
quantity, point +/- quantity is a point, quantity +/- quantity and quantity * number are quantities; point + point, point * anything, SUM of points and ratios of points are
meaningless. The operator classes of the lint are then `sum` (a + b of two column values, SUM), `difference` (a - b, and the column plus or minus a constant), `scale`
(* / POWER), `mean` (AVG and the like), `order` (< > <= >=, MIN, MAX) and `text`; equality, COUNT, GROUP BY, DISTINCT and equality joins are always allowed. A zip code is
`NOT sum, scale, mean`; an identifier adds `difference` and `order`; the usual levels of measurement can be shorthand for sets of classes (nominal: equality only; ordinal:
adds order; interval: adds difference and mean; ratio: everything) with per-class overrides. The lint must carry a KIND for every node of an expression (point, quantity, a
bare literal as a quantity, unknown) so that `zip - 90000` is still a point and `zip - other_zip` is a quantity that may be scaled and summed: a small walk over the tree,
the same idea as units of measure. Warnings only; an explicit conversion silences them.

**Correction (owner, 2026-12-27): order is not a lint class.** Every value the store can hold is ordered (byte order, section 56), so a range scan over any column is a legitimate
operation whatever the column means: `order` (< > <= >=, MIN, MAX) is always allowed, like equality. The lint classes are `sum`, `difference`, `scale`, `mean`, `text`; the levels
are ordinal (equality and order only; nominal merges into it, every stored column is at least ordinal), interval (adds difference and mean) and ratio (adds sum and scale). An id
is ordinal, a zip code is interval-like with `NOT sum, scale, mean`, a date is interval, a count or a price is ratio. A comparison ACROSS kinds (a number against a string
literal) is defined by bytes (strings sort below positive numbers) and usually a mistake: a separate kind-mismatch check, not a per-column class.

**What C++ concepts suggest for the lint, and dimensional analysis (owner's questions, 2026-12-27; nothing built).** Too fine for a general lint: an offset that is right for one
table and wrong for another (`zip - 90000` indexes table A, `zip - 80000` table B): that is a semantic requirement; the most the tool could take is a user-named tag at the
point of intent (`AS(index_A, zip - 90000)`). From concepts: (1) a requirement is a set of VALID EXPRESSIONS, so a kind is a set of the atomic classes (sum, difference, scale,
mean, text), and ordinal/interval/ratio are named aliases for sets, not a fixed chain; (2) concepts compose by conjunction (`ratio = interval and sum and scale`); (3) return-type
requirements are result-kind propagation (`{ a - b } -> convertible_to<difference_of<T>>`); (4) the ASSOCIATED DIFFERENCE TYPE is the affine pair (`time_point - time_point` is a
`duration`, `time_point + duration` a `time_point`): each kind names its difference kind (date to duration, zip to zip offset); (5) concepts check syntax and document semantics,
as the lint would; (6) the most specific signature wins, and a warning names the one requirement that is missing. SI DIMENSIONAL ANALYSIS is the same machinery with a vector of
integer exponents per kind: multiply adds, divide subtracts, a power with a constant exponent scales, + - comparison SUM AVG need equal dimensions, COUNT is dimensionless; SI is a
preset of base dimensions (length, mass, time, current, temperature, amount, luminous intensity) and the base dimensions can be user-defined, which makes CURRENCY a dimension
(USD plus EUR is a warning; times a rate converts). A kind would carry (dimension vector, allowed classes, affine flag); position and length are both dimension L and differ in the
affine axis. An undeclared column is UNSPECIFIED, which is not dimensionless: no warnings for it. Each functab function needs a rule (ROUND, ABS keep the dimension, POWER with a
constant scales it, SQRT halves it). Units (km to m, offset units such as degrees C) are the layer after dimensions and are left out. Order of work: atomic classes with
point/quantity propagation first; keep the kind representation open to a dimension vector.

## 59. COUNT(column) counted by leaf; why MIN and MAX are not (2026-12-27)

`SELECT COUNT(*), COUNT(col1), COUNT(col3) FROM t [WHERE ...]` with no GROUP BY is counted by the store: `lval::count_rows(need_columns)` counts the DIFFERENT rows that have at least
`need_columns` columns; a leaf the predicate covers (or any leaf when there is no predicate) is counted whole, without reading its rows, when every row has the columns
(`block::min_columns() >= need_columns`; the fewest-columns count may be too small, never too large, so a wrong answer is impossible and a leaf with short rows is read), and
its distinct count is known (section 54). The rows of a leaf that is read are counted if they have the columns. The SQL layer binds the names and looks only at which column
the argument is (`op::column`, its index plus one is `need_columns`); `COUNT(col1 + 1)` and every other expression read the rows, as before. NOTE for SQL tables: the store's
column 0 is the table name (the handle's prefix), so `col1` is store column 1; `COUNT(colK)` needs K+1 columns.
Tests: store 45d (counts with need 1, 2, 3 for every predicate and for no predicate, rows stored once and up to three times, against a row-by-row count with the shortcut off
and against a model: 598 and 592 comparisons), sql (a 300-row table that has split whose rows have one, two or three columns: COUNT(*), COUNT(col1), COUNT(col2), COUNT(col3)
in one query, and COUNT(col3 + 1), for seven thresholds). Controls, caught by both the store test and the sql test: the leaf count ignoring the width requirement, and the rows
read not being filtered by width.
**MIN and MAX from the leaf summary are not built, and the reason is exactness.** `block_summary` holds a smallest and largest encoded value per column, but only column 0 is
EXACT after every split (the fast split gives the halves the parent's ranges, which are never narrower and may be wider; `split_sorted_column0` makes column 0 exact, section
45). In an SQL table column 0 is the table name, so the column a user means is column 1 or later, whose range may be too wide for a minimum or a maximum (too wide is safe for
pruning and wrong for an answer). Two ways to get there: make every column's range exact in the fast split (the sorted part is ordered by column 0 then column 1 and so on, so
column 1's range inside a run of one column-0 value is its first and last row: exact only when column 0 is constant in the leaf), or flag a summary as exact and keep the flag
through insert, erase and the splits. Neither is built; MIN and MAX read the rows.

## 60. Aggregates and GROUP BY in the join SELECT (2026-12-27)

The fold of sections 54, 55, 56 and 58 is now ONE function, `aggregate_rows(items, group, for_each_row, eval_on)` in sql.h, and the SELECT on a table and the SELECT on a join both call it: the
caller says how to visit the rows (a table: the rows the query returns; a join: the joined rows that satisfy WHERE) and how to evaluate an expression on a row (a table: bind the names and
evaluate on the row's path; a join: bind the names, shifted to the tables' offsets, and evaluate on the wide row). `COUNT(*)` and `COUNT(column)` counted by leaf (section 59) stay a table-only
shortcut in `run_select`. In the join rule `GROUP BY keys` follows WHERE; `*` with GROUP BY is refused; DISTINCT over a join came later (section 61).
A row with no partner in a LEFT JOIN is one row (COUNT(*) counts it) whose columns of the other table are unknown (COUNT(column), SUM, AVG, MIN, MAX skip them; a group of such rows has COUNT(column) 0,
SUM 0, AVG 0/0, MIN and MAX the projective infinity).
Tests (sql.h, after the join tests, on j1 and j2 of those tests): COUNT(*) of the 6 pairs; a count per key; only aggregates with GROUP BY (one row per key); a left join (COUNT(*) 7, COUNT(j2.b) 6, and per
key 0, 4, 1, 1); MIN and MAX of a string column; MIN of a column with no partner (the infinity); SUM and AVG (16 and 16/6); WHERE; GROUP BY on a column of the second table; nothing selected, with and without
GROUP BY; the three errors. Controls, each caught: the join fold ignoring WHERE (4 checks), the join never taking the aggregate path (all of them). Moving the fold out of `run_select` changed no result:
every earlier test still passes.
Not built: aggregates over a join through a store shortcut (every joined row is read, as it must be: the pairs are made by the join).

## 61. SELECT DISTINCT over a join (2026-12-27)

Section 60 left DISTINCT out of the join SELECT. It is in now, with no new fold: the join rule takes an optional `DISTINCT` after `SELECT` and, when present, calls `aggregate_rows` with every item as the
GROUP BY list (exactly what the table's `select_distinct_clause` does). The rows are the joined rows that satisfy WHERE, so a pair that repeats shows once, a LEFT JOIN row with no partner shows
once with its unknown columns (unknown sorts first, as in a table), and the answer is in key order. Refused: DISTINCT with an aggregate or GROUP BY (as for a table), and `DISTINCT *`.
Implementation cost: the join rule's attribute gains a leading `optional<bool>`, so every `at_c<N>(at)` in its action moved to N+1 (nothing else changed).
Tests (sql.h, in the join-aggregate block): one column (6 pairs, 3 keys), two columns, a column of the second table, over a left join, with WHERE, of an expression, equal to GROUP BY on the same item;
the two errors. Control, caught: the join ignoring DISTINCT failed all 7 result checks. Not built: DISTINCT inside an aggregate (`COUNT(DISTINCT x)`).

## 62. Spike: what would storing rows as a set cost? (2026-12-27)

Question from section 54: if an insert never stored a row the leaf already holds, COUNT, DISTINCT and `dedup_search` would not have to cope with copies. Stopping rule fixed before measuring: if
the extra cost per insert is a few percent, design it; if it is far more, keep the flag (`sorted_distinct_`) and the query-time dedup. Program: `tools/spikes/set_insert_spike.cpp` (built with
`-Dprivate=public` to reach `block`'s internals; a real change would live in `block`). One block, rows of 3 columns (word, small number, running number), leaf sizes 2,000 and 20,000, 400,000 inserts each,
instructions retired (`/usr/bin/time -l`), the cost of building the offered rows subtracted (mode 3), every mode ending in one full merge. Three ways to insert:
- plain: `block::insert` as it is today;
- eager: look first (binary search of the sorted part by framed bytes, a hash set of the tail's encoded rows), append only if absent;
- lazy: plain insert, and when the tail is merged drop adjacent-equal rows (the merge already compares neighbours to set `sorted_distinct_`).

Instructions per run, billions, after subtracting the setup:

| leaf rows | repeats offered | plain | eager | lazy |
|---|---|---|---|---|
| 2,000 | 0% | 1.213 | 1.877 (+55%) | 1.214 (+0.1%) |
| 2,000 | 50% | 1.086 | 1.108 (+2.0%) | 1.307 (+20%) |
| 20,000 | 0% | 1.291 | 2.042 (+58%) | 1.288 (-0.3%) |
| 20,000 | 50% | 1.148 | 1.269 (+11%) | 1.422 (+24%) |

Rows held at the end: eager and lazy agree (200,040 and 199,931 of 400,000 offered at 50%; 400,000 at 0%), plain keeps every copy. Two independent implementations agreeing is not proof the count is the true
number of different rows (the generator's own count was not printed); it is a consistency check.
Reading, by the rule above:
- Eager fails it: +55-58% per insert when rows are mostly new, which is the common case; it wins only when many inserts repeat a row (the lookup then saves the append).
- Lazy costs nothing when nothing repeats and leaves the insert path alone. Its +20-24% at 50% repeats is a spike artifact I have NOT measured away: the spike rebuilds the block a second time to drop the
  copies, where a real change would drop them inside the rebuild `merge()` already does. Expected cost there is near zero; unmeasured. [Corrected the same day, see the follow-up below: measured, +2% to +4%.]
- Lazy does not make a leaf a set at every moment: copies in the tail stay until the next merge, so queries still dedup and `distinct_rows()` still counts the tail. What it buys is that copies
  do not accumulate in storage, and that `sorted_distinct_` is true after every merge. It would also have to correct `summary_.count` (the flag approach never changed the count).
- For Chris's mapped blocks: lazy rewrites nothing that merge does not already rewrite (and journal); eager's lookups only read, and an insert that finds its row writes nothing, but the cost above is paid on every insert.
Not measured: the whole store (routing and the lattice dilute these percentages), -O2, a leaf read back from a file (starts with everything in the tail), erase, strings with long common prefixes.
Recommendation (not a decision): do not build eager. Lazy duplicate dropping inside `merge()` is worth doing if keeping copies is judged a defect; it changes no result a query can see, only what is stored.

Follow-up the same day (the same program, three more modes; rows held at the end in brackets):

| leaf rows | repeats | plain | eager | tail-only look | sorted-only look | lazy, two passes | lazy, one pass |
|---|---|---|---|---|---|---|---|
| 2,000 | 0% | 1.250 | 1.886 (+51%) | 1.660 (+33%) | 1.700 (+36%) | 1.234 (-1%) | 1.230 (-2%) |
| 2,000 | 50% | 1.079 | 1.122 (+4%) [200,040] | 1.328 (+23%) [351,852] | 1.027 (-5%) [232,018] | 1.307 (+21%) | 1.119 (+4%) [200,040] |
| 20,000 | 0% | 1.286 | 2.040 (+59%) | 1.719 (+34%) | 1.859 (+45%) | 1.329 (+3%) | 1.316 (+2%) |
| 20,000 | 50% | 1.177 | 1.294 (+10%) [199,931] | 1.457 (+24%) [359,566] | 1.144 (-3%) [222,328] | 1.423 (+21%) | 1.219 (+4%) [199,931] |

(G instructions retired, setup subtracted. Run to run the plain column moved by about 1% (3.492 to 3.526 G for the same program), so differences under 2% are noise.)
- Lazy dropping inside the one rebuild `merge()` makes costs +2% to +4% over plain insert at both repeat rates and holds exactly the different rows (the same counts as eager). That is the "few percent" of the stopping rule.
  The earlier +20% was the second rebuild, as suspected.
- The eager cost splits about evenly: looking only in a hash set of the tail costs +33%, looking only in the sorted part +36% to +45% (the two overlap in the encoding they share, so they do not add up to the eager +51% to +59%).
  The tail-only look is the bad bargain: it pays a third more per insert and catches only 12% to 21% of the repeats (351,852 and 359,566 rows held of 400,000, against 200,000 different).
  The sorted-only look catches most repeats here (232,018 and 222,328 held) because the generator repeats a row picked from all earlier ones; a workload that repeats only recent rows would favour the tail instead (not measured).
- So the intermediate asked about (work done opportunistically, when the block is being rebuilt anyway) is the lazy one-pass version; a cheap check on insert buys little for what it costs.

Decision (2026-12-27, Dean): plain `block::insert` stays. It is within about 5% of the best option in every row of the tables above, so none of these is a priority. They are kept as a toolkit, to be reached for
when a condition below is observed (and re-measured then: these numbers are one block, -O1, one row shape):
- Copies pile up in storage (a block's size or a file's growth is much more than its different rows; `block::distinct_rows()` against `size()` shows it): drop copies inside `merge()`'s own rebuild
  (the "lazy, one pass" mode of `tools/spikes/set_insert_spike.cpp`; +2% to +4% measured, possibly less if it shares the comparison `merge()` already makes). Needs `summary_.count` corrected.
- Inserts mostly repeat rows that are already in the sorted part (re-loading a table, an upsert-heavy workload): look in the sorted part before appending (sorted-only mode; saved 3% to 5% at 50% repeats,
  costs 36% to 45% when rows are new, so only where repeats are the common case).
- Inserts repeat rows that arrived a moment ago (a retried batch): a look in a hash set of the tail; not measured on such a workload (the generator here repeats a row from all earlier ones).
- A latency spike from a merge matters (one insert in a few hundred rewrites the whole block): spread the rewrite over inserts; needs two buffers, and does not fit a block that is one journaled run of bytes in a mapped file.

## 63. Design: a lint and printer hints, on one table of kinds (2026-12-27; nothing built)

Starting point (section 53 has the ideas; this orders them and says what to build first). Facts checked in the code today (the CREATE TABLE facts on a driver built on 2026-12-26; that rule has not changed since):
- `CREATE TABLE t ( name type *expr, ... )` already PARSES expressions after the type and ignores them: `zip varchare NOT arithmetic` is accepted. A declaration syntax needs no grammar change.
- A type name the engine does not know is accepted without a word: `age dubble` makes a column that is treated as text (`is_numeric[y]` inserts `false`). The only types are `double` and `varchare`.
- Arithmetic on a string is not refused (`'12'+1`), `SUM`/`AVG` of a text column skip the values that are not numbers (one-character strings count as numbers) and answer 0 and 0/0 with no complaint, and
  `stringify()` prints a literal as its encoded bytes (`"\x8c"_s`) because the leaf printer sees bytes only.

### The shared base: a kind for every subexpression
A pass over a parsed expression that says what kind each node has, bottom-up, from three sources: the declared kind of a column (CREATE TABLE), the signature of each operator and function, and the literal's own
bytes. It reads and never changes the tree, and evaluation never asks it. Kinds to start: `number`, `string`, `truth` (a kleen), `pack`, `unknown`. `unknown` is the answer for an undeclared column and for anything the
table does not know, and every check is silent on `unknown`. The table of signatures sits BESIDE `functab` and the operator table (keeping OP_TABLE and the parser loosely coupled, as AGENTS.md says), by name:
`+ - * / ^` number,number to number; comparisons any,any to truth (both known and different is a finding: there is no order between a number and a string); `&& || !` truth; `ROUND FLOOR CEIL ABS POWER` number to number;
`NUMERIC_TO_STRING` number to string and `STRING_TO_NUMBER` the reverse; `PACK` any... to pack, `UNPACK` pack,number to any; `COUNT` any to number; `SUM AVG` number to number; `MIN MAX` any to the argument's kind.
A literal has no kind of its own (`'a'` is a string and also a valid number encoding), so it takes the kind its PARENT expects; that matters for printing, below.

### The lint (advisory, never an error, never changes a result)
Where it runs: above the engine, over a statement the SQL layer has parsed. Where warnings go: not into `std::cout`, which tests compare; a function returning a vector of diagnostics (`code`, message, the
expression's `stringify()`), printed as `warning:` lines on `std::cerr` by the SQL layer when `SET LINT = 1`. Off by default, so no existing expected output moves.
First checks (stage 1; each needs no declaration beyond the types CREATE TABLE already takes):
- L1 arithmetic with a string literal operand (`'12'+1`), suggesting `NUMERIC_TO_STRING(STRING_TO_NUMBER('12')+1)`; L2 arithmetic on a column declared `varchare`; L3 a comparison between sides of known, different kinds;
- L4 a function argument of the wrong kind (`ROUND('x')`); L5 an unknown type name in CREATE TABLE (`dubble`); L6 `SUM`/`AVG` of a `varchare` column (today silently 0).
Not a finding: a program that MEANS to read bytes as a number (the fast inverse square root). An explicit marker is needed so it can say so: a no-op function (`AS_NUMBER(x)`, name not decided) the kinds table types as number.
Every check also COUNTS what it could not check (an `unknown` operand), reported in the summary line: "unchecked" is not "fine".
Stage 2, classes (the owner's discussion, section 53): advisory words after a column's type, in the slot that already parses: `zip varchare nominal`, `id double nominal`, `price double quantity`, `day double point`.
What each class allows: `nominal` (a zip code, an id): equality, order, COUNT, MIN/MAX, GROUP BY, DISTINCT, equality joins; NOT `+ - * /`, SUM, AVG. `quantity`: everything numeric. `point` (a date, a position):
point-point is a quantity, point+quantity a point, AVG yes, SUM and point+point no. Order is allowed for every class ("all data we can store is covered by order"). `NOT arithmetic` is accepted as shorthand for nominal.
A class is a property of a COLUMN; the kinds pass carries it up an expression (point minus point is a quantity). Stage 3, dimensions (SI-style, currency as one): the class becomes (arithmetic: none|affine|linear,
dimension: a map from user-named base dimensions to exponents), `+` needs equal dimensions, `*` adds exponents. Unit conversion (metres to feet) is NOT lint: it changes values, so it stays out. The data type is chosen now so
stage 3 fits (the owner's `zip - 90000` index example becomes a dimension `zip_a` that a table-offset constant must share; judged too fine for stage 2).
Controls (each lint test needs both): a statement that must fire the check, a near-miss that must not (`col1 + 1` on a `double` column; `'12'` compared with a `varchare` column), and a CORPUS run: the lint over every
statement in the existing sql tests and `fuzz/sql.in`, where every warning must be a statement written to be wrong, counted, and any other is a false positive to fix before the lint ships.

### Hints to stringify
`stringify()` builds its text bottom-up (each node sees its children's text), so a leaf cannot know its context. Proposal: the kinds pass also computes, top-down, the kind each LITERAL's parent expects, and stores it in
a one-byte field of that literal's node (default `unknown`); the leaf printer, given a hint mode (`natural`; default `bytes`, unchanged), prints: expected number and the bytes a canonical number, as decimal text
(`decimal_text`, the one NUMERIC_TO_STRING uses); expected string, quoted with escapes; expected pack, as `PACK(...)` of its decoded components; otherwise the bytes as now. Defaults change nothing, so no existing
expected output moves. Annotation must run on the final tree (binding builds a new one). Tests: the round trip (parse `stringify(natural)` and evaluate it to the same value as the original on random inputs, for
literals that are numbers, strings that look like numbers, packs, and strings with quotes and bytes above 0x7f); `stringify()` unchanged on every existing test; a literal under `==` against an `unknown` column stays bytes.
A one-character string IS a valid number encoding, so `'x'+1` prints the number it means; that is correct (the engine reads it as that number) and the lint's L1 is what says it is probably a mistake.

### Order of work
1. The kinds pass and its table (shared). 2. Printer hint on top of it (small; the round trip test is the risk). 3. Lint stage 1, L1-L6, with the corpus run. 4. Classes only after stage 1 has been used on real tables.
Decisions for the owner: where warnings go (above: `std::cerr`, `SET LINT = 1`); declaration syntax (above: the slot after the type; or a separate `LINT table.column nominal;` statement for tables already created, which suits a
file that is reopened); the name of the intent marker (`AS_NUMBER`); whether usage inference for undeclared columns is wanted (a column used under `+` and under `DATE` is a conflict, with no declaration); class names.

### Where a declaration lives: precedents (owner's question, 2026-12-27)
Decision 1: warnings go to `std::cerr`. Wanted of a declaration: invisible to the engine and the store; checked (a typo in it is reported, as L5 reports `dubble`); kept with the column; usable on a table made in an earlier
session. Facts in this code: `^` exists (`pow`), so a dimension can be written with the expression grammar's own `* / ^`; the store does not hold the aliases `CREATE TABLE` makes (`symtab` is sql.h's, per process; whether a
saved file carries a schema was not checked), so declarations are re-run each session, and a statement or a sidecar file of statements is natural; the SQL grammar has no comment handling, so a comment form needs a grammar change.
Precedents, by what they teach:
- Ignored but parsed (the slot after the type): SQLite takes any words as a column's declared type and derives an affinity from them, ignoring the rest; Python annotations and `Annotated[T, meta]` are evaluated
  and kept, and the runtime ignores them; Java type annotations (JSR 308) with the Checker Framework's units checker; F# units of measure, which are compile-time only and erased, the closest precedent for dimensions.
  Syntax is checked by the parser; the meaning of the words is the tool's. Weakness: the words share the expression namespace (`nominal` could be a name someone `SET`).
- Special comments: Unix `lint` itself (`/*NOTREACHED*/`, `/*VARARGS*/`, `/*FALLTHROUGH*/`), `# noqa`, `# pylint: disable=`, `// NOLINT(...)`, `// eslint-disable-next-line`, `# type: ignore`; Oracle and MySQL optimizer hints
  `/*+ ... */` (a comment to every engine that does not know it); modelines and `-*- coding -*-`. Fully invisible, but a typo is silent unless the lint has its own parser for them, and the SQL grammar would have to keep comments.
- Addressed to a named tool: Perl POD `=begin lint ... =end lint` and `=for lint ...` (every formatter ignores the blocks not addressed to it), WEB/CWEB control codes (`@^index^@`, `@!`, tangle ignores what weave uses and
  the reverse), Doxygen and Javadoc tags, `#pragma` (an unknown one is ignored, `-Wunknown-pragmas` can say so), C++ `[[attributes]]` (an unknown one must be ignored), Rust `#[allow(...)]`, Protocol Buffers custom options
  (carried in the schema, ignored by a runtime that does not know them), OpenAPI `x-` fields and HTML `data-*` attributes (a reserved prefix that means "for tools"). Lesson: a tool name or prefix in the directive stops
  collisions and lets two tools coexist: `lint:nominal`.
- Names: apps Hungarian (Spolsky, "Making Wrong Code Look Wrong": a prefix says the KIND, not the machine type); PostgreSQL domains (`CREATE DOMAIN zip AS text`) make the kind a named type the catalog keeps. A pattern list
  (`*_id`, `zip*` are nominal) could supply DEFAULT declarations, overridden by an explicit one; heuristic, so a suggestion at most.
- Sidecar: `.pyi` stubs, `.d.ts`, a `.eslintrc`: declarations about code kept apart from it. Fits a reopened file and costs nothing in the statements themselves. Catalog metadata: `COMMENT ON COLUMN`, MySQL's `COMMENT '...'`.
Leaning (the owner decides): the slot after the type, with words the lint recognises (`nominal`, `quantity`, `point`, and `quantity(m*s^-1)` for a dimension, an ordinary call expression), plus the separate
`LINT table.column ...;` statement for tables already created, both stored in one lint table keyed by column; both invisible to the engine, since nothing evaluates them. A typo is reported because the lint owns the vocabulary.
A comment form (`/*+ lint nominal */`) remains a later option for people who want zero effect even on parsing.

Standing note (owner, 2026-12-27): these convention decisions (warnings to `std::cerr`, the slot after the type, the `LINT` statement, the names) are not final and may be reversed later. Keep the lint's
declaration reading in ONE place (a function that turns a column's declaration into a lint-table entry) so a change of convention touches one function and no test of a check.

### Built, stage 1 (2026-12-27): L1, L2, L5, L7 and `SET LINT = 1`
Files: `qtl/lint.h` (kinds, the lint table, the walk, the checks), one byte `operation::written_form` (tree.h; set by the two literal rules in expr.h: 1 written as a number, 2 written in quotes, 0 anything else),
hooks in sql.h (CREATE TABLE records each column and its words through ONE function, `lint::declare_column`; SET LINT; the table SELECT's items, WHERE and GROUP BY, and DELETE's WHERE are walked after binding).
Not built yet: L3, L4, L6, joins (a join's columns need the tables' offsets), the printer hint, classes, `AS_NUMBER`, the `LINT table.column` statement.
Facts found while building:
- A literal's kind cannot be recovered from its value (an advisor's catch before any code): `12` and `'12'` are the same bytes once parsed, so the parser now says how each was written. A value taken from `SET a = 1`
  or folded at parse time is built by the program and has form 0, so the lint does not know it: counted as unchecked, never as a finding.
- `NOT arithmetic` after a type parses as ONE expression, the prefix operator `~` (NOT) applied to the name `arithmetic`; `nominal` and `bogus` are bare names; a call `quantity(...)` is a function node. `head_words` reads all three.
- `create_table_clause` used `is_numeric[y]`, which INSERTS an unknown type name into the global map as non-numeric; it now uses `find`. (A real, if harmless, defect the lint work found; L5 reports the name.)
- A tree's children are `tree<operation<>>`, not `expr`: passing a child where an `expr` is wanted copies the node WITHOUT its branches. The first version of the walk did that and saw only the top level of an expression; it
  failed 3 of its own tests, which is how it was found. The walk takes the tree type.
- `stringify()` of a statement shows a literal as its bytes (`s+"\x82"_s` for `s + 1`), so a warning's "in:" text is hard to read: the first user of the printer hint (section 63, below).
Tests (sql.h, before the final store clear): 17 checks in one block: each of L1, L2, L5, L7; silent cases (a number column, a number literal, a comparison with a quoted literal, an unknown column kind, a value from SET); the checks
reach unary minus, WHERE, GROUP BY, DELETE, and arithmetic inside a function; two findings in one expression are two reports; unchecked operands are counted (2 checked, 2 not); a query's output is identical with the lint on and off;
SET LINT = 1 / 0. Controls, each failed exactly the tests it should: the literal's written form ignored (L1 test only); the old `is_numeric[y]` restored (the "not added" test only); the by-value walk described above (3 tests).
Corpus run (the whole sql test with `QTL_LINT=1`, and each file of fuzz/sql.in): 11 findings, all from the lint's own tests, 72 operands checked and 23 not checkable. Read that as WEAK evidence of no false positives: almost every
existing statement reads undeclared `colN` columns, which the lint cannot check, so it said nothing. What would be checkable and is not hooked: the join tests, which declare `k varchare` and then do arithmetic on `k`
(`j1.k + 1 == j2.k`). When joins are linted, expect L2 on those tests: `varchare` in them means "any bytes" and the numbers stored in those columns are what the lint calls a mismatch. Whether that is a true positive (the tables
are mis-declared) or says `varchare` should not mean string-only is for the owner to decide before the join hook is written.
[Decided 2026-12-28, see the next paragraph: `varchare` alone says nothing; `text` and `raw` are declared.]

Decision (owner, 2026-12-28): a column's KIND comes from its declaration words, not from the type name. A string in this engine is any bytes (stored with NUL escaped, compared bytewise, bytes above 0x7f allowed; nothing in the
library treats a string as ASCII or UTF-8), so "text" is intent, not content. `double` is a number; `varchare` alone is unknown (the lint is silent: it is how a column is stored and printed); `text` makes it a string
(L1 and L2 apply); `raw` says any bytes, numbers included (no check applies; same as no word, but stated). More words are welcome (a `number` word for numbers kept in a `varchare` column is the next candidate).
Effects: the join tests, whose `varchare` columns hold numbers, need no change when joins are hooked up; L2 protects only columns somebody marked `text` (it never guesses). Implemented in `lint::declare_column`, the one place
a declaration is read. Tests: a bare `varchare` and `raw` are silent, `text` gives L2 (the lint block in sql.h); control, caught: the `text` word ignored failed the 7 tests that depend on it.

### Built, the printer hint (2026-12-28)
`expr::stringify_natural()` prints a statement with its literals as they were WRITTEN: a number as decimal text (`decimal_text`, the one NUMERIC_TO_STRING uses), a string in quotes with the parser's escape (a backslash before a
quote or a backslash); `stringify()` is unchanged (the flag is `qtl::print_natural`, thread-local, set only for the length of one `stringify_natural()` call and restored by a guard). The leaf printer reads two bytes of the node:
`written_form` (set by the parser, section above) and `print_form` (for a literal the program built, e.g. a value taken from SET: set by `lint::annotate` from the literal's place: under arithmetic or `ABS FLOOR CEIL ROUND POWER
NUMERIC_TO_STRING SUM AVG` a number, as the argument of `STRING_TO_NUMBER` a string, beside a comparison the kind of the known side; otherwise bytes, as before). `lint::natural_text(expr, table)` does both steps and now gives the
lint's messages their text: `s+1` and `'12'+1`, not `s+"\x82"_s`.
Findings while building: `12` and `'12'` are DIFFERENT bytes (a number is its encoding; the string is the characters 1 and 2), so the ambiguity written_form removes is between a number and a quoted string that happens to hold a
number's bytes (the number 1 is the byte 0x82, and `'\x82'` is a string of that byte): the test uses that pair. My first test assumed `12` and `'12'` were equal bytes and failed on the assumption, not on the code.
Tests (expr.h, in the evaluation block): 23 statements (numbers of every size, strings with quotes, backslashes, spaces, the empty string and a byte above 0x7f, arithmetic, a function, comparisons, negatives) are printed as
written, parsed again, and must give the SAME tree as the original, with no `_s` bytes left in the text; the flag does not leak into stringify(); the number 1 and the string of its byte print as `1` and `'\x82'`; a built literal
prints as bytes until it has a form. In sql.h: a built literal under `+`, beside a `text` column, beside a number column, beside an unknown kind (bytes). Controls, each caught: no quote escape (2 statements fail: one does not
parse, one parses to a different tree), the written form ignored (the number statements fail to parse back), the expected kind not propagated (the 3 built-literal tests fail).
Not built: packs and dates printed in their own notation (a PACK call prints as a call already; a `DATE` result is a string literal and prints as one); `stringify_natural` of an interval literal (a range prints as bytes).

### Built, the lint over joins (2026-12-28)
The join SELECT now walks its items, WHERE, every ON and GROUP BY (when `SET LINT = 1`). The tables' declarations are laid side by side with `lint::join_decl`: table k's column c is wide column `offset[k]+c`,
the same numbering the join binds names with (`shift_expr`), so `lt2.note` reads lt2's declaration and not lt1's; a self join reads one table's declarations at two offsets. Messages use `natural_text` with the
wide declarations, so `lt1.name+1` reads as written. `varchare` alone is unknown (the decision of 2026-12-28), so the existing join tests, whose `varchare` columns hold numbers, say nothing.
Tests (sql.h lint block, 10 checks): a text column of the first and of the second table (offset), a number column of each (silent), WHERE, ON, GROUP BY, a self join (two findings), `raw` and a bare `varchare` (silent),
the message text. Control, caught: the offsets ignored failed 9 of the 10.
Corpus (the whole sql test with `QTL_LINT=1`): 20 findings, all from the lint's own tests; 173 operands checked and 102 not checkable (23 before joins were hooked). The existing join tests are therefore UNCHECKED, not
shown clean: nothing in them is declared `text`.

## 64. When does a split pay? Mixed queries fragment the lattice (2026-12-28)

Chris reported (blockport4, Wisconsin benchmark): with splitting on, one row by column 0 averaged 381 ms on 100,000 rows against 0.25 ms with `store::split_on_read = false`. `tools/bench/mixed.cpp` (11 integer columns,
16 kinds of query on different columns, each asked ROUNDS times with new values; the same queries in both modes; a checksum of the returned rows per kind) reproduces it, and `tools/bench/mixed_fit.py`, `mixed_cost.py` take it apart.
Instructions retired are reliable on this shared machine; times are not (read them as ratios).
**What the numbers say** (generalize, 10,000 rows, 10 rounds, 160 queries):
- Splitting on: 12.4 s, 199 G instructions, 4,115 leaves for 10,000 rows (about 2.4 rows each), 4,114 splits. Off: 2.05 s, 32 G, 1 leaf. Blockport4 (the same bench, its own tree): 2.45 s against 0.39 s, 3,023 leaves.
  The cost is NOT the splitting: the whole split step, choosing included, is 8% of query time (1.0 s of 12.4). It is the queries walking a fragmented lattice.
- Each query kind alone, 10,000 rows: splitting on is about 2x faster than off on 15 of the 16 kinds (e.g. kind 1 0.95 G against 1.52 G instructions). Kind 13 gains nothing (it returns no rows: its two columns come from the same
  number, so a random pair never matches; a weak member of the mix, left as it is). So splitting works for a repeated kind of query and loses only when the kinds are mixed: each cut made for one kind is paid by all the others.
- A vertex visit costs about 30 microseconds on a frozen fragmented lattice, nearly the same for every kind (0.028 to 0.038 ms per vertex visited, whatever rows were evaluated or yielded); a plain scan evaluates a row in about
  100 ns. So one vertex visit is about 300 row evaluations. (The instruction-count fit over the single-kind runs gave 288, but with a median error of 23% and a worst of 51%: those runs visit only 10 to 124 vertices, so it cannot
  identify the coefficient; the frozen-lattice timing is the figure to use.) On blockport4 the visit costs about 10 microseconds and a row is cheap (its sorted leaf answers column-0 lookups without evaluating rows), so the break-even
  differs by tree: a setting, not a constant.
- At 100,000 rows (2 rounds) the gap closes on generalize: current rule 2.87 s and 51.5 G, off 4.03 s and 65.9 G (scanning 100,000 rows is dear, so splitting still wins); blockport4 18.1 G on, 15.6 G off.
**Rules tried** (store.h; each setting is OFF by default, so nothing changes unless it is set; answers identical in every run, by checksum):
- `split_min_rows`, a leaf with fewer rows is not split by a read. 10,000 rows, all kinds: current rule 12.9 s, 4,115 leaves, 199 G; min 300: 1.32 s, 56 leaves, 21.3 G; min 600: 1.23 s, 28 leaves, 21.5 G; min 1200: 1.34 s; min 2400:
  1.44 s, 11 leaves, 23.4 G; splitting off 1.95 s, 32.0 G. Better than no splitting at all. At 100,000 rows: current 2.87 s, 1,295 leaves, 51.5 G; min 600 2.56 s, 267 leaves, 43.5 G; min 2400 2.61 s, 75 leaves, 44.8 G; min 10,000
  4.23 s (nothing worth splitting is left). Single kinds alone keep their win with min 600 and 2400 (kind 1 and kind 7, 1.1 to 1.2 G against 1.8 G off).
- `split_waste_factor`, "rent or buy": a per-leaf count in memory of the rows read in vain, split once it reaches factor x (rows + 2 x 300). NOT competitive as built: factor 1 gives 2.67 s and 437 leaves (10,000 rows), 4 gives
  1.93 s, 16 gives 1.55 s; at 100,000 rows with 2 rounds the counters never fill (factor 4: 3.64 s, 21 leaves) and the single-kind win is lost at factor 16 (1.8 G = off): it needs many repeats of the same read before it acts, which a
  short run does not give. Kept for experiments; I would not turn it on.
**Not measured:** the policies on blockport4 (the settings exist only here; Chris's tree needs them merged first, and its cheap row scans mean a larger minimum or a cost-based one); longer runs for rent-or-buy; more than 100,000
rows; a workload that changes. Wall times are from a shared machine.
**Hints from the user** (owner's question; nothing built): splits only change layout, never answers, so a wrong hint costs speed only. Today `store::split_at(lattice, row, column, boundary)` applies one from C++ and `learned_split`
records one for a writer; SQL reaches neither. Candidates: words in a column's declaration (`hot`: a lower threshold, `cold`: never split on it, e.g. a two-valued column; read by the one function that reads the lint's words);
an explicit pre-split statement or bulk-load option that cuts at quantiles; a query hint. The store keeps no declarations (they would be re-run each session, or Chris stores them in the file).
Suggestion for the owner to decide: turn on a minimum leaf size by default, with the figure from the per-vertex cost (about 2 x 300 / (rows saved per query) rows, so 600 to 2,400 here) and let a tree set its own.

### Comments and the `--` / `++` operators (owner, 2026-12-28; nothing built)
The SQL grammar skips only whitespace; there are no comments. Wanted: a comment channel for hints (to the lint, to the splitter, to other readers), invisible to the engine. Constraints found:
- `5--3` and `5 -- 3` already parse, and evaluate to 8 (5 minus negative 3; checked by storing the results: `"\x90"_s` for both `5 -- 3` and `5 - -3`, `"\x84"_s` for `5 - 3`), and the printer writes `5 - -3` as `5-- 3`.
  So a `--` comment would change the value of statements that exist and would break the printer's own output.
- In expressions `--` and `++` are reserved by the owner to mean the lower and upper boundary (x minus or plus an infinitesimal, the engine's `infi` and `supre`); this is not exposed at the SQL layer yet. When it is, `x--`
  must be told from `a - -b` by what follows it (an operand: binary minus then negate; `)`, `,`, an operator or the end: the boundary). That also takes `++` away from the string-concatenation idea in section 53, which needs another spelling.
So `--` is NOT a comment starter. First slice: `/* ... */` (no existing meaning: `/` cannot be followed by `*`), plain comments skipped, `/*+ ... */` hint comments captured with their positions for the statement's action to read.

### Addendum to section 64: the same minimum on Chris's tree (2026-12-28, a scratch copy of blockport4 e80c417 with `split_min_rows` added next to its own `enough_order` rule; nothing pushed anywhere)
Same benchmark (`tools/bench/mixed.cpp`, MIN_ROWS from the environment), answers identical in every run and equal to generalize's (same checksums).
- 10,000 rows, 10 rounds, all kinds: current rule 2.74 s, 3,023 leaves, 36.2 G instructions; minimum 600: 0.43 s, 27 leaves, 6.6 G; minimum 2,400: 0.43 s, 9 leaves, 6.4 G; splitting off: 0.49 s, 1 leaf, 6.7 G. The minimum removes the whole slowdown.
- 100,000 rows, 2 rounds: current rule 1.78 s, 618 leaves, 18.0 G; minimum 600: 1.12 s, 239 leaves, 17.0 G; 2,400: 0.89 s, 71 leaves, 16.1 G; 10,000: 0.86 s, 21 leaves, 15.6 G; off: 0.83 s, 1 leaf, 15.6 G.
- Single kinds alone (kind 1, one row by column 0; kind 7): no difference between any setting (0.3 G and 0.6 G): this tree answers them from the sorted leaf, so reads do not need to split at all.
Reading: on blockport4 a split on read does not pay for this mix at any size tried; the larger the minimum, the closer to splitting off. So a minimum of about 2,400 rows or more is the right order there, 600 to 2,400 on generalize (where a scan is dear); the setting is
per tree, as the per-vertex cost is (about 10 microseconds there, 30 here). Chris said `enough_order = 0` and `trust_order = false` change little: consistent, since his rule only covers column-0 reads of ordered leaves, and the leaf count comes from reads on the other columns.
Not measured: more than 100,000 rows, other row shapes, a workload that changes, whether Chris's other tests (the filter and the mapped transaction tests) are unaffected by the setting (it defaults to 0 = off). The sanitiser and check gates were not run on the scratch copy.

## 65. Arithmetic over ranges: `price*2+1 > 995` prunes like `price > 497` (2026-12-29)

**The bug.** The two forms select the same rows, but the first evaluated every row in every round (100,000 rows, about 260 ms on the 100,000-row synthetic table) and the second, once the store had split on `price`, none (about 1 ms). Two separate gaps:
1. `hints()` (tree.h) listed only `column <op> constant` and single-column range-exact calls, so the splitter had no cut to try for `column*2+1 > 995`. `affine_of` and `affine_hint` now read `a*x + b <op> k` (+, -, * over one column and constants, in doubles) and hint the cut `x0 = (k - b)/a`, the operator flipping when `a < 0`. A hint only chooses where to split, so a rounded x0 cannot change an answer.
2. `to_range_form` treated a comparison as prunable only when its operands were columns, constants or range-exact calls, so `+ - *` made the whole predicate "unknown" over every leaf even where the split existed. `range_arith` now lets `+`, `-`, `*` of columns, constants, range-exact calls or such sums count as plain (division is left out: a range holding 0 divides into two pieces; negate and pow stay unproven). The arithmetic is interval arithmetic that section "Soundness of range evaluation" already established as sound, and which was kept `opaque` in 2026-12 only until the index had something to split on.

**Specification.** Arithmetic is defined on PLAIN numbers (`lex::is_plain_number`: canonical, and the bytes are the encoding of the shortest decimal that reads back as the same double). On any other bytes (a string, junk, bytes the double conversion misreads) the result is unspecified: such a row may or may not match a predicate that does arithmetic on it, and a search may treat it either way. For every plain row the answer is exact, whatever else the leaf holds. For that, arithmetic on a RANGE whose end is not plain answers the universal interval (`interval.h`, `noncanonical_range()`, switch `use_canonical_range_guard`); a point (a row) is not affected. The notation draft's `+0+` is therefore numeric addition, not a cast.

**What was measured (and what it overturned).**
- `a+0` is NOT the identity on non-numbers: of 225 inputs (junk bytes, strings, numbers) 165 changed (`a` becomes `b`, `abc` becomes `aad`), no result was unknown, and 3,466 of 50,370 ordered pairs flipped (`a < b` but not `a+0 < b+0`). On 8,013 ordinary numbers (k/8 up to +-500, integers to 1e6, extremes from 1e-300 to 1e300) `x+0` was unchanged and 1,835,206 sampled pairs had no violation.
- Negation is an exact involution on bytes: -(-x) == x for all 20,013 random byte strings and 8,007 numbers, and it keeps an end's canonical status both ways (is_canonical_number reads a negative number through its positive form). It is checked in the test, so the one guard in `operator+` also covers `operator-`.
- **Canonical is not the same as written by the encoder.** `a98389ec` passes `is_canonical_number`, but typing 2.05154 (as a literal, from a string, or from a double) gives `85273b6c`, so it is NOT a second encoding of 2.05154. In byte order it lies between 20.5154 (`a98388`) and 20.5155 (`a9838a`); `number::sem` reads it as `20.5154:4` and the double conversion returns 2.05154, a factor of ten off. Row-level arithmetic therefore treats it as 2.05 while comparison treats it as above 5. Two rows of random junk of this kind (`a98389ec`, `b1f6`) were lost by pruning when the guard asked only for a canonical end. Whether the encoder can ever write such a string for a real number is not known (typed decimals of 1 to 12 digits, and 20,000 written with exponents from 1e-300 to 1e300, all encode to strings that read back to the right double); `lex::is_plain_number` (canonical, and the bytes equal the encoding of the shortest decimal that reads back as the same double; note `lex::number(double)` encodes the EXACT binary value, 9.8 as 9.8000000000000007..., so it is not the encoder of a typed 9.8) rejects them. All of those typed decimals are plain. `is_canonical_number` itself is unchanged (the range-exact functions use it).
- The first version of the test passed a "numbers only" run that was not: `qtl::test` shares the global store, so earlier sections' junk rows were in view. The store is cleared at the start of the block, which is placed before section 48 (which clears it itself): a few thousand rows left in view make sections 45c and 45d, which evaluate every row, take minutes.

**Test (store.h 45f).** Three phases, each against the model that evaluates every row, with the switch on and off: numbers only (exact); numbers with strings and junk in the same column (compared on plain rows only); the same with the guard OFF, a control that must disagree (15 disagreements). The hint is checked directly (cut at 497 for `col*2+1 > 995`; flipped for a negative coefficient; both sides for equality). Leaf rows evaluated fall 425,250 -> 26,588 on the numbers store. The decoder prints "overflow" to stderr for every junk value it meets; the mixed phases capture it and print the count.

**On the synthetic table (100,000 rows, price in column 4), warm:** `price*2+1 > 995`: 299 ms and 100,000 rows evaluated in round 1, 1.1 ms and 0 rows from round 2, the same as `price > 497`. Two-column forms (`price*qty > 49000`, `price+qty > 590`) were not helped by this: the hint reads one column. **[Corrected 2026-12-29, below: section 65b.]**

**Decided, not built (owner, 2026-12-29): arithmetic on a non-number stays UNSPECIFIED; there is no runtime type check.** Nothing needs a defined result: negation reverses byte order only on plain numbers (16,076,088 pairs of plain numbers: 0 exceptions; strings fail whenever one is a prefix of the other, and NUL stays NUL), the SQL layer has no `ORDER BY`/`DESC` that negates a key, and `a+0` is not the identity on junk. Doing it by accident is the lint's job (L2: arithmetic on a column declared `text`, or on a quoted literal), not the engine's, which keeps `+ - *` free of a per-operand check. This replaces the earlier note that string arithmetic is a type error.
**Not done:** a runtime type error for string arithmetic (decided against, above); division and negate in the range form; sample-derived split candidates; the same guard for the range-exact functions' use of `is_canonical_number`.

### 65b. Two-column arithmetic forms: split where the sampled passing rows end (2026-12-29)
**Probe first.** `price*qty > 49000` and `price+qty > 590` evaluated all 100,000 rows in every round. With ONE split placed by hand (`price < 491`) they evaluated 1,979 rows (the 2% slice): the range form already prunes a two-column product from the leaf's column ranges, so the only thing missing was a split CANDIDATE. (A cut at 497, used for the one-column case, could not have shown this: 497 x 100 is still above 49,000.)
**Change (store.h `for_each_split_candidate`, tree.h `range_prunes`, `columns_used`, switch `use_sampled_split_candidates`, default on).** When the hints yield no split, and only if the predicate's range form can prune at all, take each unpinned column the predicate reads; the boundaries are the minimum (just below) and maximum (just above) of that column in the SAMPLED rows that passed; `partcount` picks the cut that leaves every sampled pass on one side and the most sampled fails on the other; the best by gain is tried first. A split anywhere is correct, so answers cannot change; the sample is O(log^2 n) rows, so its extremes lie inside the true spread, the cut leaves some passing rows on the wrong side, and each search of that leaf refines it. The legacy `split(ki)` and every hinted split are unchanged.
**Measured on the synthetic table, rows evaluated by round (100,000 rows):** `price*qty > 49000`: 100,000, then 1,546, 41, 35, 35, 35 (0.5 ms); `price+qty > 590`: 100,000, 1,430, 133 (0.7 ms); `price*qty = 4000` (scattered passes, only the tails can be trimmed): 99,965 to 68,150 in six rounds; `(price-qty)^2 < 100`: 41,000 to 14,136. Before the change every one of them read 100,000 rows every round. In store.h 45g (3,000 rows, sixth pass, off then on): `price*qty > 40000` 3,000 to 186, `price+qty > 560` to 42, `price-qty > 400` to 371, `price*qty < 400` to 1,189, two forms and-ed to 1,572, `price*qty = 4000` to 2,155.
**Cost.** The lattice grows: the vertices visited by the seven predicates of 45g went from 7 to 643, and on the synthetic table a scattered predicate reached 76 to 119 vertices after six rounds with little gain; at about 30 us per vertex (section 64) that is cheap beside a 100,000-row scan (190 ms) and not cheap beside a 3,000-row one. The minimum leaf size of section 64 (`split_min_rows`) bounds it and is still not on by default.
**A defect of mine found on the way:** 45f ended each phase with `use_arithmetic_ranges = false`, left over from when that was the default, so every section after it ran with the range form for arithmetic OFF; it now restores the defaults.
**Not done:** exact extremes of the passing rows (tracking them in `search_leaf` would sharpen the first cut; the sample is used); a predicate whose passes lie in a band inside the column (a cut needs a pure-fail END, so the two cuts that bound the band come one per search); the effect on mixed workloads (section 64's benchmark has not been run with the fallback).

### 65c. The soak now has arithmetic; it found a crash; its control is pinned (2026-12-29)
`tools/soak/soak.cpp` draws about a quarter of its atoms as arithmetic (`col*a + b <op> k`, `col1*col2`, `col1+col2`, `col1-col2`), from a second random stream so the original query mix is unchanged for every seed (4,049 plain and 4,032 mixed queries at 20 seeds, as before). The model computes the arithmetic itself from the doubles the generator drew; a query with an arithmetic atom is compared on the rows whose operand columns all hold plain numbers (section 65), and queries without one on every row, as before. 20 seeds: 2,573 of 4,049 plain queries and 2,505 of 4,032 mixed ones carry arithmetic, 0 failures; 200 seeds: 39,934 and 39,832 queries, 25,180 and 25,023 with arithmetic, 0 failures.
**A crash it found at once.** `--mixed` aborted on `assert(c!='\0')` in `string::operator-()` (string.h): negating a string that holds a NUL byte (the soak's `"a\0b"`) aborts a debug build, from plain row-level arithmetic (`1 - col`, `col2 - col1`) with no range involved, so it predates today's work and no test reached it. Complementing every STORED byte is an exact involution on any value (0 stays 0; a NUL is stored as `00 ff`, so `-"a\0b"` is `9f 00 01 9e`, not the complement of its own three bytes, and negating again restores `61 00 ff 62`; checked on six strings with NUL, `00 00`, `ff` and `01` bytes) and a release build already computed it; the assert, which assumed a number's encoding has no NUL, is removed, and 45f now has NUL-holding strings in its junk.
**A control that did not fire, and what that showed.** With the guard of range arithmetic OFF (`SOAK_NO_GUARD=1`) the mixed soak reported 0 failures at 20 seeds, so the default gate could not see the failure the guard prevents. It does fail at 400 seeds (first at seed 144: got 0 rows, expected 1), about one seed in 150. `make soak` therefore also runs seed 144 with the guard on (must pass) and off (must fail, checked by exit status), so the soak tests itself.

### 66. Point lookups by column 0 seek into a sorted leaf instead of splitting it at every id (2026-12-29)
**The anomaly.** Each `column(0) = id` lookup read the whole leaf, found every other row failing, and split the leaf at the id. Looking up ids in ascending (or descending) order therefore built a chain one vertex deep per lookup, and each later lookup walked all of it: on `generalize`, 1,500 lookups over 100,000 rows took 36 to 74 s ascending and 39 to 70 s descending, against 0.66 to 1.5 s in random order. Symmetric in direction; the prefix-handle path behaves the same; `split_min_rows` (section 64) did not help.
**Change (store.h `search_leaf`, tree.h `optree::column0_bounds`, switches `use_leaf_seek` default on and `leaf_seek_max_run` = 16).** `column0_bounds()` returns closed bytes bounds of column 0 implied by the predicate (a comparison of column 0 with a constant; AND intersects; OR takes the hull only if every branch is bounded; otherwise none). When the bounds are a POINT (lo == hi), the leaf has a sorted part, and binary search (`block::lower/upper`) finds at most 16 matching rows, `search_leaf` reads only that run plus the unsorted tail, and the failures of the tail are not sampled, so the leaf is not split. Counters: `leaves_sought`, `leaf_rows_skipped`, `leaf_tail_rows_read`.
**What I got wrong twice, and the tests that caught it.** (1) Seeking on ranges as well stopped the splits at the range's ends, so a leaf inside the range was never accepted whole (section 54). (2) Seeking on every point stopped a prefix lookup (`w5` among forty values of column 0, about 75 rows) from teaching the index to split on column 0 (section 55). Both need the failures that the seek skips. So only a point that matches a handful of rows is sought. **The limit of 16 is a judgement, not a measurement:** a key with somewhat more duplicates, looked up in key order, can still build a (slower) chain.
**Measured (100,000 rows, 400 lookups, final code, unsorted tail of 13,153 rows present after bulk load):** no chain (one leaf, no interior vertices), about 5.9 ms per lookup, all of it reading the tail. On a merged store (earlier prototype, before the 16-row limit): 4 to 7 µs per lookup. Section 45h, merged store, 300 lookups each way: vertices visited 26,602 / 26,927 / 27,225 (ascending, descending, random) with the switch off, 1,493 on; rows evaluated 505,232 / 10,753 / 5,142 off, 300 on.
**The tail is the remaining cost.** The unsorted tail is read whole on every lookup (merge on read is not allowed: reads write nothing). Merging earlier cuts that, at the price of bulk load (tail allowed to reach 1/4, 1/16, 1/64, 1/1000 of the sorted part: bulk load 55, 66, 113, 766 ms, last lookup 4.5, 0.7, 0.29, 0.025 ms; single runs). `block::merge_fraction` stays 4; changing it is a separate decision.
**Not done:** OR of two ids (hull is wider than a point, so read whole); `IN` lists; joins that issue sequences of point lookups have not been measured with the seek; blockport4 (`rowread`) has the same search_leaf shape and has not had this change.
**Tests.** Section 45h: answers against a model for point, range, OR, `!=`, and a predicate with no bound on column 0, on merged stores and stores with a tail, switch on and off; ascending, descending and random lookups; the control (switch off) must visit at least four times the vertices and evaluate at least four times the rows. Gates, clang++: `make -B check` PASSED, `make soak` 0 failures (control OK), `make harden` exit 0; the gates ran on the same change applied to 30152f7; this commit's parent d5b0578 differs from that only in comments and notes, and the gates were not re-run on it.

### 66b. The section 64 mixed benchmark with the sampled-split fallback and the leaf seek (2026-12-29)
`tools/bench/mixed.cpp` takes `SAMPLED_SPLIT=0|1` and `LEAF_SEEK=0|1` from the environment, and `ARITH=1` appends three two-column arithmetic kinds (17 `c1 + c6 > v`, 18 `c0 * c6 > v`, 19 `c0 + c1 < v`) that `hints()` gives no split, so only the sampled fallback can cut for them. 10,000 rows, 10 rounds, split on read, seed 1, clang++ -O2 with asserts on, one run each, shared machine (read times as ratios). Every combination returned the same checksum for every kind.
- **The 16 original kinds (all single-column comparisons, which the hints already split on) cannot show the fallback**: 4,115 leaves and 12.1 to 12.4 s for all four combinations of the two switches; the seek adds 33 leaves (4,148). So neither switch changes this benchmark, which is what the fallback should do where it is not needed.
- **With the three arithmetic kinds** (19 kinds, 190 queries): 15.1 s (fallback off, seek off) and 15.1 / 15.4 / 15.6 s with the seek on / fallback on / both; 4,106 to 4,148 leaves. Splitting off: 2.3 s. Kinds 17 to 19 cost 135 to 149 ms per query with splitting on (about 4,700 vertices visited per query) against 17 to 19 ms with splitting off (the whole table scanned): the lattice the other 16 kinds have fragmented dominates, and the fallback changes rows evaluated only a little (kind 17: 6,823 to 3,948 over ten queries; kind 18: 960 to 805; kind 19 visited 19,017 to 16,584 vertices) because the leaves are already small.
- **With the section 64 minimum leaf size** (`MIN_ROWS`, needs `-DHAVE_SPLIT_POLICY -DHAVE_SPLIT_COUNTERS`): min 600 gives 28 leaves and 1.37 to 1.43 s for all 19 kinds (kinds 17 to 19: 3 to 7 ms per query); min 2400 gives 9 leaves and 1.53 s. That is below the splitting-off figure (2.3 s), and with it the fallback makes no measurable difference either way (the leaves are too large to cut further). Same checksums as the unrestricted runs.
- **What this says.** The fallback costs nothing measurable on a mixed workload and adds only a few leaves; the cost of mixed queries is fragmentation (section 64), and the minimum leaf size removes it for the arithmetic kinds too. Section 64's suggestion, a default minimum of 600 to 2,400 rows, is supported again with arithmetic in the mix; it is still not the default (owner's decision).
**Not measured:** 100,000 rows with the arithmetic kinds; blockport4; more than one run per setting.

### 67. A release build (NDEBUG) returned every row for every predicate: string.h decoded inside assert() (2026-12-29)
Found while building the benchmark above with `-DNDEBUG`: every kind returned all 10,000 rows with the same checksum. `string.h` ran its decoding parse (`parse(s.begin(), s.end(), ...)` with semantic actions that count and decode) INSIDE `assert(...)` in two places (the count of the encoded form and `std_()`), so with asserts compiled out the parse never ran and every comparison of strings and numbers was wrong. Present on the baseline 1f5e626 too; nothing in the repo builds with NDEBUG (make, bench.py -O2, soak), so nothing noticed. Found by compiling copies of the headers with every `assert(` in one file replaced by an evaluating macro: only string.h cured it. Fix: `const bool parsed = parse(...); assert(parsed); (void)parsed;` in both places. Control: `make soak` now also builds `build/soak_release` (-O2 -DNDEBUG) and runs 3 seeds; on the unfixed string.h it fails on its first query (1 failure), on the fixed one 0 failures in 318 queries; the 20-seed plain and mixed soaks and the mixed benchmark (checksums equal to the asserts-on build) agree under NDEBUG. **Correction and follow-up (2026-12-29, later): the other asserts were read, and a differential run was made.** The sentence above ("about 100 ... not read one by one") overstated the count: outside the self-test blocks there are 65 `assert(` lines in qtl/*.h (store.h 23, string.h 12, interval.h 9, std20_recursive_generator.hpp 5, container.h 4, doc.h 4, lex.doc.h 4, randstream.h 2, lattice.h, number.h, row.h 1 each; the rest of the hundred were in the self-tests, which are not part of a release build). All 65 were read. Pure comparisons of accessors, pointers and sizes: all but the following. (1) container.h 165, 570, 587 call `std_()`, which sets `_opt` lazily, but each is guarded by `!_opt ||`, so it runs only when `_opt` is already set and then changes nothing. (2) store.h 777 and 834 (`root[path()]==l`) and 2065, 2079, 2086 (`lval(...)`) reach the lattice `operator[]`, which CREATES a vertex when the path is absent; in each case the code that follows does the same lookup, so skipping the assert changes nothing (at 777 and 834 an absent vertex would fail the assert anyway). (3) store.h 746 to 768, 809, 983, 1054, 1075 are in the legacy iterator (`DTREE_LEGACY_ITERATOR`), not compiled by default. (4) doc.h and lex.doc.h hold example code with `std::x1`, which cannot compile, so they are not part of any build. Evidence, not only reading: the whole store test built with and without `-DNDEBUG` (clang++ -O1) prints the same 146 lines (timings masked); its own checks are gone under NDEBUG, so this compares the measured numbers (rows evaluated, vertices visited, leaves accepted, answers' counts). Control: the same run with string.h as it was before this fix crashes (exit 139) after 12 lines. **Not examined:** g++; a release build with the optimizer at -O2 or -O3 for the store test (the soak and the mixed benchmark were run at -O2); the legacy iterator.

### 66c. The tail limit goes from a quarter to a sixteenth of the sorted part (2026-12-29)
The leaf seek (section 66) reads the unsorted tail whole on every lookup, so the tail's length is the remaining cost: with a tail of 13,153 of 100,000 rows each lookup took about 6 ms. `block::merge_fraction` (merge when the tail passes sorted/fraction, and is over 64 rows) was 4. Measured on a scratch copy with the fraction and a square-root rule as variables (`tail^2 > sorted * f`), one unsplit leaf (the worst case: before any query has split it), clang++ -O2, one run each, shared machine, 200 random point lookups at the end:
| rows, random insert order | rule | bulk load | tail left | lookup |
|---|---|---|---|---|
| 10,000 | quarter | 6 ms | 677 | 321 us |
| 10,000 | sixteenth | 5 ms | 117 | 71 us |
| 100,000 | quarter | 59 ms | 13,153 | 6.2 ms |
| 100,000 | sixteenth | 69 ms | 977 | 0.42 ms |
| 100,000 | sixtyfourth | 121 ms | 862 | 0.45 ms |
| 100,000 | square root, f=4 | 170 ms | 128 | 0.09 ms |
| 1,000,000 | quarter | 0.62 s | 191,161 | 95 ms |
| 1,000,000 | sixteenth | 0.76 s | 8,559 | 4.5 ms |
| 1,000,000 | square root, f=4 | 4.4 s | 1,983 | 1.0 ms |
Ascending insert order at 100,000 rows gave the same shape (quarter 65 ms and 6.6 ms; sixteenth 58 ms and 0.47 ms). **Change: 16.** Bulk load costs 0 to 23% more, the lookup is 14 to 21 times faster. The square-root rule looks up faster still but its bulk load grows about as n^1.5 (7 times slower at a million rows), so it was not taken. The tail is still read whole, so lookup cost still grows with the tail; only a sorted or hashed tail would remove that (not tried).
**Not measured:** the insert cost with the duplicate check of section 62 (eager mode), leaves after queries have split them (small leaves make the rule matter less), a store read back from a file, an insert-heavy workload that interleaves lookups, g++.

### 68. Exact extremes for the sampled split candidates: measured, not adopted (2026-12-29)
Section 65b cuts a column at the extremes of the SAMPLED passing rows (a log-sized sample, so the extremes lie inside the true spread and the lower piece still holds a few passing rows). The idea: track the EXACT extremes of the passing rows during the scan, so the first cut has no passing row below it and the range form can reject that piece whole. Built on a scratch branch (`exact-extremes`, not on generalize: `search_leaf` tracks per passing row the min and max of each column the predicate reads, only when the hints are empty and `range_prunes()`; switch `use_exact_extremes`); probe `tools/bench/exact_extremes.cpp` on that branch. 100,000 rows (price 1 to 1000, qty 1 to 100), rows evaluated by round, six predicates, one run each.
- **Exact extremes ALONE are worse.** The leaf stops improving after round 2 (the cut is already made, so no further candidate), and ends above the sampled rule on all six predicates: `price+qty > 1060` 4,121 against 1,568 rows; `price*qty < 400` 39,872 against 17,373; `price*qty > 49000` 25,992 against 22,259. The sampled cut keeps chopping into the passing region, which is what refines the leaf.
- **Exact first, sampled when the exact cut divides nothing** (the hybrid): reaches the plateau about one round sooner on three predicates (`price*qty > 49000`: 25,992 rows at round 3 against 50,975; `price*qty < 400`: 39,872 at round 2 against 100,000), the same plateau on three (22,259; 17,378 against 17,373; 70,544; 92,951), and a WORSE plateau on one: `price+qty > 1060` ends at 3,699 rows against 1,568, 24 rounds. `price-qty > 900` reads about 100,000 rows either way (it needs cuts on two columns).
- **Conclusion.** Exact extremes save about one round on some predicates and cost a worse plateau on another. Not adopted; the sampled rule stays. Why `price+qty` ends worse is not understood (the plateau depends on the path of cuts). **Not measured:** other data distributions (this one is uniform), a mixed workload, the cost of tracking in the scan (per passing row, per column: not timed).

### 66d. The seek narrows on further columns: composite lookups (2026-12-30)
**Cause.** The sorted part of a leaf is ordered by the WHOLE row (`merge()` compares framed bytes), so the rows that agree on column 0 are sorted on column 1, and so on. `col0 = x AND col1 = y` is therefore one contiguous run, but the seek of section 66 narrowed on column 0 only, and only when that matched 16 rows or fewer: with 1,000 rows per value of column 0 the whole leaf was read and split at every pair.
**Measured before (`tools/bench/composite_lookup.cpp`, 100,000 rows, col0 100 values, col1 1,000, 600 pair lookups, merged leaf):** random order 2,263 us per lookup, 601 leaves made; ascending 11,253 us, 601 leaves (5 times worse than random; the same chain as section 66).
**Change (block.h `bound_in`, `lower_in`, `upper_in`; tree.h `column_bounds(c)`; store.h `search_leaf`; switch `use_leaf_seek`, `leaf_seek_max_columns` = 8).** Column 0 must still be a POINT (a range is read whole: section 54). Then, while the columns so far are points, the next column's bounds narrow the run by binary search inside it; a range on a later column narrows and stops; a column with no bounds stops. The leaf is sought only if the final run is at most `leaf_seek_max_run` (16) rows, as before. A bound on column 1 alone, `!=`, and an OR whose branches do not share a point on column 0 narrow nothing.
**Measured after (same probe):** merged leaf, random 8.7 us, ascending 6.0 us, 2 rows evaluated and 1 vertex per lookup, 1 leaf at the end (260 and 1,900 times faster). Without merging the tail (977 rows, read whole each time) 1.2 ms. Answers identical in every run (1,203 rows).
**Tests.** Store.h 45i: 14 forms (points, absent values, ranges on column 1, OR with and without a shared column 0, three columns, a bound on column 1 alone, `!=`) against a model, merged store and store with a tail, seek on and off, before and after 900 pair lookups; control: with the seek off the ascending and descending pair lookups visit 6,000 and 6,451 vertices against 300 (ascending 122,942 rows evaluated against 600; random 426 off: once the lattice has learned, whole leaves are accepted without evaluating a row, so rows evaluated is not comparable there). A planted fault (narrowing on column 1 although column 0 is a range) is caught: 2 rows returned for 4.
**A test I changed, and why.** Store.h 55 asserted that the first pass of a two-column prefix lookup (`w5`, 5; about 7 rows per pair in 3,000 rows) reads everything and that the index learns. With the seek the first pass is already cheap and nothing is learned; the aim of the test, cheap prefix lookups, holds by another route. It now runs twice on fresh stores: seek off with the original assertions unchanged, seek on with "the fourth pass reads under a quarter of a full scan" for the two-column prefix (the one-column prefix matches about 75 rows, over the limit, and learns either way). This is a weaker assertion for the seek-on case.
**What the soak did not cover, found while checking.** (1) The soak never used the seek at all: 0 leaves sought in 8,081 queries (plain and mixed, 20 seeds each), because its leaves had no sorted part (they stay small, and the tail is merged only above 64 rows) and its random atoms rarely form a point on column 0. So the gates of section 66 (a805271) and its tail limit (eee1a9a) passed without the soak covering the seek; only 45h passed over it. (2) The soak's own "merge every leaf's tail" step was UNREACHABLE: it ran when `what == 11` and `what` is `g() % 10` (since the soak was written; the merge step was added later in c901462). Now: a separate random stream (the original query mix is unchanged for every seed: 4,049 and 4,032 queries as before) merges the leaves at the start of about a third of the rounds and adds about 1,975 lookups per 20 seeds on the leading columns of stored rows (`col0 = v`, with `col1 = w` and a third column, the last sometimes a range, sometimes two such conjunctions joined by OR), checked against the model: 91 (plain) and 132 (mixed) leaves sought. The planted fault above is caught by the mixed soak at its first seed and NOT caught by 20 plain seeds (its text column and small value pool rarely make the wrong answer), so `tools/soak/seek_control.py` (run by `make soak`) plants it in a temporary copy and requires the mixed soak to fail.
**Not done:** the advisor (index rows with real columns `(a, b, id)` instead of `CONCAT(a,'|',b)`, which serves equality only and breaks numeric order); the tail is still read whole; only 91 to 132 of about 1,975 soak lookups reach the seek (runs over 16 rows are read whole); g++; blockport4.

### 66e. The seek cutoff goes from 16 rows to 256 (2026-12-30)
**Why it was wrong.** `leaf_seek_max_run` = 16 was a judgement made when the seek was first written, and tests (45h, 55) were then fitted to it. A lookup matching more than 16 rows was read whole and split, and the splits had to learn. Swept in a scratch copy with the cutoff read from the environment (`tools/bench/seek_cutoff.cpp`): 100,000 rows, a merged leaf, 1,000 random `col0 = x` lookups, one run each:
| rows per value | cutoff 16 | cutoff 64 | cutoff 256 | cutoff 1,024 | cutoff 4,096 |
|---|---|---|---|---|---|
| about 20 | 686 us, 744 leaves | 14 us, 1 leaf | 20 us | 19 us | 16 us |
| about 100 | 768 us, 755 leaves | 780 us, 755 leaves | 79 us, 1 leaf | 90 us | 75 us |
| about 1,000 | 786 us, 100 leaves | 711 us, 100 leaves | 732 us, 100 leaves | 988 us, 43 leaves | 696 us, 1 leaf |
Up to 100 rows a value the seek is 9 to 45 times faster; at about 1,000 rows (10 repeats per value) it is a tie: reading whole starts at about 4 ms a lookup and learns down to 316 us in the last tenth, the seek stays near 700 us (most of which is yielding the 1,000 rows). More repeats per value would favour learning (not measured). With unique keys the cutoff does not matter (single-column ids and composite pairs: run of 1 or 2 rows). The 19-kind mixed benchmark (section 66b) is unchanged at 16, 256 and 1,024: 16.3 to 16.6 s, 4,133 leaves, identical checksums (almost no point lookups on column 0).
**Change:** 256, the 100-row band with margin; about the figure the section 64 unit costs suggest (a vertex visit is about 300 row evaluations, a learned split leaf about two visits). **What it costs:** a prefix lookup matching up to 256 rows no longer teaches the index. Store.h 55's one-column prefix (about 75 rows) learned down to 0 rows evaluated; now it reads about 140 rows per lookup (the run and the unsorted tail: 5,613 rows over 40 lookups on every pass). The assertion for it is now "a pass reads under a quarter of a full scan" with the seek on (the original, "learns" and "0 rows evaluated", stays for the seek off), like the two-column prefix since 66d: a weaker assertion, and a design preference (a prefix should learn) given up for a measured cost. The tail (65 to 187 rows here) is now as large as the run, so the tail is the next cost.
**Not measured:** more than about 10 repeats per value; whether the learned lattice helps later range queries; blockport4 (its row scans are cheaper: a larger cutoff may not pay there); g++. **Not built:** a rule that adapts to repeats (seek the first time a key is asked, split when it comes again).

### 66f. The unsorted tail of a sought leaf is filtered by the bytes of its columns (2026-12-30)
**Cost.** A sought leaf still read its unsorted tail whole: each tail row was expanded and evaluated, about 0.5 us a row. With the tail limit at a sixteenth (66c) a 100,000-row leaf carries up to about 1,000 to 6,000 tail rows, so every lookup cost 0.4 to 1.2 ms against 6 to 9 us on a merged leaf; with the cutoff at 256 (66e) the tail was as large as the run.
**Considered and not built:** keeping the tail sorted (several sorted runs of row indices, merged like a log-structured tree). It would take a lookup to about 10 us, but it touches `insert`, `merge`, erase, splitting and saving, and every one of them depends on `sorted_`; it is left until the cheap step below proves too slow.
**Change (store.h `search_leaf`, switch `use_tail_prefilter`, counter `traversal_stats::tail_prefiltered`).** When a leaf is sought, `column_bounds(c)` of each column 0 to `leaf_seek_max_columns` - 1 (the same closed byte bounds the narrowing uses) are kept, and a tail row is rejected, before it is expanded or evaluated, if the bytes of any bounded column lie outside its bounds or the row lacks the column. This is sound by construction: the bounds are necessary conditions for any row that can satisfy the predicate (a comparison on a missing column is unknown, so a row without it cannot pass; an OR has a bound only if every branch has it). No change to how the block stores anything; reads still write nothing.
**Measured (`tools/bench/composite_lookup.cpp`, 100,000 rows, 977-row tail after a bulk load, 600 lookups):** composite pair lookups 1,165 to 1,232 us -> 67 to 71 us (random and ascending), unique-id lookups 370 to 710 us -> 48 to 66 us, rows evaluated per lookup 978 -> 1 or 2. A merged leaf is still 6 to 9 us: what remains is the prefilter walking about 1,000 rows at about 60 ns each.
**Tests.** Store.h 45j: 210 lookups (pairs, a range on column 1, the hull of two points on column 1) on a store with an unsorted tail, against a model, prefilter on and off; control: rows evaluated 59,542 off, 1,380 on (43 times fewer), 58,162 tail rows rejected by their bytes. Planted fault (the comparison made `<=` instead of `<`, rejecting a row equal to the lower bound): caught by 45i (point lookups return 0 rows for 2) and by the mixed soak at its first seed; `tools/soak/seek_control.py` now plants this fault as well as the narrowing fault, and `make soak` requires the mixed soak to fail on each.
**Not done:** a sorted tail (above); the soak reaches few prefiltered rows (its leaves are small); blockport4; g++.

### 66g. The soak now reaches runs of 17 to 256 rows (2026-12-30)
**Gap.** The soak never reached the cutoff of section 66e: counting the sizes of the runs the seek narrows to (scratch copy of store.h with three counters), the soak of d05158f narrowed 214 runs of at most 16 rows and 0 of 17 to 256 (plain; 303 and 0 mixed), so raising the cutoff from 16 to 256 passed the gates without the soak covering it. Its leaves stay small and its value pool has 10 numbers.
**Change (tools/soak/soak.cpp, the second random stream).** One seed in three starts with a bulk load of 300 to 1,500 rows whose leading column takes 2 to 31 distinct values (runs of tens to hundreds of rows), merged half the time; the later inserts then leave a tail. Up to four lookups a round (was two). The original query mix is no longer unchanged for seeds with a bulk load (the model is larger, so `model.empty()` conditions differ): 4,042 plain and about 4,030 mixed queries at 20 seeds, 0 failures.
**Runs reached, 20 seeds:** at most 16 rows 494 (plain) and 975 (mixed); 17 to 256 rows (sought) 54 and 46; over 256 (read whole) 1 and 9. **Cost:** CPU time of 20 plain seeds 3.0 s to 12.4 s, mixed to 18.9 s (the model is checked row by row for every query); `make check` does not run the soak. Other settings tried: 1 seed in 4 up to 1,000 rows (5.5 s; 11 and 8 runs of 17 to 256), 1 in 2 up to 2,500 (24.7 s; 150 and 142).
**Not done:** the soak does not report the run sizes (that needs engine counters; the figures above come from a scratch copy); it does not time anything.

### 70. Coverage, the store test by section, a counter gate, and switch combinations in the soak (2026-12-30)
Design: `TEST_SUITE_DESIGN.md` (broad coverage, minimal redundancy, sporadic coverage of reliable code, and the three streams: the gate, exploration, performance). What was built and measured so far:
**Coverage tool** (`tools/coverage/coverage.py`; reports in `tools/coverage/out/`, not committed). llvm-cov at -O0, one run per manifest test, per soak mode and per store SECTION. First complete report: 76.0% of 12,382 executable lines and 81.1% of 1,379 functions of qtl/ and re_and/ reached by some test. Never reached: all of `radix_map.h` (208 lines) and `iocommon.h` (109), 138 of 144 lines of `randstream.h` (the fuzz generator), 15 of 16 of `ioerror.h`; 652 of 3,002 lines of `store.h` (printers and dumps, an older coroutine search `co_search_leaf`, `co_search_vertex`, `cosearch`, `lval::iterator::begin`, `store::begin`/`end`, the fuzz harness `rndrow`, `rndstring`, `LLVMFuzzerTestOneInput`, a const `lattice::operator[]` that creates a vertex); large gaps in `interval.h` (422 of 1,110), `number.h` (302 of 1,060), `path.h` (207 of 323), `string.h` (192 of 646). `tools/coverage/classify.py` sorts the unreached functions by a text search (not a call graph): 24 dead (no other reference), 48 called only from unreached code, 37 debug, 44 test support, 13 named only in declarations, and 93 "call site reached, function never ran", which is mostly same-name overloads of code that does run (noise). By lines alone no test is redundant except the twin soak runs; the cheapest store sections add 11 to 33 lines of their own (47, 38b, 45e, 37, 43, 42, 53, 56). A run that aborts writes no profile (store section 45d did): its coverage is UNEVALUATED, not zero.
**The store test by section** (store.h, `dtree_section`: `DTREE_SECTIONS=45i,55` runs only those sections, `DTREE_LIST_SECTIONS=1` lists them, unset runs all as before). 34 sections. Run alone each (at -O1, 6 at a time) all passed except 45d, and their CPU times add up to about 64 seconds, against about 35 minutes for the monolithic test at -O0 on a loaded machine: most of the time of the full run is not the sections but one static store that the earlier sections fill (section 44's comment says so: "the backing store is shared across qtl::test instances in this binary"). 45d failed alone for two reasons: its "every row stored once" pass drew random rows that could repeat (a leaf holding a row twice cannot count its different rows, so whether ANY leaf was counted whole depended on how earlier sections had split the store), and rows left by 45c blocked it; the pass now skips repeats and the section clears the store first. After that all 34 pass alone and in ordered combinations. Not measured: the isolated run at -O0; what the shared dirty store catches that isolation does not (kept as one full run in the sporadic tier of the design).
**Counter gate** (`tools/bench/counters.py`; baseline `tools/bench/counters.baseline.json`): the traversal counters of the seeded 19-kind mixed benchmark (vertices visited, pruned, rows evaluated, rows yielded, checksum per kind; leaves and vertices at the end) compared EXACTLY; the workload is run twice and must give identical output. Controls: with `SAMPLED_SPLIT=0` or `LEAF_SEEK=0` the gate reports 20 differences and exits 1. Times are not recorded (advisory). Only one workload so far; the lookup probes (unique ids, composite pairs, the cutoff sweep) are not in it.
**Switch combinations in the soak** (stream B4, `draw_switches` in tools/soak/soak.cpp, second random stream): each query draws the switches `use_leaf_seek`, `use_tail_prefilter`, `use_sampled_split_candidates`, `use_arithmetic_ranges`, `use_leaf_ranges`, `split_on_read` (on three times in four; a third of the queries with all on); the answer must equal the model's. 20 seeds: 64 of 64 combinations visited (plain) and 63 of 64 (mixed), 0 failures. The planted-fault controls (`seek_control.py`) still fail the mixed soak. `use_canonical_range_guard` is excluded: it is the soak's deliberately unsound control.
**Same inputs for comparison, different inputs for exploration (owner, 2026-12-30), and the lesson that taught it.** The first version of the switch randomizer and the bulk phase changed what EVERY seed generated: the model became larger, so the `model.empty()` conditions of the first stream differed, and `make soak` failed at once because the pinned control seed 144 no longer failed with the guard off (the first seed that did was 40, and only 1 seed in 400 does against about 1 in 150 before). So the soak now has two profiles. The PINNED profile (default; the gate) generates exactly the inputs it generated before (4,049 plain and 4,032 mixed queries, 91 and 132 leaves sought, seed 144 works) and prints a digest of every query, insert, delete and merge it makes (`inputs digest`); `tools/soak/digest_check.py` compares it with `tools/soak/digests.txt` and fails if the generator changed, so results, counters and control seeds stay comparable run to run. The EXPLORE profile (`--explore`) adds the bulk phase, four lookups a round and the drawn switches, all from the second random stream and only when the flag is given (the second stream is not consumed otherwise). `tools/soak/guard_control.py` tries the pinned seed and, if it stopped failing, searches seeds 1 to 600 and names the new one, so a stale pin is reported with its repair. `make soak` runs the pinned profile (digest check), the explore profile (answers equal the model; more seeds with `SOAK_SEEDS`), and the controls; `make counters` runs the counter gate.
**Planted-fault pilot** (`tools/coverage/mutation_pilot.py`, 2026-12-30: 8 faults in string, number, interval, block, tree and store, each unit, including each store section alone, 54 units): one fault per run, a unit "kills" it by failing. Results: `merge_order_reversed` 24 units, `bound_upper_off` 16, `tail_prefilter_off` 11, `string_complement` 6 (number, sql, string:corpus, number:corpus, sql:corpus, store:48), and three faults caught by ONE unit each: `affine_hint_flip` (store:45f), `plain_number_wrong` (store:45g), `seek_narrows_past_range` (store:54, a learning-only fault), and `interval_guard_off` (only the pinned mixed soak seed 144; no test asserts the switch defaults, so a defaults test is cheap protection). Finding: the stdin-driven tests (string, number, interval, expr, container, sql, out) do nothing when run with stdin=/dev/null as the manifest does; their real test is the corpus replay in phase 2 of `make check`. The first pilot run treated them as units under /dev/null and `string` appeared not to kill `string_complement`; with a `<name>:corpus` unit (sorted corpus files on stdin) `string:corpus` kills it. The corpora are tiny (string 450 B, number 284 B, interval 183 B, expr 193 B, container 69 B); line coverage rose from 76.0% to 78.7% (9,750 of 12,382) when they were counted. Units that kill none of the 8 (out, string, container, interval, expr, re_interval, date, most store sections) are NOT shown redundant: the faults cluster where work was done, so this says only that eight faults cannot tell those units apart. Plain-line redundancy: only the twin soak pair adds nothing unique by lines. Unevaluated: faults in parsing, output, containers, dates. **Second guards (2026-12-30, branch test-guards).** `interval_guard_off`: store section 36d asserts the 13 shipped defaults (switches, seek run 256, columns 8, merge fraction 16, merge_min_tail 64); it guards the default value only, the guard's logic with the switch on is still tested by the pinned soak seed. `plain_number_wrong`: `plain_number_tests()` in number.h (16 plain values, 6 canonical-but-not-plain, garbage bytes) runs under /dev/null in the manifest; planted, it fails at once. `affine_hint_flip`: section 36e, no store, a table of 10 hand-worked hints (both signs of the coefficient, four operators) plus equality; planted, it fails. `seek_narrows_past_range` (learning-only: a range on column 0 then seeks and stops splitting at its ends): `make counters` sees it (20 differences; lattice 1,923 leaves against 4,133). Every control was run on a scratch copy with the fault planted; each fails.

**Stream B explorer** (`tools/fuzz/explore.py NAME [--seed S] [--runs N]`, 2026-12-30). The stdin-driven tests' corpus is not checked in: `make` generates `fuzz/NAME.in/` from the test's own `fuzz` mode, a few hundred bytes, and phase 2 of `make check` shuffles it into one stdin of which the test reads about the first 1,000 bytes, so a larger corpus would only change which 1 KB a run sees. The explorer instead generates inputs (mutated corpus lines, strings of dictionary tokens, random bytes; seeded, run k of seed S is always the same input) and runs the sanitizer build on each; a finding is a wrong exit status, a signal, or a timeout, saved under `tools/fuzz/findings/` and grouped by signature. Costs measured: every run first repeats the test's fixed startup checks (number 3.6 s plain, 11.4 s sanitizer; container 2.6 s; string, expr, out instant), so number/interval/sql/container explore little per hour. Reach, same 300 inputs against the corpus alone (lines of qtl/ executed, -O0 coverage build): string 360 vs 325, expr 2,058 vs 1,872, out 300 vs 300 (stdin does not drive `out`). Result of the first runs (seed 1, 300 inputs each, sanitizer builds): string, expr, out, 0 findings; container (100 inputs) and number (60) 0 findings; interval and sql not run (startup over a minute with other jobs running). 0 findings is not a clean bill. Control (`tools/fuzz/explore_control.py expr`): an abort planted on a line of expr.h that the explorer's inputs reach and the fixed corpus does not (the corpus passes the planted build; the explorer finds it in 27 of 300 inputs, from the first). Only one line qualified for expr and none for string by the script's simple statement pattern, so the control is shown for expr alone. Not a gate: it finds crashes and sanitizer reports, not wrong answers. Unreached-code leads (`tools/coverage/classify.py`, regenerated 2026-12-30 on the refreshed coverage, `tools/coverage/out/UNREACHED.md`, not tracked): 19 functions DEAD (no call site anywhere, e.g. `block::compare_rows`, `number::sgn`, `string::plength`, `out.h setindent`, `fileno_hack`, the iocommon `input()` overloads) and 3 more with a shared name; 37 reached only from unreached code; 33 debug; 59 whose call site ran but the function never did (to read, not to delete). Nothing has been removed: a function nothing calls may be public API.

**Paired old/new runner** (`tools/bench/ab.py OLD_REF NEW_REF`, 2026-12-30). Exports two git revisions, builds NEW's `mixed.cpp` against each, runs old, new and a second copy of old in every pair with the order rotated, and reports per kind the new/old median and range over pairs, with a noise band measured from old against old (at least 3%). A verdict needs every pair to agree and the median outside the band. The first version used "every pair agrees" alone and failed its own control: a revision against itself showed 'slower in every pair' on 4 of 19 kinds at 4 pairs, as chance gives (1 in 8 per kind). Controls with the band: HEAD against HEAD, 5 pairs: no verdict on any kind, bands +-8% to +-42% per kind and +-7% on the sum (this machine, 3,000 rows: a single kind needs a change of tens of percent to be seen; counters need none); a805271~1 against a805271 (the leaf seek), 10,000 rows, 4 pairs: kind 1 (unique-id lookup) 0.485, 'faster', kind 6 'faster', the rest not distinguished, answers identical, exact counters different on 16 of 16 kinds. Counters are the evidence; times are the advisory second opinion.

**Impact planner** (`tools/gates/plan.py`, dry run, changes no gate; 2026-12-30). A unit is needed when it executes a line the change touches (per-unit lcov of the coverage run; the change is the diff of the stamped version of each source, `tools/coverage/out/STAMP.json`, against the working tree). A declaration or default (no executable line) follows its identifiers to the units that run code naming them; an executable line no unit reaches asks for everything; the floor is the manifest tests but store, with each stdin-driven test as its corpus unit. `coverage.py` now stamps every build with a git blob per source and discards its cache when a source has changed since (before, it reused binaries and profiles whatever the sources were: a stale-cache hazard). Validation (`plan.py --validate`) against the 8 planted faults of the pilot: the rule selects EVERY unit that killed each fault (recall 8 of 8, after adding `soak_mixed_144` to the coverage units: without it the four faults it caught were missed, which is what the check is for). Precision is poor where a line is executed widely: units selected / units that killed: string_complement 15/6, plain_number_wrong 12/1, interval_guard_off 15/2, merge_order_reversed 24/24, bound_upper_off 24/16, affine_hint_flip 41/1, tail_prefilter_off 12/11, seek_narrows_past_range 19/1 (of 56 units). Executing a line is necessary for noticing a fault there and far from sufficient. Eight faults chosen by the author are a weak test of recall, so the next control was random mutants (`tools/coverage/random_mutants.py generate 7 12`, then the pilot, then `analyze`): one operator swapped (== != < <= > >= && || + -) on a line some unit executes, outside the self-test region, in a build that still compiles. Result, 12 mutants: 7 KILLED (by 1 to 41 units each), 5 SURVIVED, 0 unevaluated; of the 7 killed, the impact rule selected every killer (recall 7 of 7; selected 3 to 42 units per mutant). Survivors, read by hand: rand7_9 (tree.h:1591, `a==0 ||` to `&&`) EQUIVALENT for answers (a = 0 gives a non-finite cut and the function returns false anyway; an infinite a only places a harmless split hint); rand7_11 (tree.h:617, `i<n &&` to `||`) EQUIVALENT (`t[n]` is the terminating NUL); rand7_6 (string.h:818, `size() > 1` to `>= 1`) and rand7_7 (tree.h:1420, `&& identifier &&` to `|| ...`) probably equivalent but NOT proven (a one-byte string cannot match the 0xff pattern; only column nodes carry all-digit identifiers), so they are listed as undetermined; rand7_5 (expr.h:672, `cl == op::less` to `!=`: a chained comparison `1 < x::x < 3` lost its lower bound) was a REAL GAP: the stdin-driven expr test only prints, nothing compared the result. Closed with four exact-text cases in expr.h's syntax tests (both operators on both ends); planted again, they fail with the lost bound shown; the pilot now has expr and expr:corpus kill it. Mutation score on this sample: 8 of 12 killed after the fix, 2 equivalent, 2 undetermined. Twelve mutants from one seed say little about the rest: repeat with other seeds before trusting 'recall 100%'. **Seed 8 (12 more):** 8 killed, 4 survived; the rule selected every killer (16 of 16 over both seeds). Survivors: rand8_5 (interval.h:1251, `&&` to `||` in `interval::rand`, a helper only unreached code calls: dead code); and three that change NO answer, only what the engine does: rand8_1 (store.h:2279, the count shortcut refused at `min_columns == need_columns`), rand8_8 (tree.h:1389, nested arithmetic refused for range answers, so nothing prunes), rand8_9 (store.h:2406, a statistic counted with the wrong sign). Only a counter can see those, and the counter gate had four counters on 19 query kinds with no COUNT and no nested arithmetic. Fix: `tools/bench/counters_all.cpp`, a second workload of the gate (`counters.py` now runs both): 10 queries (point seek, composite, range, non-sorted column, affine, nested arithmetic, four COUNTs including `COUNT(x)` with need = the leaf's columns) on 6,000 rows with an unsorted tail, every one of the 13 traversal counters per query, and an answer checksum; determinism checked by two runs as before; the original workload's part of the baseline is byte-identical. Control (`tools/bench/counters_control.py`, three mutants planted in scratch copies, the gate run against this tree's baseline): the clean gate reports 0 differences and each of rand8_1, rand8_8, rand8_9 is reported (1, 7 and 2 differing counter groups). A first attempt had the workload without `need = 4` COUNT queries and rand8_1 was NOT seen: the query set must reach the equality case. Counter-only faults are now guarded by `make counters`; they are still invisible to `make check`. **Seed 9, the layers not yet evaluated** (`random_mutants.py generate 9 12 --files expr.h,sql.h,out.h,container.h,date.h,string.h,path.h,lint.h`, drawn round-robin; none fell in out.h or lint.h, whose candidate lines are few): 7 killed (one of them, rand9_3 in container.h, by a BUILD BREAK: the container test does not compile with it, so `make check` stops at the build; `analyze` now says so and does not call it unevaluated), 5 survived. Read by hand: rand9_4 (date.h:106, `secs >= 0` to `> 0`) EQUIVALENT (both give 0 at secs = 0); rand9_9 (container.h:467) is a mutant of the container test's own skip-scan comparison, which can only differ when the scanner is already wrong: equivalent while the code under test is right, and a flaw of the generator (the helper sits above the self-test marker); rand9_2 (sql.h:285, `&&` to `||`: every column of a known type, not only numeric ones, is wrapped in NUMERIC_TO_STRING for `SELECT *`), rand9_6 (path.h:293, `r != p.end()` to `==`: `path::admits` skips its prefix comparison, so a row outside the prefix would be admitted; 36 units execute the line and none fails, so every tested row already carries the prefix, or dedup_search drops the others later) and rand9_8 (sql.h:702, which nodes the join substitution walks, reached by 2 units) are UNDETERMINED, candidate gaps, not proven. All three seeds together: 36 mutants, 23 killed, 13 survived (1 real gap fixed: expr chained comparisons; 3 counter-only faults now seen by the counter gate; 4 equivalent, 1 dead code, 1 test-helper mutant, 5 undetermined), killers the impact rule would have missed: 0 of 23. **The five undetermined ones, settled (same day), each by running the mutant against the original:** rand9_6 (path.h:293) was a REAL GAP: `qtl::test` compares the model with the store row by row, and with the prefix comparison skipped the model returned rows outside a handle's prefix, but no section read a prefix handle over a store holding several prefixes. New section 36f (rows (A,0..5) and (B,0..5); prefixes A, B, C return 6, 6, 0) passes on the real tree and aborts on the mutant (`!(m!=m.end())`, store.h). rand9_2 (sql.h:285) was a REAL GAP: with the mutant `SELECT *` shows a varchare column '12' as -39.89; the existing tests had no typed columns. Two exact-output checks added to the SQL tests (table typed_cols; a first name, s6, collided with an existing table and made two unrelated checks fail), they fail on the mutant. rand7_6 (string.h:818): NO observable difference (one-, two- and three-byte strings of every first byte iterate to the same characters, 768 inputs); equivalent as far as iteration goes. rand9_8 (sql.h:702): equivalent for every identifier the parser produces (non-column nodes that have an identifier are function and name nodes, which start with a letter, so `stoi` throws and is caught); argued, not run. rand7_7 (tree.h:1420) is a DEREFERENCE OF AN EMPTY OPTIONAL: plain -O1 runs do not notice, but the harden build does (libc++ hardening assertion `this->has_value()` in sections 45f and 45c), so `make harden` kills it and the PILOT cannot, because the pilot never builds with sanitizers or library hardening. Lesson: a mutant that is undefined behaviour is invisible to a pilot made of plain builds; a hardened unit set would be needed to score such mutants. The unexplained abort in 36f (reading every row through `qtl::test` with the expression TRUE) was explained the same day, by the plan: a named handle changed nothing (not a lifetime problem); the abort happened with ONE stored row, for TRUE and for `col0 >= 'A'` on strings, and not for `col0 >= 0` on integers; the assertion's own message printed the extra row, `{"A0","a1","22"}`, which my section never stored. The MODEL (`model::base`, static) is filled by the preamble of `main` before any section runs, and `store::root.clear()` clears the store only; `qtl::test::clear()` clears both. 36f now calls `pl.clear()`, every case then agrees (1 to 20 rows, one or two prefixes, strings or integers, TRUE or a comparison), and the all-rows read is part of the section. 36f had passed its A, B and C reads before only because the leftover rows carry other prefixes. Checked afterwards (same day, by reading the sections): sections 37 to 45c never clear, so model and store both start with the preamble's rows and stay in step; sections 45d and 45f to 45j do call `store::root.clear()`, and each reads only the store half of its `qtl::test` (`epl.s[...]`), the pair being used to write; so no other section was exposed, and in those six the model stays silently out of step with the store, harmless because nothing reads it.

**Audit for the number encoder's class of fault** (2026-12-30): a comparator with a one-sided null case, used inside `upper_bound` over a table that tests sampled thinly. Every table search in the library is in number.h (four `upper_bound` sites, all through `p::cmp`, now fixed); radix_map.h is third-party and unreached by any test; block.h uses plain binary searches (their own tests and the soak). The `const char*` overload of `p::strcmp` still has the old inverted signs; nothing calls it (both members of `p` are `string_view`s), so it cannot mislead today. date.h already sweeps every day from 0000-01-01 to 9999-12-31. For numbers, a sweep over EVERY exponent (-6176 to 6144) x EVERY digit length (1 to 34) x three digit patterns (1,256,742 round trips from the stored bytes): the fixed code is wrong nowhere (1.6 s at -O1), the unfixed code wrong at exactly the same 13 exponents and at every length (1,316): no second fault along the digit-length axis.

**Results cache, coarse version** (`tools/gates/cache.py`, a dry run, 2026-12-31; asked by the owner: can a test run only if it or something it calls changed since it last passed?). A manifest test's fingerprint is the sha1 of the CONTENTS (not modification times) of every project file in its `NAME.test.out.d` (the dependency list `make -MMD` already writes; system headers are not in it), `test.cpp`, the makefile (flags), the test's `tests-manifest` line, the files of its corpus `fuzz/NAME.in/`, and the compiler's version line. `status` prints RUN or SKIP with the file that changed; `record NAME` stores the fingerprint and is called only after NAME passed; the soak units (random inputs: a pass says nothing about the next seed) are never skipped and refuse to be recorded; a test with no `.d` file has unknown dependencies and always runs. Control (`tools/gates/cache_control.py`, a fake project of two tests with different dependencies): after recording both SKIP; a touch changes nothing; an edit of a header only X includes runs X and not Y; an edit of a header both include runs both; an edit of, or a new file in, X's corpus runs X alone; an edit of the makefile runs both; a changed expected exit code runs that test alone; a forgotten stamp runs that test. The first run of the control FAILED (every test RUN): `record` died silently when `tools/gates/` did not exist in the fake project, and the control did not check that `record` succeeded; both fixed, the control now fails on a failing `cache.py` call. What it cannot see: files read at run time that the compiler does not list, environment variables, and randomness. Granularity is the whole header: `store.h` is included by nearly every test, so any edit of it reruns nearly everything; finer skipping is the job of the line-level planner (`plan.py`, still a dry run). Not wired into `make check`: that, and a full run before every push, are the owner's decision.

**A static call graph** (`tools/coverage/callgraph.py`, 2026-12-31; the owner thought it a good tool to answer questions, none in particular). Built from the LLVM IR (-O0, no inlining) of each distinct test binary: 33,759 functions, 64,097 direct call edges, 208 functions with indirect calls, 2,568 with an address taken, in under a minute; names joined to source lines through the mangled names in the lcov files; the coroutine clones (.resume/.destroy/.cleanup) folded into their function. Commands: `callers`/`callees NAME [-d N]`, `reach UNIT`, `dead`. A direct-call graph is a LOWER bound on who calls whom, so `reach` measures how much: of the library functions each unit actually ran, the graph (from main and the static initialisers, edges of that binary only) reaches by direct calls: number 100%, block 99%, date 100%, interval 100%, out 100%, string 100%, store sections 90 to 92%, soak 85%, sql 83%, expr 52% (the Boost.Spirit parser calls through function objects); following the address of a function a reachable function takes raises these to 99% (store, soak), 94% (sql), 98% (expr). A first version merged every binary's `main` into one node and reported higher figures (expr 77%): the figures above use each binary's own edges. The remaining blind spots are indirect calls through objects and coroutine resumption. Dead code: the graph and classify.py's text search answer different halves (they share one function of 22 and 23): the graph holds only functions the compiler EMITTED, and an unused inline, template or member function is not emitted (number::sgn, string::plength, block::compare_rows are not in the IR) so only the name search finds those; the graph finds emitted, non-inline header functions nothing calls (`qtl::operator&(kleen, bool)`, `begin(kleen)`, `end(kleen)`, ...); false positives are entry points the runtime calls (`__asan_default_options`) and a test's `main`. **Two compilers in the gate** (owner, 2026-12-31: new code should compile on both; tests of code we expect to work may alternate between them; a fix is tested with both). `tools/gates/run.py` now takes `--cxx` (default: clang++ and `/opt/homebrew/bin/g++-13` when present), `--rotate ID` (default the date) and `--both`: every needed binary is BUILT with each compiler (`mutation_pilot.run_fault(..., build_only=True, cxx=...)`), the units RUN on the primary chosen by a hash of the run id (alternating from day to day), and a unit that failed its last run is kept in `tools/gates/failed.json` (git-ignored) with the compilers that failed it and runs on every compiler until it passes on all; `DTREE_FAILED_FILE` moves that record. Control (`tools/gates/compiler_control.py`): the primary is a function of the id and both compilers get it over 28 consecutive days; the failed-unit record keeps, moves and clears as specified (5 cases); a real run of `number` and `date` builds with both, runs on the primary only, runs on both with `--both` or when recorded failed, and clears the record once it passes on both. `g++-13` on this machine (GCC 13.4.0, Homebrew's libstdc++) builds `store.h` in 9 s and passes `number`, sections 36d to 36f, 54 and 46, `make counters` (0 differences, the portable shuffle) and `make soak`. NOT covered: the sanitizer build (`make harden`) is clang-only here; the manifest tests of `make check` run on one compiler per run (the makefile's `CXX`), which `run.py` does not yet drive.

**Invariant checkers** (`block::check()` in block.h, `store::check()` in store.h, called by the soak; 2026-12-31, the owner's design point: make behaviour follow from simple provable properties, and have a break name the property). `block::check()` returns "" or the first violated invariant, named: (1) `offsets_` has one strictly increasing start per row, the first at 0, inside the bytes; (2) the bytes frame exactly `n_` rows and the iterator every reader uses agrees with `offsets_`; (3) `sorted_ <= n_` and the sorted prefix is in ascending order of framed bytes (strictly when `sorted_distinct_` says the rows are pairwise different); (4) the summary is SOUND against the rows: count exact, `min_cols` not above the rows' fewest columns, and for every column some row has a range that contains the rows' range. The first version of (4) demanded equality and was WRONG: the soak's first block test flagged every half of `split_sorted_column0`, which gives each half the parent's summary for all columns but column 0 on purpose (DESIGN_NOTES 66: wider, never narrower; a narrower summary loses rows, a wider one only costs a shortcut). `store::check()`: no null vertex, the root exists, every leaf passes `block::check()`, and ROUTING: every row stored in the leaf at path p routes to p (`route()`, the rule inserts, deletes and splits use); a row that does not is one a search can skip, because searches prune by path. Tests: block.h runs 1,404 healthy blocks built by insert, erase, erase_rows, merge, both splits and adoption (quiet), and 11 kinds of damage through a friend accessor (each named under its invariant), and a deliberately WIDER summary (not reported); store.h section 36g grows a lattice of 90 split leaves (quiet), puts one row in the wrong leaf (`store 3`), adds a null vertex (`store 1`), and checks that the lattice is healthy again when the damage is removed. Soak: after every operation the leaves whose `generation()` changed are block-checked (names the operation); the whole lattice with routing is checked after the bulk load, every fifth round and the last, and at ANY failure (a diagnosis line: 'the lattice at the failure'). Cost, measured: checking the whole lattice after every operation made the explore profile 8 times slower (120 s against 15 s) and after every round 5 times (the second-stream merge was the big one: a full check there ran in a third of all rounds); the final arrangement costs 24 to 26 s against 15 s, about 15,000 checks per profile; the pinned profile's inputs and digests are unchanged (the checks draw no random number). Planted faults, each named by the invariant and not by a wrong answer later: reversed merge order ('block 3: rows 0 and 1 of the sorted part are out of order', after the merge), a dropped `min_cols` update ('block 4: summary min_cols ... is more than the rows' fewest columns', at the very insert), a flipped comparison in `route` ('store 3: row 0 of the leaf at path ...', at the failing lookup). No violation in about 15,000 checks on each of the plain and mixed explore profiles.
**The incremental gate on this change** (first use on real work): the planner's first answer was 'everything', because an executable line no unit reaches asks for everything and the baseline did not yet contain the hygiene swap's unused overload; the rule is right and the baseline was stale, so the coverage baseline is now refreshed after every push (`coverage.py build run export` at the pushed commit, about 10 minutes). Against a fresh baseline the plan for this change was 22 units (the floor, the units that executed a neighbouring line, the new section 36g which has no coverage data and so always runs, and the soak units because soak.cpp changed); `tools/gates/run.py` built every needed binary with clang++ and g++-13, ran the 22 on clang++ (the primary for that day) and passed in 1 min 37 s, where the full `make -B check` takes about 50 minutes. Why that selection is sound here: the change ADDS functions, and no existing unit can be affected by code it never calls; the units that call them (the block test, the soak, 36g) all ran. A change that EDITED a shared function would select by the lines it executed. interval and sql, whose start-up is slow, ran inside that minute and a half as part of the floor; the start-up that remains a cost is the explorer's, one per input (an environment switch that skips the fixed start-up checks when exploring would remove it; not written).

Uses not yet made: using the graph to explain WHY a unit does not reach a function (the chain of callers that stops), and to review a change by its callers before editing. **Portability (Chris's Claude, 2026-12-30):** the gate reported 20 differences on Linux with either compiler, because `mixed.cpp` built its table with `std::shuffle`, whose order differs between libc++ and libstdc++; the baseline was a property of the standard library. Both programs now use a hand-written Fisher-Yates over `mt19937_64` (the engine's sequence is specified by the standard); the baseline was regenerated (it changed: the tables are different permutations), the controls were rerun (clean 0 differences; `SAMPLED_SPLIT=0` and `LEAF_SEEK=0` still 20; the three counter-only mutants still seen). Not yet confirmed on Linux or with g++.
**Planted-fault pilot** (`tools/coverage/mutation_pilot.py`, 2026-12-30: 8 faults in string, number, interval, block, tree and store, each unit, including each store section alone, 54 units): one fault per run, a unit "kills" it by failing. Results: `merge_order_reversed` 24 units, `bound_upper_off` 16, `tail_prefilter_off` 11, `string_complement` 6 (number, sql, string:corpus, number:corpus, sql:corpus, store:48), and three faults caught by ONE unit each: `affine_hint_flip` (store:45f), `plain_number_wrong` (store:45g), `seek_narrows_past_range` (store:54, a learning-only fault), and `interval_guard_off` (only the pinned mixed soak seed 144; no test asserts the switch defaults, so a defaults test is cheap protection). Finding: the stdin-driven tests (string, number, interval, expr, container, sql, out) do nothing when run with stdin=/dev/null as the manifest does; their real test is the corpus replay in phase 2 of `make check`. The first pilot run treated them as units under /dev/null and `string` appeared not to kill `string_complement`; with a `<name>:corpus` unit (sorted corpus files on stdin) `string:corpus` kills it. The corpora are tiny (string 450 B, number 284 B, interval 183 B, expr 193 B, container 69 B); line coverage rose from 76.0% to 78.7% (9,750 of 12,382) when they were counted. Units that kill none of the 8 (out, string, container, interval, expr, re_interval, date, most store sections) are NOT shown redundant: the faults cluster where work was done, so this says only that eight faults cannot tell those units apart. Plain-line redundancy: only the twin soak pair adds nothing unique by lines. Unevaluated: faults in parsing, output, containers, dates.

### 71. The number encoder filed 13 exponents under the previous one (found 2026-12-30 by Chris's Claude; fixed here)
`number.h` finds a number's exponent row in `number::schema` with `std::upper_bound` over `p::cmp`. A schema row that carries NO digits marks where its exponent begins, so every number of that exponent must compare ABOVE it; `p::strcmp(string_view, string_view)` returned the opposite for a side with no digits, `upper_bound` picked the row before, and the number was stored under exponent e-1. Affected exponents (every digit string but "1"): -6176, -2501, -1925, -937, -827, -62, -9, 10, 27, 43, 134, 777, 1333. Examples: 2e10 was stored as the bytes of 2e11; 6.5e-9 read back as 1.41e-9; with rows 5e9, 85321966571 and 880000000000, `col0 < 100000000000` returned 1 row, not 2. The two comparison lines are unchanged since the first commit (002a5c3, 2019-08-19). The fix swaps two signs.
Why nothing saw it: the self-tests used a few exponents; 1eN takes another path; the soak draws values at a few exponents; and a read-back from the in-memory number (my first probe) hides it, only decoding from the stored bytes shows it.
Test: `exponent_group_tests()` in number.h, for EVERY exponent from -6176 to 6144 and eight digit strings (1 to 34 digits): the number read from its stored bytes alone has the value it was made from, and bytes of the numbers of neighbouring exponents are in value order (123,209 checks, about 0.4 s). Unfixed it fails at exactly the 13 exponents above (106 failures); fixed it passes. The bytes of the affected numbers change: a stored file that holds any must be reloaded. The soak: its pool had ten values (exponents -1 to 6), none at a bad exponent, so it never could have seen this. The `--explore` profile now also draws 15 more (exponents 10, 27, 43, 134 and -9 among them; the pinned profile draws the first ten only, so its inputs and digests are unchanged, checked). Control: with the two signs put back, both explore profiles fail at seed 1 (`got 3 rows, expected 2`; `got 6 rows, expected 7`), the pinned profile passes as before. Two limits: exponents beyond a double (777, 1333, -937, -1925, -2501) cannot be drawn there, the encoder test covers them; and the model does arithmetic in doubles, the engine exactly, so a value that `+ 1` absorbs is not allowed in the pool (a first version had 2e-62 and `col1*-1+1 >= 1` failed on seed 10 of `--explore --mixed`: the engine was right, 1 - 2e-62 is below 1, and the model's double said 1.0).

**What the number encoding must satisfy (owner, 2026-12-31), and how it is tested.** Encode and decode agree; byte order is numeric order (so `<=>` is the same on bytes and on numbers); negation works (the negative of a number is the byte complement of its encoding); an encoding is self-terminating (no encoding is a proper prefix of another, so a row of them needs no separators); equal values have one encoding. Beyond that the bytes are arbitrary in principle, compactness drove the choice. So the tests are PROPERTIES checked against an ORACLE that shares nothing with `number::schema`: `property_tests()` in number.h holds a reference ordering on decimal values (sign, digits without leading or trailing zeros, exponent) and checks, over every exponent -6176 to 6144 and nine mantissas of 1 to 34 digits, positive and negative (221,779 numbers, about 2 s at -O0): the byte order equals the reference order strictly (so distinct values have distinct bytes), the encoding of -x is the byte complement of that of x, no encoding is a proper prefix of another (a prefix sorts directly before an extension, so adjacent pairs in byte order suffice), and several spellings of one value (`1e5`, `10e4`, `0.1e6`, `.1e6`, `1.0e5`; `1.5`, `15e-1`, `001.5`; `0`, `-0`, `0e5`; ...) give one encoding. Round trip stays in `exponent_group_tests()`. Controls, each planted alone with `exponent_group_tests()` removed so that only the property suite can speak: the original sign swap in `p::strcmp` fails byte order, shared bytes and self-termination; reversing the tie-break of the digit comparison (a line the encode and byte branches share) fails byte order and self-termination; `0xff-c` for `0x100-c` in `string::operator-` fails negation. NOT controlled: the 'one value, one encoding' check (no fault planted for it) and whether the decoder consumes exactly its own bytes from a concatenation (not tested: `number::sem` takes a whole string; how a reader finds the end of an encoding in a row is by the prefix, which the prefix property covers). A comparator can be wrong on a branch only the encoder reaches (the original fault) or on a line both paths share; the first breaks round trip, the second may not, and only an oracle that does not use the table (this one) is sure to see it.

### 72. One big leaf: the unsorted tail at rest costs every lookup (reported by Chris's Claude, reproduced 2026-12-31)
**Report** (Linux, his 1,756,650-row word list, 7ae7630 against d5b0578): the first 100 lookups take 0.7 s instead of 40.9 s (the leaf seek), but lookups no longer get faster with use: after 10,000 each further one takes 6.6 ms against 1.4 ms, because d5b0578 had split the leaf by then and 7ae7630 still had ONE vertex; 500 prefix searches after them took 140 s against 49 s; the load takes 6.4 to 6.8 s against 4.5 to 4.7 s (his guess: the tail merge at 1/16 instead of 1/4, eee1a9a, untested).
**Reproduction** (`tools/bench/big_leaf.cpp N K WINDOW`, one leaf, a unique word and an id per row inserted in random order, then K `col0 == word` lookups of existing words; clang++ -O1): at 1,756,650 rows the load leaves ONE leaf of 1,710,916 sorted rows and a TAIL of 45,734; every lookup prefilters the whole tail (45,734.0 tail rows per lookup, 1 row evaluated) and takes 2.5 to 2.8 ms, flat from the first window to the sixth, and the lattice still has 1 vertex. With the tail merged once after the load the same lookups take 5 to 7 us (500 times faster; the merge itself takes 57 ms for this leaf, so it repays in about 22 lookups; 6.5 ms at 300,000 rows). With the seek off (the old learning) the first 500 lookups take 21 ms each and the sixth window 0.8 ms each, after 3,001 leaves: still 150 times slower than seek plus merge.
**So** the cause is not that the lattice stopped learning to split: it is the tail left at rest, read in full by every seek (about 57 ns per tail row). A seek needs a merged leaf; the leaf seek as designed (66 to 66f) assumes a tail that is short, and the merge rule (`merge_fraction`) allows it to be 1/16 of the leaf, 110,000 rows at this size.
**The merge fraction is a trade, and no value is good at both** (same table, same 500 lookups, two runs each): 1/4: load 1.3 to 1.4 s, tail at rest 176,884, lookup 10 ms; 1/16: load 1.8 s, tail 45,734, lookup 2.6 ms; 1/64: load 3.7 s, tail 10,635, lookup 0.58 ms. His guess about the load is right (about +30% here, +40% in his run), and the fraction that would repair the lookups (1/64) doubles the load. A merge AFTER the load removes the tail whatever the fraction.
**Options** (none made yet): (A) a public call that merges every leaf's tail (`store::compact()`), for loaders that know the load is over: no engine change, relies on the caller; (B) a merge TRIGGERED BY READS: when a seek has prefiltered more than T tail rows of a leaf (T about 4,096), the store merges that leaf after the query ends, the way splits are applied after a read (`split_on_read`; the const members of `block` stay read-only, the deferred write is the store's): worst case alternating inserts and lookups costs a merge per T inserts, n/T row moves per insert, about 2 us at 1.7 million rows; (C) a fraction tuned for lookups (1/64): doubles the load; (D) keep the tail sorted as a second run: insert into it costs a move. Recommendation: A and B, B with a switch and a counter (`tail_merges`), a section that checks a leaf with a long tail becomes merged after a few lookups with the same answers, and a workload added to the counter gate.
**Chris's other point** (let a leaf split once it has been sought many times): splitting a leaf of unique words would partition the tail too, but it does not remove the scan of the part of the tail that remains in the leaf; the numbers above (3,001 leaves after 3,000 lookups and still 0.8 ms) say merging is the better remedy for this workload.

### 73. The tail fix: merge on read, and `store::compact()` (2026-12-31; owner chose A+B, "the balance can be tuned from use")
**What.** (B) A lookup that seeks in a leaf and prefilters more than `store::tail_merge_rows` (4096; 0 = off) of its tail rows merges that leaf when it has finished reading, at the point where a read splits (`search_leaf`, after `split_leaf`; the rows it yielded are copies, so nothing borrowed moves; it does nothing if the leaf was just split away). A read-only store (`split_on_read` false) never merges: a reader must write nothing. (A) `store::compact()` merges every leaf's tail and returns how many leaves it merged, for a loader that knows the load is over. Counter `traversal_stats::tail_merges` counts both.
**Measured** (`tools/bench/big_leaf`, 1,756,650 rows, one leaf, tail 45,734, clang++ -O2): the first lookup pays the merge; every later lookup 4.5 to 5.2 us (window average of the first 250 lookups 214 us, against 2.6 ms per lookup, flat, before); load time unchanged (1.57 s). `merge_fraction` stays 16: the load stays cheap, and the tail at rest is paid for once, by the first lookup that meets it.
**Why 4096.** A merge costs about 10 to 30 such lookups' prefilter, so a leaf whose tail costs a lookup less than that is left alone; a leaf read once pays nothing. A judgement, not a measurement: tune it from use (`tail_merges` says how often it fires).
**Tested** (store.h section 36h, clang++ and g++): threshold 0 and a read-only store leave the tail and count no merge (controls: dropping the read-only guard fails the test); threshold 8 merges, answers equal the model, `store::check` quiet; the default threshold merges nothing on a short tail; `compact()` over a lattice of several leaves with tails leaves none, returns the count, and a second call returns 0. Not covered: a merge while another query holds the same leaf (the generation check throws, as for a split; no test reaches it).

### 74. Range seek on column 0, and cutting a leaf at the shortest value near the median (2027-01-01; owner: "a split between apples and banana is more natural than one between apple and apples"; "do both")
**Range seek.** Chris's prefix searches (100 searches returning 2.4M rows over one 1.76M-row leaf) took 78 s whether the tail was merged or not. The leaf seek took a POINT on column 0 only (`c == 0 && !point` broke out), so a prefix search `col0 >= p and col0 < p+1` read the whole leaf, and its failures taught the lattice to split, two vertices at a time. `big_leaf` with `PREFIX=1` reproduces it: 1,135 ms per search for the first five, then 352, 123 and 281 ms, 31 vertices after 20 searches; with the range sought, 80 to 89 ms flat (1.2 to 1.3 us per returned row, the cost of returning them), 1 vertex, same answers. Now `leaf_seek_range_fraction` (tree.h, default 16; 0 = the old behaviour): a range on column 0 is sought when its run is at most 1/16 of the leaf's sorted part. A small run of a small leaf is still read whole, so it keeps teaching the index (sections 54, 55 pass unchanged). Section 63: rows evaluated equal rows returned (808 for 808), the leaf stays one, no failures so no splits learned; control: fraction 0 reads all 20,000 and splits it; a run of 9 in a leaf whose sorted part is about 65 is read whole. `mixed` (10,000 rows, 16 kinds): answers identical, total 34.8 s to 32.9 s (single timings), leaves 4,731 to 4,635; the 1% range on column 0 evaluates 6,115 rows against 33,518. The counter baseline changed in 29 places, every answer checksum equal (`counters.py --update`).
**Cutting at the shortest value near the median.** The engine splits only from reads; `store::presplit(target_rows, window = 0.1)` is for a loader, like `compact()`: each leaf over target_rows is cut at the shortest value (lex::shortest_value_between, number.h) within +-window of the median, the one nearest the median among equals, until no leaf is over. A boundary between "apples" and "banana" is `b`; at the median KEY it is the whole key and cuts a group that shares a prefix. Measured (`tools/bench/split_natural.cpp`, a 236,000-word list, leaves of about 2,000 rows, 300 prefix searches per length; rows evaluated in the leaves the range cuts): median key 3,546 / 3,095 / 2,243 for 1, 2, 3-letter prefixes; window +-10% 394 / 1,581 / 1,444; +-25% 140 / 1,085 / 1,348; the exact gap 3,546 / 3,095 / 2,243 (the same rows as the median key, with shorter bytes, so it is its own control). Cost: 30% more leaves (167 against 128 at +-10%), and the window makes uneven leaves. The two changes overlap: with range seek on, a 3-letter prefix search costs 0.6 ms with median-key cuts and 0.5 ms with window cuts, a 1-letter prefix 6.7 against 4.6 ms; together 2 to 6 times faster than the shipped code (times single, a busy machine). Section 64: 30,000 words cut to leaves of at most 1,000: no leaf over, `store::check` quiet, 60 prefix searches equal the model, mean boundary 1.7 bytes against 10.0 at window 0, and fewer rows evaluated (32,813 against 42,770); control: a window that is ignored fails both comparisons.
**Not done, by design.** Nothing in the engine calls `presplit` (it is an opt-in operation, like `compact()`), and splits made from reads still use the predicate's own constants (the best boundary for pruning; an experiment on branch split-score that ranked the hinted candidates of all columns changed one query kind of the mixed workload by 20% and nothing else, and is not merged). Only column 0 of a sorted leaf is cut. The scan that finds the nearest canonical number is bounded (60,000 strings each way) and takes about 2 ms per boundary.

### 75. A recorder of the workload and a replay, to compare settings exactly (2027-01-01; owner: "can we record what would have been best while a user is running a different default?")
**Why replay and not online counters.** What a setting (the waste factor, the minimum leaf size, ...) costs depends on which leaves a query WOULD have read had the lattice been shaped otherwise, and a running store cannot see that: counters could estimate a later policy from the waste already seen, and could not score an earlier one at all. The exact method is to run the workload under each setting, as the `multicol` and `mixed` benchmarks do; the recorder lets a real process supply the workload.
**The recorder** (qtl/recorder.h, hooks in store.h at `lval::begin()` for queries and at the two leaf writes for inserts and deletes): OFF by default; on with `DTREE_RECORD=FILE[:LEVEL[:N]]` in the environment or `recorder::start(FILE, level, n)`. One tab-separated line per operation: sequence, `Q <expression>` | `I <row>` | `D <row>` (or `U` for an operation it cannot encode). Levels: `full` (default; the constants, enough to replay) and `shape` (every literal and row value replaced by a placeholder: for counting shapes and repeats, cannot be replayed; the constants stay out of the file). `N` keeps one query in N; inserts and deletes are always kept because a replay needs the data to evolve as it did. The log is a separate file; a reader of a mapped store writes nothing unless the variable is set. The writer is not thread-safe and neither is the engine. An expression is written in a structural prefix form `(OPNUM[:hex(id)][=hex(lo)/ma,hex(hi)/ma] child...)`, not as text, because `stringify()` output does not parse and `stringify_natural()` only round-trips trees that were parsed (DESIGN_NOTES 77 adds a printer that does, `stringify_portable`; the recorder could switch to it). Only expression queries are recorded; a prefix-only lookup is written as `U`. The hook is one branch when the recorder is off; section 65 shows recording changes no answer and no counter.
**The replay** (`store::replay(path)`, defined after the class because its body uses the query iterator; `tools/bench/replay.cpp`): from an EMPTY store, plays the log in order and returns rows, an order-free checksum, vertices visited, leaf rows evaluated, leaves and vertices. `build/replay LOG [SETTING ...]` runs it once per setting (`waste`, `minrows`, `vertexrows`, `rangefrac`, `tailmerge`, `seek`, `splitonread`) and exits 1 if the answers differ between settings. **Validation** (the control the design asked for): a `multicol` run (10,000 rows, 20 rounds, seed 1, factor 0; 10,000 inserts and 280 queries) was recorded, then replayed at waste factors 0, 1, 2 and 4, and each replay matches a DIRECT `multicol` run at the same factor to the digit: visited 243,666 / 37,265 / 23,808 / 13,095, evaluated 343,635 / 663,140 / 849,612 / 937,553, leaves 4,491 / 505 / 271 / 144, vertices 8,981 / 1,009 / 541 / 287; the answer checksum is the same at every setting. Section 65: 60 queries, 3,050 inserts and 100 deletes recorded, the store cleared, the log replayed: the same rows and checksum, the same visits and evaluations; nothing is written while off; sampling keeps one query in three and all inserts and deletes; the shape level writes no constant and cannot be replayed.
**Not done.** The online counters (per-leaf reads, rows read in vain, split events; numbers only, no constants) that would feed a closed loop choosing the waste factor from the measured repeat rate; a log of SQL text for SQL users; replay of prefix-only lookups; a log is not a substitute for the real workload's timing (the replay reports time, single timings, advisory). Other uses considered: a counter gate on a real workload, reproducing a failure from the operations that led to it, seeding the fuzzer and the soak with real shapes, advice on which columns are asked together.

### 76. The <cmath> functions (2027-01-01; owner's request)
`SQRT CBRT EXP EXPM1 LN LOG10 LOG2 SIN COS TAN ASIN ACOS ATAN SINH COSH TANH` (one argument), `LOG(base, x)`, `ATAN2(y, x)`, `HYPOT(x, y)` (two) and `PI()` are registered in `functab` (tree.h) beside POWER and work in SQL and in C++ built expressions alike (`op::function`). They follow POWER: plain numbers in, double arithmetic, **the answer rounded to 15 significant digits and written as a decimal** (so SQRT(4) is 2, EXP(0) is 1, SQRT(2) is 1.4142135623731, with no stray digits of the binary value, and 15 digits is also what differs least between C libraries), **unknown** (null) when an argument is not a single canonical number, the count of arguments is wrong, or there is no real value (SQRT of a negative, LN or LOG10 or LOG2 of zero or less, LOG with a base that is not positive or is 1, ASIN or ACOS outside -1..1); a result beyond about 1e308 is the overflow code (`EXP(1000)` prints as inf), as for POWER. Angles are radians. `LN` is the natural logarithm; a one-argument `LOG` is not defined, because SQL systems disagree on whether it is ln or log10. The names are in the lint's numeric-function lists (lint.h). **Range_exact: see 76b** (2027-01-01, later the same day: the first version was not, and said so here; SIN COS COSH LOG ATAN2 HYPOT PI are still not). **Left out: MOD and FMOD**, which on doubles give 0.0999999999999999 for 0.3 MOD 0.1; they need an exact decimal implementation. **Test** (expr.h, "the <cmath> functions"): 48 cases (46 at first; two more once a range argument could be answered), exact values (SQRT(4), CBRT(-8), LOG10(1000), LOG(2,8), HYPOT(3,4)), 15-digit values (SQRT(2), EXP(1), ASIN(1), ACOS(-1), ATAN2(0,-1)), every domain error, a wrong number of arguments, text, a range argument (column 0 = [1,9]), nesting and arithmetic around a call; controls: SQRT(0) made unknown and LOG10 computed with ln are both caught.

### 76b. The monotone <cmath> functions over a range (2027-01-01)

`SQRT CBRT EXP EXPM1 LN LOG10 LOG2 ASIN ACOS ATAN SINH TANH` are `range_exact`, and so is `TAN`: a comparison of one of them over a column prunes leaves, as FLOOR/CEIL/ABS do. (SIN COS COSH LOG ATAN2 HYPOT PI are not.) Each is monotone over its whole domain (TAN between its poles), so the answer over `[lo,hi]` lies between the answers at the two ends (`cmath_range`, tree.h). ACOS decreases; the code takes the smaller and the larger of the two end answers. Anything that cannot be placed is the universal range, never too narrow: an unbounded end, a range that wraps, text, an end outside the domain (LN over [0,5]), NaN.

**The ends are decimals; the function is evaluated at a double.** Measured against a 60-digit oracle on the DECIMAL (Python mpmath; the evaluator is `tan` of the double, printed with 15 digits): `TAN(1e10)` is right to 3e-16 (1e10 is a double), `TAN(10000000000.1)` is wrong by 1e-6 relative, `TAN(1000000.1)` by 1e-10, `EXP(700)` by 4e-15 (the rounding to 15 digits) and `EXP(700.1)` by 2.2e-14 (raised by the owner: "tan(1e10) may have uncertainty in a wide range"; "we should still try to give correct results with as narrow a range as practical"). The error is half a double's spacing times the function's sensitivity, so no fixed widening covers it. **So the function is evaluated at the EXACT double bounds of the decimals** (`cmath_bounds`: `strtod` under `FE_DOWNWARD` for the lower end and `FE_UPWARD` for the upper; checked on clang++ and g++-13 that both honour the mode): the largest double at or below the lower decimal and the smallest at or above the upper. An end that is a double (1e20) gets nothing added; any other gets less than one double. The function is monotone, so the answer there bounds the answer at the decimal, and it contains the answer for every stored row too (the nearest double of a decimal in the range lies between the two bounds), which is what pruning needs. At a domain edge the end falls back to the nearest double. Then each end of the answer is moved **outward one unit in its 15th significant digit** (`cmath_step`), which covers the library's error (a C library is not guaranteed monotone in the last digit), a last-digit non-monotonicity and the rounding to 15 digits: one unit is 1e-15 to 1e-14 of the value, at least 5 times a double's spacing. An end that is the overflow code is left alone. **Open ends stay open** (`cmath_bounded`): an open end of the input gives an open end of the answer, a closed one a closed one (ACOS turns the ends over), and where the two end answers are equal the range is closed both ways; the widening is strictly outside the true value, so an open end is safe. **The point answer** was first left as tan of the nearest double printed to 15 digits (`TAN(10000000000.1)`: only the first 5 right), with the question whether a point should answer a range left open on the wrong ground that `TAN(x) = 5` would then be unknown for most decimals (corrected the same day, owner: it is false for most decimals and unknown only near 1.3734008 + n pi): see 76c. Not done: an open end AT the domain edge (LN over (0,5]) could be unbounded below instead of universal.

**TAN** over the exact double bounds is `[tan lo, tan hi]` widened; when a pole lies between the ends that interval has its lower end ABOVE its upper end, which is the range that wraps through the projective infinity (`tan lo` up through infinity, on from minus infinity to `tan hi`; `bipole()`). TAN over the open (pi/4, 3pi/4) is `0.99999999999999 < x :: x < -0.99999999999999`, open at both ends: the owner's `1<x::x<-1` widened, right because pi is not exact in a double ("slightly wider is ok"). **No branch has to be found**: with the ends less than pi apart there is at most one pole between them, `tan lo` is above `tan hi` exactly when there is one, and tan is accurate relative to its value even beside a pole. What is needed is that the ends are less than pi apart by a margin (1e-6): closer than that, the two ends of a wrapped answer could overlap into an ordinary range under the widening, so the answer is universal, as for a range of pi or more. (A first version classified each end's branch with a long-double pi and refused |x| over 1e6, an end within 1e-6 of a pole: 157 of 400 TAN ranges came out universal. Reading why a planted long-double classification was not caught showed the classification could only ever turn an answer into universal, never into a wrong one; it was deleted, and 4 of the 4,287 ranges are now universal, 111 beyond 1e6 answered.) Far from zero it is as narrow as the doubles allow: beyond 2^54 the spacing of doubles exceeds pi, so a range of two different decimals is universal. **A wrapped answer prunes nothing**: it contains both infinities, so `TAN(x) > t` and `< t` stay possible for every finite t (0 of the decided comparisons in the test were over a wrapped answer); the gain for TAN is the ranges inside one branch.

**Test** (expr.h, "the monotone <cmath> functions over a RANGE"): 4,287 random ranges over 13 functions, THE ENDS BEING DECIMALS of 9 or 17 significant digits (a third narrow, ends within 1e-13 of the value; each end of the input open or closed at random; TAN biased across poles, with directed ranges at six poles, at 1e6 .. 1.6e16, and beside 80 doubles found by scanning in 60 digits at 2e-6 .. 3e-4 (in units of pi) from a pole), against a **50-digit oracle** (Boost cpp_dec_float, not the C library the function uses; checked at the start against mpmath's TAN(1e10) and TAN(1e15)) at both ends and six interior decimals; against the evaluator's own point answers at the same points (a point answer must lie in the range answer); membership strict at an open end and wrap-aware; the answer's ends must follow the input's (4,252 checked, 31 tied); tightness (no more than the oracle at the exact double bounds plus 2e-14 of the value; widest seen 0.75 of that); for TAN, 7,056 comparisons (`TAN(x) > -5 .. 100`, four operators) decided T, F or unknown and checked against the oracle: 0 wrong (464 decided true, 796 false). Result: 0 wrong. **Controls**: (a) in the test, the hull of the two point answers (no widening) is caught in 3,798 of 4,061 ranges, and the unwrapped hull of a wrapped TAN answer misses true values in all 222 wrapped ranges; (b) planted in a scratch copy, each fails at once: no widening (`d += 0*dir`); TAN with its ends swapped; TAN on the nearest double instead of the exact bounds; the range functions on the nearest double (144 of 4,313 ranges missed true values when the test first had decimal ends and the code stepped nothing); ends always closed. **Not distinguished by the test: the first version's long-double branch classification** (planted in place of the 60-digit one, it passes, as the reasoning above says it must: it cannot make an answer wrong). Store section 45b now also runs the 13 functions (312 predicates, thresholds at exact answers) against a row-by-row evaluation: 42,279 rows wanted, 8,327 vertices pruned, every answer equal. Not done: SIN, COS, COSH (piecewise monotone with known turning points; the same bounds and widening would serve), LOG/ATAN2/HYPOT (two arguments).

### 76c. A computed float is an implied range (2027-01-01)

Owner: "TAN(x) = 5 should be false for most decimals, and unknown for decimals near 1.37340 + n pi"; "maybe float numbers are implied ranges"; "print as a range would be the correct behavior". **For a POINT argument the answer is a point only where it is exact** (SQRT(4) = 2, EXP(0) = 1, LOG10(1000) = 3, LN(1) = 0, TAN(0) = 0). Exact means: the function evaluated at 50 digits (Boost cpp_dec_float) on the DECIMAL itself equals the 15-digit answer to 1e-40; the check runs only when the 15-digit answer has 12 or fewer significant digits after trailing zeros (a transcendental value almost never looks that short, so it rarely runs). **Every other answer is a range** (`cmath_point`, tree.h): the monotone functions and TAN give the same range a range argument `[x,x]` would (the function at the exact double bounds of the decimal, one unit wider in the 15th digit, closed both ends; TAN next to a pole is the wrapped range); SIN COS COSH give the hull of the answers at the two bounds and the nearest double (`cmath_hull`; the cell is one double wide, so a turning point inside it changes nothing measurable); `PI()` is the range 3.14159265358978 .. 3.1415926535898. Composition needs nothing more: `EXP(LN(5))` is EXP over LN(5)'s range, a range holding 5, so `= 5` is unknown, `> 4` true, `< 4` false; `SQRT(SQRT(16))` stays the point 2. An answer that is a range prints as a range (the interval printer), as before for any range. **Not done: LOG(base, x), ATAN2, HYPOT** (two arguments: the hull over the four corners of the cells, and ATAN2's cut along the negative x axis makes the hull wrong where the cell straddles it) stay plain point answers, so `ATAN2(0,-1) = 3.14159265358979` is still true; the inconsistency is known.

**Test** (expr.h, "A computed float is an implied range"): 3,000 random decimals (9 or 17 digits) over SQRT EXP LN ATAN ASIN SIN COS COSH TANH TAN against the 50-digit truth: every answer is a point only if equal to the truth to 1e-30 or a range that holds it, and not wider than a double's worth of the value (widths a few 1e-14; SIN of a large argument is allowed its steepness). What it is for: **`TAN(x) = 5` over 2,000 random decimals in -40..40: 2,000 false, 0 unknown, 0 true; at atan(5) + n pi for n = -6..6 (17 digits): 13 unknown, none true or false**; 18 hand-checked verdicts (`SQRT(4) = 2` true, `SQRT(2) = 1.4142135623731` unknown, `SQRT(2)*SQRT(2) = 2` unknown and `> 1.9` true, `EXP(LN(5))`, `SIN(1) = 0.841470984807897` unknown and `= 0.84147098480789` false, ...). The 48 cases in "the <cmath> functions" now expect "a range" for SQRT(2), EXP(1), ASIN(1), ACOS(-1), ATAN(1), PI(). **Controls** (scratch copy, each fails at once): every answer a point as before (`SQRT(2) is 1.4142135623731, wanted a range`); never exact (`SQRT(4) is a range, wanted 2`); exactness not checked (`LN(0.9602...)` comes out as a point that is not the truth: the 50-digit check is what keeps TAN(x) = 5 from being true beside a solution). The range test (76b) now takes the evaluator's answer at a sample point as a point or a range. Section 45b with these functions: 312 predicates, 42,087 rows wanted (42,279 before: an equality on a computed float is unknown at row level now) and 8,291 vertices pruned, every answer equal to the row-by-row evaluation. **Cost** (clang++ -O2, one evaluation of `SQRT(c0)`): 0.5 to 1.0 us before, 1.6 to 1.8 us now (two strtod under directed rounding, two snprintf, and for an exact answer the 50-digit check): about one microsecond more per call, a second per million rows scanned.

### 77. One syntax for the printer, the parser and C++: the table test, `^ ~ !`, and `stringify_portable()` (2027-01-01; owner's questions: can stringify be read by both? can the grammar and the table be coupled?)
**The table against the parser** (expr.h, test "OP_TABLE against the parser and the printer"): for every OP_TABLE row with a symbol, `a SYMBOL b` (or `SYMBOL a`) must parse to that operator, print with the symbol, and parse back to the same tree. It found three rows with NO syntax: `pow` (`^`; only POW(a,b) existed), `complement` (`~`) and `logical_not` (`!`), and a printer fault: `logical_not` printed as `NOT`, which parses as `complement`. Control: a wrong symbol in the table (`less_equal` as `<`) fails it. **Fixed**: the parser reads `a ^ b` (right associative, tighter than `*`, looser than a prefix minus: the table's precedence), `~a` and `NOT a` (complement, at the looser-than-comparison level the table gives it, so `~ a==b` is `~(a==b)` and the printer was right to print it that way) and `!a` (logical_not); `NOT` still builds complement, because complement is `transparent` for range pruning and logical_not `opaque`, and moving NOT would stop `NOT (a < 5)` from pruning. complement and logical_not agree on true, false and unknown, and differ on a non-boolean operand (complement: the set "everything else"; logical_not: unknown). NOT of unknown is unknown for both (unknown is null in the evaluator; test). The printer uses the table's precedence through `par()`; the parser's comparison symbols are a second table (CMP_TABLE) and the arithmetic and logical rules are hand written, so the table test is what couples them; deriving CMP_TABLE from OP_TABLE and generating the binary rules from the precedence column remain possible and untried.
**The portable print.** `stringify()` prints a literal as its encoded bytes (`"\x8a"_s`) and a column as `0_col`: neither parses. `stringify_natural()` prints as written and round-trips for PARSED trees (DESIGN_NOTES 63) but prints encoded bytes for a tree built in code. `stringify_portable()` writes a syntax that the parser AND a C++ compiler read: a number literal as decimal text with the suffix `_d` (`9.8_d`, the decimal 9.8, not the binary double: `lex::number(9.8)` has nine bytes where 9.8 has two, so `c >= 9.8` differed between the parsed and the built query), any other literal as a double-quoted C++ string of its encoded bytes with `_s` (every byte that is not printable as a three-digit octal escape, so no greedy `\x`), a column as `N_column`. The parser reads `_d`, `N_column` and `"..."_s` (a double-quoted word without `_s` is still a name). In C++: `operator""_d` (raw, so `5_d` and `9.8_d` both reach it), and the operators `- ~ ! ^` on expr (none existed) and value operands for `+ - * / && ||`. Where C++ and the parser disagree on precedence the print parenthesizes: `~` and `!` nodes as `(~(x))`, a `^` node as `(a^b)` (C++ `^` is looser than a comparison), a comparison inside a comparison, a prefix operator before a prefix operator (the parser cancels `- -x` by parity), and a negative operand after a binary minus (`a-(-4_d)`, not `a--4_d`, a C++ decrement).
**Tests.** 3,000 random expressions built in code (every operator, numbers including `9.8`, `0.1`, `1e3`, a 18-digit integer, strings with quotes, backslashes and bytes 0x01 0xff 0x8a) print, parse and print the same text; `9.8_d` reads back as 9.8; a string of awkward bytes keeps its bytes. `tools/bench/portable_cpp_check.py N SEED CXX...` writes N printed expressions into a C++ file as code, compiles it with each compiler and requires each to print as written: 300 per seed for seeds 1 to 4, clang++ and g++-13, no differences. **Limits**: a comparison nested DIRECTLY in a comparison cannot be written with C++ operators (`a<b<c` is the chained comparison there, by design: tree.h, F13), and a string literal (a `lex::string`, not an expr) as the operand of an arithmetic or logical operator, or under a unary one, has no operator in C++; the generator leaves both out, and both still round-trip through the parser. `stringify()` and `stringify_natural()` print as before. Not done: folding a unary minus on a literal into the literal, and flattening chained `&&` (the parser keeps `(a&&b)&&c` and `a&&b&&c` apart on purpose).

### 78. A value that is not a number is the range between the numbers it lies between (2027-01-01 night; owner's design, built and tested the same day)

**The question** (owner): could split points on numeric fields that are not valid numbers ever cause errors? `presplit` (and `compact`) cut at the shortest separator between two neighbours (`lex::shortest_value_between`): a canonical number between numbers, but a BYTE STRING when a string or junk is involved, so a boundary need not be a number. **Answer: not through presplit itself; the fault was older and lay in arithmetic.** Store section 66 (presplit on a numeric column, on a column of numbers, strings and junk bytes, and on numbers with the overflow codes; four settings, no presplit included; about 120 comparison, arithmetic, rounding-function and IS_VALID_NUMBER predicates against the row-by-row evaluation) failed the same way with NO presplit: the row was always a junk string that row evaluation read as a number. `03adfefefcff` is not a canonical number; `col*2` on it is a number, because **arithmetic read the bytes through the number decoder** (as -4.997; `"a"*2` is -30, `"hello world"*2` is -25.3, `''*2` is the projective infinity; only FLOOR and the like answered unknown). In BYTE ORDER that string sorts between -1e10 and -1e5, so the store's seeks, which work in byte order, looked around -5 for a row that lived near -1e7. The specification (§45f, DESIGN_NOTES 65) had always said arithmetic is defined on PLAIN numbers only; nothing enforced it for points, and for ranges the guard answered the universal range.

**The rule** (owner, in the session's own words: "arithmetic should treat non numbers as between the canonical numbers they are between"; "a range between numbers"; "we already have a notion of above or below a number in boundaries": the boundary's epsilon; "Unknown should be fine, but we should try to be more accurate if the cost is not too high"; "the range between its neighbours is the most correct behavior; whether it is what the user intended is a different question"). A byte string that is not a number lies between the PLAIN numbers it lies between: as an operand of arithmetic it is the range (below + epsilon, above - epsilon), `below` and `above` the closest plain numbers either side (`lex::plain_neighbours`, number.h: plain numbers are the shortest decimals of doubles, their byte order is the order of the doubles, so the greatest one under the bytes is a binary search over doubles, 64 encodings; the two overflow codes are the ends of the ladder). A POINT is tamed when it is not a canonical number (a canonical number keeps its value even with more digits than a double); a RANGE when an end is not plain, each such end by itself (`interval::taming_needed()`, `tamed()`, used by operator+ and the operator macro, interval.h). Results are cached per byte string (4,096 entries, thread local). A neighbour that is an overflow code (bytes beyond the largest doubles) makes the answer the universal range. Between two numbers there are always non-numbers; between two non-numbers there may be no number, and then they share both neighbours and arithmetic cannot order them (tested: 1,228 such pairs share both neighbours, 2,176 with a number between differ). **Consequence the owner weighed and accepted**: a string row can satisfy a numeric predicate, when every number in its gap does (`col*2 < 0` on `03adfefefcff` is true, as `col < 0` already was by byte order alone), so `x < 0` and `x*1 < 0` agree on every row; the alternative (arithmetic on a non-number is null) was rejected.

**Rounding, three attempts.** Neighbours can be adjacent doubles (`-16` and `-15.999999999999998` for the bytes `"a"`), and range arithmetic rounds its results to 15 digits, not outward: `(-16, -15.999999999999998) + 2` came out as the POINT -14 and `* 2` as "everything but -32" (both ends -32, inverted into a wrapped range, a soundness bug in the guard's replacement, found by the store test). (1) Widening each neighbour one unit in the 15th digit fixed that but broke inclusion at exact thresholds: the row `9030` (the valid number 16 followed by an ASCII digit) got a range reaching below 16 while its leaf, ending at 16 exactly, said `col*2+1 >= 33` is true for all; the store returns the leaf whole, row evaluation said unknown. (2) Unknown (universal) on collapse was sound but gave up every comparison. (3) **What is built**: exact neighbours, and when a tamed result has equal ends, is a point, or inverts, the closed range one unit in the 15th digit either side of that value (`tame_collapsed`, with `lex::widened_one_unit`, which moves denormals four doubles and falls back to the overflow code when the result would not be finite or plain: a first version looped forever on 4.94e-324, whose 15-digit decimal is not the shortest decimal of its double). Every comparison with a threshold further than 1e-14 from the value stays decided. A row that is not a plain number may still be unknown at an exact threshold where its leaf is true; it then satisfies the predicate mathematically (`9030 > 16`), so the leaf's answer is the right one. Cost: the extra canonical-number test per point operand is below the noise of the benchmark (`col*2+1`, 1.2 to 1.7 us per evaluation before and after, run-to-run spread 0.4 us).

**Absorption, older than this and about plain numbers (stated here, not fixed).** 15-digit arithmetic makes `x - 3` equal `-3` for a tiny x (1e-250), so row evaluation says `col - 3 = -3` is true for it while the store's seek, working from the exact inverse (`col = 0`), never looks there; and `2e-30 + 1 > 1` is false in row evaluation and true in the range form (the epsilon survives), so the store rightly returns the row. §45f now states its specification exactly: every plain row that row evaluation says is true is returned, and a plain row returned without being true there is a number under 1e-12 in magnitude (zero excluded); it had been hidden because the guard sent every leaf with a non-plain end to row-by-row evaluation. The control (guard off, mixed column) still shows 54 disagreements. Section 66 sets these losses aside and counts them (74 in the full run).

**IS_VALID_NUMBER(x)** (owner: "a predicate to detect them would allow creating queries to do what they want with them"; name chosen by the owner, "easy to change spelling"): T for a valid number (bytes that are a number's encoding, the overflow codes and the computed infinity included), F for anything else including null (`ISNULL` style: never unknown for null), unknown for a range (it may hold both). Not range_exact. `IS_VALID_NUMBER(col) AND col*2 > 5` reads numbers only; `NOT IS_VALID_NUMBER(col)` the rest. Candidates weighed: ISNUMBER (reads as a type test; values here have no type), ISNUMERIC (SQL Server's accepts '$' and ',' and tests text; the text question is STRING_TO_NUMBER), IS_NUMBER, ISCANONICAL.

**Tests.** number.h: `plain_neighbours_tests` (5,019 byte strings, including every kind of junk, against a 40,000-number ladder: neighbours plain, under and over the bytes, no ladder number between them, the very next plain number, the pairs property above; 0 wrong) and `widened_one_unit` (40,024 numbers including denormals and the largest doubles: plain and on the right side, 184 of them to the overflow code). expr.h: IS_VALID_NUMBER, 24 cases. store.h section 66 (default size about 14 s: 3 column kinds, no presplit and window 0.1, every fourth predicate and the IS_VALID_NUMBER ones; `S66_FULL=1` is the QA size, about 10 minutes, 6,624 predicate runs, 262 distinct boundaries of which 33 are not canonical numbers: the case happened; 0 breaks of the invariant, 768 returns of a non-number row that row evaluation leaves unknown accepted). The invariant: a plain number row is returned if and only if row evaluation says true (tiny absorbed ones set aside); a row that is not a plain number is returned if row evaluation says true and never if it says false. **Control**: with points not tamed (the old behaviour, planted in a scratch copy) section 66 fails on the mixed column (32 and 35 true rows lost, 16 false rows returned in the first failures); the first version of the section, with no presplit at all, failed identically on the original code, which is how the cause was found. Gate: 18 units, both compilers, 0 failures; `make counters`: 0 differences. **Not run yet**: harden, soak and the full `check-all`, to be run once on the integration branch before a push (the owner's policy: the complete run is QA, not per step).

**Not done.** Range arithmetic still rounds to nearest at 15 digits, not outward (older than this); making it outward would remove the need for `tame_collapsed` and the absorption caveat. `interval::rand` (byte-wise uniform between bounds) and a `RAND_IN` function with `'short'` and `'words'` modes, and `?:` (an unknown condition gives the union of the branches), are noted in the open items, not built.
