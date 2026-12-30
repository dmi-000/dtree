# Test suite design: broad coverage, minimal redundancy, sporadic coverage of reliable code (DRAFT 2026-12-30)

Status: a design for review. Nothing here is built except the coverage tool (`tools/coverage/coverage.py`, branch `coverage-analysis`), whose first report (without the store test) is quoted below. Numbers marked *estimate* are not measurements.

## 1. What the gates cost now, and what is wasted (measured this session unless marked)
- One gate round is `make -B check` (about 80 minutes on this loaded machine), `make soak` (a few minutes), `make harden` (about 15 to 35 minutes). Run in parallel the wall time is `check`.
- `check` ran the store sections twice (the corpus replay of `store` only re-ran them: `main` ends in `exit(0)` before the fuzz loop, DESIGN_NOTES 69) and compiled every test twice; `harden` runs them a third time under sanitizers.
- The soak never reached the leaf seek (0 of about 8,000 queries), never reached a run of 17 to 256 rows, and its merge step was unreachable (DESIGN_NOTES 66d, 66g). The store fuzz loop is dead code. None of this showed in a pass/fail result.
- First coverage report, tests other than `store`: 74% of the executable lines and 80% of the functions of `qtl/`; `radix_map.h` and `iocommon.h` reached by nothing; `block::lower(scalar)`, `block::compare_rows` and the `kleen` helpers never called.

So the suite is both over-run (same sections 3 times) and under-covering (code nothing reaches; "covered" claims that were never counted).

## 2. Goals and the reading of "sporadic"
1. Every function of `qtl/` is reached by at least one test unit, and the suite KNOWS it (a coverage ledger, section 5).
2. A unit is not run twice in one gate unless it checks something different (sanitizers, optimisation level, another compiler).
3. Reliable code is exercised less often: each unit has a period `n`, it runs with probability `1/n` per gate (or on a seeded schedule, section 4), and `n` grows with the unit's demonstrated reliability. Code that changed, or that a changed line can reach, runs every time.
Reading of the request: "once in n runs, n tied to reliability" is taken as: the MORE reliable the covered code, the LARGER n. If the opposite was meant, only the formula in 4.3 flips.

## 3. Units, and what is known about each
A **unit** is the smallest thing that can be run alone and reports pass or fail:
- a test binary of the manifest (`out`, `string`, `container`, `number`, `interval`, `expr`, `sql`, `block`, `date`, `re_interval`);
- a SECTION of the store test (§37 to §60 and sub-sections 45a to 45j): today they cannot be run alone; the first change is a registry (section 6, step 2);
- the soak by seed range and by mode (plain, mixed, release, hardened), with the pinned seed 144 and the planted-fault controls as always-run units;
- the benchmarks' correctness checksums (mixed bench), the controls (`seek_control.py`).
For each unit the ledger holds: **cost** (CPU seconds), **covered set** (functions and lines, from `coverage.py`, per unit not per binary), **history** (runs, failures, the gate it last ran in), **hash of what it depends on** (the covered files' contents and the unit's own inputs), and **reach counters** (section 5.3).

## 4. Selection
### 4.1 Always run (the safety floor)
- **Smoke tier**, a few minutes: every cheap unit once, in a fixed order, cheapest first (a failure there ends the gate early).
- **Controls**: pinned seed 144, `seek_control.py`: they test the tests.
- **Impact tier**: every unit whose covered lines intersect the lines changed since that unit last passed. Lines come from `git diff` against the commit in the ledger; for DELETED lines the old coverage map is used. A unit's covered lines are its own, not its binary's.
### 4.2 Results cache
A unit whose dependency hash is unchanged since a passing run is deterministic by construction (the soak and benchmarks are seeded), so rerunning it can only detect a change of machine, compiler or load. It is skipped and counted as "cached, last run in gate G". The hash covers the covered files, the unit's inputs, the compiler version and flags. Hence for most gates after a small change to `store.h` only the units reaching the changed lines run.
### 4.3 Sporadic tier (the safety net for what impact analysis cannot see)
Impact analysis is not sound: it misses a changed macro, constant, layout or `inline` that alters code far from the changed line, a removed call, undefined behaviour, and anything a unit reaches by data and not by line. So every unit that was not selected above still runs with probability `1/n_u` per gate, with
`n_u = clamp( ceil( c / lambda_u ), 1, N_max )`, `lambda_u = (f_u + a) / (r_u + b)`
where `f_u` is the number of failures this unit has shown (or that its covered files have shown through any unit) in `r_u` runs, `a` and `b` a prior (start with `a = 1, b = 20`: a unit never seen to fail has `lambda = 0.05` and runs about once in `c / 0.05` gates), `c` a scale chosen so the total sporadic cost is a fixed share of the budget (say a quarter of the full suite), and `N_max` the longest a unit may go unrun (say 20 gates). The schedule is seeded by the gate number, logged, and reproducible. **Full run:** all units, no cache, before any push to the shared remote after a release-sized change, and at least every `N_max` gates, so no unit's latency is unbounded.
### 4.4 Escalation
A failing unit gets `n = 1` for the next gates, and every unit whose covered set overlaps it (by Jaccard over covered functions, above a threshold) runs in the next gate regardless of its period. A failure raises `f_u` for every file the unit covers. After the repair a unit's `n` grows again as runs pass.
### 4.5 Rolling seeds
The soak's seeds are a window that moves each gate (20 seeds per gate, seeds `20g .. 20g+19`) except the pinned ones: at the same cost per gate the suite has sampled `20 * gates` different seeds after a while. A sampled count is a lower bound (DESIGN principle): the ledger states the number of seeds run in total, not "0 failures" without it.

## 5. Redundancy and missed coverage
### 5.1 When a unit is redundant
By coverage alone: its covered lines are a subset of the union of the others'. That is necessary and NOT sufficient: a unit can check other values on the same lines. So redundancy is decided by planted faults: a unit is dropped (or demoted to the sporadic tier with a large `n`) only if every fault it kills is also killed by a retained unit. The mutation set is small and curated per layer (number encoding, interval operations, string comparison, store routing, the seek; the soak controls are the existing examples): about 5 to 10 faults per layer, each a script that plants it in a temporary copy (as `seek_control.py` does). The result is a unit-by-fault kill matrix, kept in the repo, which is also the record of how strong each test is.
### 5.2 Repeats to remove at once (no analysis needed)
1. The corpus replay of `store` (done on branch `check-faster`, DESIGN_NOTES 69).
2. The second compile of every test in `check` (same branch).
3. The same store sections plain and under sanitizers: run the sections ONCE under the sanitizers in the usual gate, and plain only in the sporadic tier and the full run (a section that needs exact timing or `-O0` stays plain). *Estimate:* removes one of three store runs from the usual gate.
### 5.3 Reach counters and coverage assertions
A randomized or data-driven unit must prove that it reached what it exists to test: the soak reports leaves sought, runs by size, tail rows rejected; a unit FAILS if a counter is below a floor stated next to the test (for example "at least 20 seeks with a run of 17 to 256 rows in 20 seeds"). This is what would have caught the soak that never reached the seek. Counters live in `traversal_stats` or the unit's own tally; floors are per unit and logged.
### 5.4 Missed coverage
- `coverage.py report` lists the functions and line ranges no unit reaches. Each is classified once: dead (delete), untested (write a unit), or reached only by a unit outside the manifest (put that unit in). First candidates: `radix_map.h`, `iocommon.h`, `block::lower(scalar)`, `block::compare_rows`, the `kleen` helpers, the dead store fuzz loop (to revive or remove).
- **Ratchet:** a gate fails if the number of reached functions, or the reach counters' floors, fall. **Diff coverage:** a change to `qtl/` is accompanied by a unit that reaches each changed function (reported by the planner from the diff and the covered sets); a changed function that no unit reaches is listed in the gate output.
- Line coverage says a line ran, not that its result was checked; the kill matrix (5.1) is the measure of that.

## 6. Build order (each step useful alone)
1. **Finish the coverage data**: instrumented `store` run (in progress), then the report with the store test. Cost: one long background run.
2. **Make store sections addressable**: a registry (`DTREE_SECTIONS=45i,55`, a list command), each section a function; no change of behaviour with the variable unset. Mechanical, large diff in `store.h`'s test region, and gated.
3. **Per-unit coverage**: with sections addressable, `coverage.py` records coverage per section and per soak seed window, not per binary.
4. **The ledger and planner** (`tools/gates/plan.py`, `tools/gates/ledger.json`): reads the covered sets, `git diff`, the hashes and the history; prints the list of units to run, with the reason for each (changed, cached, sporadic, escalated, control); updates the history after a run. Dry-run mode first: for the next ten gates it only prints what it WOULD skip, while the real gates still run in full, and the results are compared (did any skipped unit fail?).
5. **The kill matrix** for the first three layers; use it to demote or drop units.
6. **Reach floors** for the soak, then for the other randomized units.
7. Switch the gates to the planner once the dry runs agree.
*Estimate of the effect, not a measurement:* removing the replay, the second compile and one of three store runs takes a gate from about 80 minutes to about 30 to 35; the cache and impact tier would make most gates after a localized change cost the smoke tier plus the units that reach the changed lines.

## 7. Risks and what the design does not solve
- **Unsound selection.** Skipping units trades certainty for time. Bounded by: the sporadic probability, `N_max`, the full run before a shared push, the dry-run phase. A fault that the covering units miss and that only a skipped unit would catch is delayed by up to `N_max` gates.
- **Coverage from a `-O0` build** is not coverage of the optimized code; the release soak and the benchmarks remain separate units.
- **Estimates from sparse history** are noisy; the prior is a guess. Seed it with this session's evidence (bugs were found in `string.h`, the seek, the soak, the store test) and revise.
- **Nondeterminism** (timing, the machine load) is not covered by the cache; the sporadic tier is the only defence.
- **Reproducibility** of a failing sporadic run needs the gate number and seeds logged: the planner prints both.
- **Maintenance:** the registry and ledger are more machinery to keep correct; a planner bug that skips a unit it should run is silent. Mitigation: dry-run comparison, a control (a planted fault in a covered line must make the planner select a unit that kills it).

## 8. Decisions for the owner
1. Is "the more reliable, the larger n" the intended reading, and how large a share of a gate may the sporadic tier cost?
2. May the usual gate run the store sections once, under the sanitizers, and plain only sporadically?
3. Skip units by the results cache (5 to 7 above), or run every unit every gate and use selection only to reorder and to add extra seeds?
4. Is a full run before each push to the shared remote acceptable (it keeps one full gate per push, as now)?
5. The dead store fuzz loop: revive, or remove?
