# Prototype work for review (2026-12-28/29) — scratch-engine experiments, repository code unchanged

**Status of everything below: PROTOTYPE.** Nothing here is in the library (`qtl/`), and none of it has been run through `make check`, `make harden`, or any sanitiser. The scratch engines are copies of this repo (`1f5e626`) and of upstream blockport4 (`e80c417`) with the edits shown in the patches. Treat every number as measured on one Apple-silicon laptop, clang/libc++, often busy; times are wall clock, single runs unless said otherwise. Where a premise of mine failed, it is said so in place.

Entry points: `NOTATION_FRAMEWORK_DRAFT.md` (the design draft, sections in order of work), this file, `prototypes/README.md` (how to rebuild), `prototypes/synth/README.md`.

## 1. What was built and what was measured
| area | files | evidence (all reproducible from the files) |
|---|---|---|
| Notation and printer fixes (`~`/`!~`, `p[i]`, `+` dispatch with CONCAT, comments, boundary parse, `∞`, hints to lint, `FROM t[pred]`) | `NOTATION_PROTOTYPES.patch` (+ drivers) | full sql test suite passed on the scratch clones; no make check |
| Precision functions (PI/EXP/LN/SQRT with a digits argument; results as enclosing ranges) | `PRECISION_PROTOTYPE.patch`, `PRECISION_PROTOTYPE_*oracle.py` | 2,178 results vs a Python decimal oracle, 0 failures, width 1 ulp; controls caught (1,260 and 15 failures) |
| Range-exact LEFT/SUBSTR over ranges with a common prefix | same patch, `_string_oracle.py` | 1,950 results 0 failures (controls 561/646); 20,000-word store: rows evaluated 12.0 M to 2.9 M, same answers |
| Qat compiler + index advisor, families as DEFINITIONS | `QAT_COMPILER2_*`, `prototypes/scripts` | 25 supported queries 0 wrong vs independent expected sets; 10 of 10 predicted candidate counts exact after building the suggested families; 4 query forms unsupported and said so |
| String functions (TRANSLATE, REPLACE, SORTCHARS, UNIQ, REVERSE, LENGTH, CONCAT broadcasting over a pack, RIGHT, LEFT, SUBSTR), generators (CHARS, POSCHARS, NGRAMS, COMBOS, BLANKS), REGEX_REPLACE/REGEX_ALL on the engine's own regex with a dialect argument | `QAT_COMPILER2_string_functions.patch`, `prototypes/trees/bp4_*.patch` | `QAT_COMPILER2_generator_oracle.py`: 4,686 results vs Python `re`/itertools, 0 failures; regex-defined families equal Python over 210,773 words |
| Synthetic-column advisor on a synthetic table | `prototypes/synth/` | 14 queries, answers vs Python; 3 families suggested serving 5 queries; predictions exact 5/5; counters-only version: see section 3 |
| Split policy (already committed on `generalize`, §64) | see DESIGN_NOTES | not part of this review set |

## 2. What I would like checked, in order of value
1. **`price*2+1 > 995` is not pruned by the store; `price > 497` is.** 100,000 rows evaluated in every round for the first, 0 for the second from round 2. Is that known and intended (no range inversion of `+`/`*` by constants)? It decides whether the advisor's first suggestion for monotone expressions should be a rewrite (solve for the column) rather than a column. This was measured on the blockport4 scratch copy (the synthetic-column server is built there), so it is blockport4's behaviour plus my string functions; I did not run it on `generalize`.
2. **LEFT/SUBSTR `range_exact` with a common prefix** (`tree.h` in the exp4 archive). The argument is in the draft; a second reading of the three cases (inside the prefix, at its end, beyond it) would be valuable.
3. **Generators as packs** (`CONCAT` broadcasting over one pack; a string that happens to be an exact pack encoding is treated as a pack, as UNPACK already does). Is that acceptable, or should generators have a distinct return type?
4. **The regex accessor** (`backtracker::captured()` in `re_interval.h`, 3 lines) and the match rule: leftmost-FIRST even in the POSIX dialects, so `REGEX_REPLACE('ab','a|ab','X','egrep')` gives `Xb` where POSIX gives `X`.
5. **Tagged index rows in one store** (key in column 0 is the tag): on the blockport4 scratch copy, with about 4 M index rows over 210,773 words, most warm lookups took 0.01 to 3.5 ms; the slowest took 622 ms (a poor plan fetching 69,084 candidates). Anything in blockport4's design that makes this a poor idea?
6. **Real data.** A real table and a query log would test what a synthetic set cannot: column kinds, 50 to 200 queries with frequencies, the write rate. Nothing here has seen real queries.

## 3. Findings that changed my mind (so you do not have to rediscover them)
- A monotone expression is a REWRITE problem before it is a column problem (point 1 above).
- The advisor's baseline is the splitter's current state: `LEFT(name,3)='Smi'` evaluates 63,478 rows cold and 8,267 after other queries trained the lattice. An advisor driven by counters must wait for convergence, and counters cannot find a rewrite (`counters_run_norewrite.log`: both monotone queries get a column suggestion, 11 of 13 agree with the exact-count advisor; `counters_run_trained.log`: LEFT flips to decline by round 3, wrongly suggested at round 1).
- Summing per-family savings overstates the benefit when two families serve one query (2,345,814 against a true 2,042,566).
- The extra-column variant costs 2.5 to 92 ms in round 1 while the splitter learns; tagged index rows are fast immediately but return ids only (the cost of fetching the rest of the row is NOT measured).
- macOS `sed -E` does not support backreferences: it is not a valid oracle for them.

## 4. Not done (the unevaluated list)
`>`/`<` and the equation solver in the Qat compiler; lifting through anything but a TRANSLATE character map; composite (two-column) candidates; an automatic solver for rewrites; write-cost modelling; repeated timings; `make check`/sanitisers on any prototype; units/date arithmetic; leftmost-longest matching; a declarative CREATE INDEX that keeps rows in step on insert and delete.
