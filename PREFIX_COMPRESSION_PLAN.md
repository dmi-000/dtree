# Plan: prefix compression in the store, invisible to the layers above

Written 2026-12-20, revised the same day with the owner's decisions (section 8), against commit `676496a`. Nothing here is implemented. Measured
facts are marked **[measured]**, estimates **[estimate]**, claims I have not checked
**[unchecked]**.

## 1. Goal and the one rule that makes it safe

Store the rows of each leaf with the part of every column that the leaf's path already
determines left out, and rebuild it on the way out. The layers above (the statement
language, expressions, the `store[...]` handles, the file format, the test harness)
must not be able to tell.

**The lemma everything rests on.** Every value `v` with `lo <= v < hi` (any mix of open
and closed ends) starts with `common_prefix(lo, hi)`, where the comparison is the
byte order of the scalar's encoded form. So a leaf whose path restricts column `i` to
`(lo, hi)` can drop that prefix from every stored value in column `i`. When `lo == hi`
(a column pinned to one value, which is what column elision handles) the whole value
is the prefix and the stored suffix is empty. Elision is the zero-length case, so the
four `%`/`+` operators and `NOELIDECOLUMN` can be deleted.

Two consequences worth stating, because I got one of them wrong earlier:

* The cut can be made at **any byte** of the encoded form, because prefix and suffix are
  joined back verbatim. One caution: a piece cut out of an encoded value may end in the
  middle of an escape sequence, so when pieces are stored inside a container that uses
  separator bytes they must be encoded again as strings (any bytes are allowed there).
  Joining is always safe; embedding raw pieces in a separator-delimited container is not.
* **No column is ever removed**, only shortened. Index arithmetic (`i % path`,
  `i + path`) disappears.

## 2. What it could save **[measured / estimate]**

### 2a. What the real index looks like (measured, the realistic figure)

A node's range fixes leading bytes only in a column that is **bounded on both ends**.
A node made by one split is bounded on one end only (below `b`, or from `b` up), and a
half-bounded range says nothing about the first byte. Both ends appear only after a
second split on the same column, so the first nodes made by a split, which are also the
largest, constrain nothing. The measurement below is the 200,000-row benchmark, then its
12 queries run twice:

| | after loading | after the queries |
|---|---|---|
| leaves | 1 (all 200,000 rows) | 96 (the 3 largest hold 42% of the rows) |
| value bytes saved by the prefix **from the leaf's range** | 0% | **0.7%** |
| value bytes saved by the prefix **shared by the rows actually in the leaf** | 13% | **18%** |

Where the 18% comes from: the table-name column is identical in every row (100%), the
id column (37%) and the category column (47%) share leading characters within a leaf,
numeric columns almost nothing. So after typical queries the range-derived prefix of
section 1 is nearly useless on an unrefined index, and the prefix of the *data in the
leaf* is what would save bytes. The plan uses only the simple range rule (section 3,
item 1) and leaves the data-derived prefix as a later extension, because it needs a
repack whenever an insert breaks it.

### 2b. Best case (an upper bound, not a prediction)

Best case per column (leaf values sorted on that column, then the prefix shared by the
first and last value of a leaf), 200,000 rows of the benchmark data:

| column | mean bytes | leaf of 16 | leaf of 64 | leaf of 256 | leaf of 1024 |
|---|---|---|---|---|---|
| id (`r0000000`) | 8.0 | 73% | 67% | 59% | 49% |
| category (20 values) | 3.0 | 100% | 100% | 99% | 97% |
| x (integer) | 3.9 | 57% | 48% | 47% | 41% |
| y (2 decimals) | 3.5 | 54% | 47% | 27% | 26% |
| name (random letters) | 9.0 | 22% | 20% | 12% | 10% |
| z (0..99) | 1.5 | 99% | 98% | 91% | 66% |

This assumes leaves are sorted and cut on each column in turn, which cracking by real
queries does not do (see 2a for what actually happens). Random text compresses poorly;
identifiers, categories and small numbers compress well.

**The bytes are not the main cost.** [measured] `sizeof(lex::scalar)` is 160, so a
row of seven values is over 1.1 KB before any heap use; opening 200,000 rows takes
659 MB (about 3.3 KB a row) for about 70 bytes of text, while the same rows are about
45 bytes each in the file. Prefix compression only matters once rows are stored
compactly, so that comes first (phase 2).

[estimate] 200,000 rows: now ~660 MB; packed rows ~40-60 MB; prefixes then take roughly
a further 10-20% off the value bytes on a workload like the benchmark (2a), more once
the index is refined further. Packing is worth far more than the prefixes.

## 3. New fundamental types

All internal to the store. The exchange types (`qtl::row`, `qtl::rows`, `lex::scalar`)
do not change, which is what keeps the layers above unaware.

**Where the change goes, and why not at the bottom.** A prefix belongs to a *column
position* of the rows in one leaf, not to a string. A value cut out of a packed row has
nothing in its bytes that says which prefix it needs, so a "prefixed string" at the very
bottom could only work as an in-memory object carrying a pointer, which is exactly the
heavy representation we are trying to leave. The prefix has to be held by the thing that
knows the positions: the leaf's block of rows. So the single new type sits just above the
scalar, and scalars, numbers, strings, tuples and vectors are not touched. Everything
above them packs into strings already, which is why one new container composes.

1. **`column_prefixes`**: `std::vector<std::string>` of encoded bytes, one per column,
   stored inside each block so a block can be decoded without its path. **One rule:**
   a column's prefix is the common prefix of its two bounds when the path bounds the
   column on both ends and the interval does not wrap; in every other case (an
   unbounded end, a column the path does not mention, a wrapping interval) it is empty.
   An unrefined index therefore stores full values, with no special cases. The prefix
   can never become invalid, because every row routed into the leaf lies in the range,
   so a block never has to be repacked because of an insert.
   `column_prefixes::from_path(const path&)` (reads the path's packed intervals once item 6 exists).
   *Possible later extensions, deliberately not in this plan:* reading an unbounded upper
   end as an endless run of `0xff` (so `> "\xffx\xff"` forces a leading `0xff`), and a
   prefix taken from the rows actually in the leaf (18% of value bytes on the benchmark,
   against 0.7% for the range rule) with a repack when an insert breaks it. The prefix
   list is already stored in each block, so either can be added later without changing
   the format.
2. **`block`** (the new type): one leaf's rows as a single `lex` string, built from the
   existing containers:
   `lex::tuple< lex::vector<lex::string> /*prefixes*/, lex::vector< lex::vector<lex::string> > /*rows of suffixes*/ >`
   where each suffix is the encoded bytes after the column's prefix, held as a
   `lex::string` (so any bytes, including NUL, survive). A row with fewer columns has
   fewer suffixes, which tells a missing trailing column from an empty suffix.
   * In memory a block *is* its serialised bytes. No per-row objects, no per-row heap
     allocation, no unpacked scalars. Insert appends to the string; delete cuts a slice
     out (rows within a leaf are unordered, and leaves are small once split; the
     initial single leaf is the case to watch).
   * `block::insert(row)`, `erase(row)`, `size()`; iteration yields `row_cursor`;
     `split(column, boundary, lower_path, upper_path) -> pair<block, block>`, which
     partitions with the router's rule (section 4) and repacks against the two
     children's longer prefixes by dropping the extra leading bytes of each suffix.
3. **`row_cursor`**: a read-only view of one row of a block. It converts to `qtl::row`
   (expand) and offers `column(i)`. It also plugs into the evaluator: `qtl::intvec`
   already takes functions for `size()` and `operator[]`, so a constructor taking a
   column callback lets an expression read only the columns it names. No change to the
   evaluator.
4. **`vertex`**: becomes `variant<block, vector<splits>>`. `vertex::log()` stays as a
   convenience that returns a materialised `rows`, so tests and anything that reads
   leaves keep compiling; the engine uses `block`.
5. **Because a block is a string, the file is just the blocks.** A saved database is the
   lattice's existing `lex::vector<lex::tuple<path, vertex>>`, with each vertex's rows
   now in block form. Load and save stop converting rows one by one (today: rows to
   strings on save, strings to rows to vertices on load).
6. **`packed_interval`: the range type as the owner of the prefix.** An interval holds
   two values, and for a column bounded on both ends they share the very prefix the
   block needs. A stored form `{ prefix, lower suffix, lower side, upper suffix, upper
   side }` is therefore the natural single source for it: the prefix is computed once,
   when the interval is built, and the block's prefix list is read from its path's
   packed intervals instead of recomputed. It also stores a point (lower == upper)
   once instead of twice, and with an empty prefix it is just the two values. It is
   self-contained, so it can be a `lex` container in its own right and be used where
   intervals are stored: the lattice's path keys and the file.
   * Used for **stored** paths only, converting to and from `qtl::interval` at the edge.
     The evaluator keeps `qtl::interval` unchanged: that type derives from
     `std::array<boundary, 2>` and hands out `const boundary&` from `l()` and `u()`, so
     packing it would change every caller. (Today an interval is 344 bytes, a boundary
     168, and a point value is held twice.)
   * Comparing a path key currently builds two `lex::string`s per comparison
     (`path::lexicographical_less`), so a packed key that compares as bytes could also
     speed up the lattice map **[unchecked: measure before relying on it]**.
   * A comparison of a predicate constant with a node can check the constant against
     the stored prefix first; if it differs there, the whole node is decided without
     reading any suffix.
7. **Separate track: a slimmer `lex::scalar`.** The 160 bytes are mostly cached forms
   of the number (`optional<sem>`, `optional<double>`, a 34-digit decimal). Move them
   behind a lazily allocated side object, aiming at 48-56 bytes. It helps every layer,
   needs no API change, and conflicts with nothing above. It is not required for
   compression, but it makes the transient values created while evaluating rows cheaper.

Not planned: a per-value "suffix plus pointer to shared prefix" string. The prefix is a
property of the leaf and is already derived from its path, so storing a pointer in each
value costs 8-16 bytes per value for no gain, and a two-part value cannot be passed to
the code that reads a `lex::string`'s single contiguous byte run (decoding, `MATCH`,
serialisation) without being expanded anyway.

## 4. One routing function

Today three things must agree on which child a row belongs to: insert and delete (the
old iterator machinery: `lattice::iterator`, `kve`), the partition in `split_leaf`
(`rw.size() <= i || rw[i] < bnd` puts short rows and rows below the boundary in the
lower child), and pruning (path intervals). Elision made this fragile; the bug fixed in
`676496a` was one instance.

Add `route(vertex_path, row) -> child` and use it in all three. Insert, delete and
split partition then cannot disagree. This is also what allows deleting the old
iterator engine (`lattice::iterator`, `kve`, `kv`, the `lval` duplicate that is
`#if`'d out or unused) **[unchecked: confirm each is dead before removing]**.

## 5. Where each part of the system changes

| Part | Today | After |
|---|---|---|
| insert / delete (`lval::operator=`) | old iterator descent; stores `row` | `route` to the leaf, `leaf::insert/erase` (packs against that leaf's prefixes) |
| `search_leaf` | copies the whole leaf (`auto r = v->log()`), evaluates rows against an empty path | iterates `row_cursor`s without copying; evaluates through an `intvec` callback; yields `qtl::row` |
| `split_leaf` | copies and partitions `rows` | `block::split`; each child's prefixes are recomputed from its path and its rows |
| split choice (`partcount`, hints, samples) | `sample<row>` of full rows | unchanged: only sampled rows are expanded |
| duplicate check (`dedup_search`) | key = encoded bytes of the yielded row | same key, built from the expanded row |
| prefix filter | on yielded rows | unchanged |
| save | `(lex_t)lattice`, converting every row | writes each block's bytes as they are; new file format (section 6, phase 2) |
| load | builds vertices row by row | adopts each block's bytes; files in the old format are read by the old loader and packed once |
| pruning (`range_form`, `admits`) | path intervals | unchanged |
| statement language, expressions, host API, `qtl::test` | | unchanged |
| `NOELIDECOLUMN`, `path.h` `%`/`+` operators | | deleted |

A leaf is built for one path and its prefixes are valid only for that path. Vertices
are not shared between paths today (the "confluence" merge was not ported). If it is
ever ported, a shared leaf must be given prefixes that are valid for all of its paths,
that is, the shortest common one.

## 6. Phases, each with a gate

Every phase ends with: `make -B check` passes with 48 warnings, ASan clean on
`store`, `sql`, `expr`, `number`, conformance counts unchanged (21 / 0 / 118), and the
old-file compatibility check (a database written by the previous commit loads
identically).

0. **Keep the benchmark and the audit.** Move `bench.py` and the leaf audit of section 2a
   (a small program that loads the benchmark data, runs its queries, and reports how many
   bytes each kind of prefix would save, leaf by leaf) into the repo; they live in a
   scratch directory that gets cleaned. Record the baseline: memory, load, open and
   query times at 200,000 rows. *Gate:* numbers committed to a notes file.
1. **Route and fence off the old engine.** Introduce `route`; switch insert, delete and
   split partitioning to it. The old iterator engine (`lattice::iterator`, `kve`, `kv`,
   unused `lval` variants) is kept, inside `#ifdef DTREE_LEGACY_ITERATOR` (off by
   default), so it still compiles on request. No change in behaviour. *Gate:* all
   existing tests, including §37-§49, with the macro off, and a build with it on.
   *Done 2026-12-21:* `store::route(lattice,row)` (with `below()`, the one lower-child rule) is
   used by insert, delete and `split_leaf`; the old engine sits behind `DTREE_LEGACY_ITERATOR`
   (compiles and passes store test with it on). Compatibility check: `tools/bench/compat.cpp`,
   files written by the previous commit and this one are byte-identical and read identically.
2. **Blocks, empty prefixes, new file format.** Add `block`, `row_cursor` and the
   `intvec` callback; make `search_leaf` stop copying leaves; save and load blocks
   directly. Every prefix is `""`, so query behaviour is identical and only memory,
   load time and file layout change. The file gets a version marker; the old format
   is still read. *Gate:* memory per row falls by an order of magnitude on the
   benchmark; old-format files load identically; new-format files round-trip.
3. **Packed path keys (optional, before or with prefixes).** Add `packed_interval` and
   `packed_path`, used for the lattice's keys and the blocks' prefix lists; convert at
   the edges. *Gate:* round trip of every path, map operations unchanged, and a
   measurement of the memory and comparison cost against today's keys.
4. **Turn prefixes on (optional).** `column_prefixes::from_path`, packing against it,
   `block::split` repacking against the children's longer prefixes. *Gate:* the lemma
   property test (below), the invariant audit, §46-§49, and a size report. On the
   benchmark the range rule saves 0.7% of value bytes after the 12 queries (section 2a),
   so expect little until the index is refined further; if the report shows under about
   5%, stop after phase 2 and leave the prefix list empty (the format already has room
   for it).
5. **Retire elision.** Delete `NOELIDECOLUMN`, the `path.h` operators and the commented
   code in `store.h`; update the notes that describe it. *Gate:* nothing refers to them.
6. **Evaluate on suffixes (optional).** For plain comparisons against a constant, compare
   the suffix with the constant minus the leaf's prefix instead of building a scalar; a
   constant that does not start with the prefix decides the whole leaf at once.
   *Gate:* a benchmark win, otherwise leave it out.
7. **Slimmer `lex::scalar` (separate track, any time after 0).** *Gate:* `number.test`,
   byte-sequence tests, the benchmark.
8. **Optional: front-coded keys.** The lattice's own keys (the paths of sibling leaves
   share long stretches) can be stored as "shared length with the previous key plus
   suffix". That is a different compression from the leaf prefixes: it needs no path
   context because it is relative to the neighbouring key, so it would be a
   self-contained container type usable at several levels (path keys, boundary sets).
   Only if the file size justifies it.

## 7. How we will know it is right

* **Lemma test** (new): random intervals with every combination of open/closed/unbounded
  ends over random byte keys, including NUL runs and `ff ff ff` and bounds that begin
  with `00` or `ff`; every key inside starts with the computed prefix, and `pack`/`unpack`
  round-trip every row.
* **Invariant audit** (new, debug only): every stored row of a leaf starts with each of
  the leaf's column prefixes and lies inside the leaf's path. This is the check that
  found the elision bug.
* The existing comparisons with a plain scan (§45, §46, §48, §49) now run with the
  index heavily split. §49's random trials get a variant with many equality lookups and
  a small leaf size so splits are frequent.
* **Order**: for random pairs of values, comparing suffixes of two values in the same
  leaf gives the same answer as comparing the full values (spec §2.1).
* **Compatibility**: databases written by the previous commit, including ones holding
  text, numbers, the empty string, short rows and split indexes, load unchanged.

## 8. Decisions (2026-12-20) and remaining risks

Decided:

1. A possible slowdown on first-run queries is acceptable for a large memory drop.
   (Still measure it at the end of phase 2, before phase 3.)
2. The file format may change. Plan: a version marker; read both formats; write the new
   one.
3. The old iterator engine stays, behind `#ifdef DTREE_LEGACY_ITERATOR`.
4. The compression goes into one new type (`block`) just above the scalar rather than
   into the bottom string type, for the reason given in section 3. The slimmer
   `lex::scalar` remains a separate, optional track.

Still open:

* **Evaluation cost.** Building a column per evaluated row costs an allocation. Phase 2
  builds only the columns an expression reads; phase 5 removes most of the rest.
* **Deleting from a block** copies the bytes after the row. Fine for small leaves; the
  initial single leaf with hundreds of thousands of rows is the case to measure, and a
  batch delete (collect, then remove in one pass) is the fix if it is slow.
* **Block encoding.** The plan reuses the existing container encoding (two separator
  bytes per element, pieces re-encoded as strings). A bespoke length-prefixed layout
  would be a few bytes smaller per row but would not compose with the other containers.
  Decide after the phase 2 size report.
* **Leaf size and shape.** After typical queries a few leaves are still huge (3 hold 42%
  of the rows in 2a), and those are where the bytes are. Splitting stops when a query
  stops failing more than 2 rows, so the index refines only where queries look. Smaller
  leaves everywhere would make the prefixes more effective but cost memory for
  the index itself; worth testing after phase 3.

## 9. What this does not change

The spec. §2.1 asks only that internal representations compare in byte order, and
prefix plus suffix is the original bytes. An implementation built from the spec stays
free to do something else.
