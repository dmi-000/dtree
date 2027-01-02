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

## 3a. Addendum 2026-12-30: stdin-driven units and pilot results

A unit is a binary plus a stdin source. string, number, interval, expr, container, sql and out read stdin; under /dev/null they run nothing, so their unit is `<name>:corpus` (sorted corpus files on stdin, `coverage.py stdin_for`). The pilot confirms it: `string:corpus` kills `string_complement`, `string` does not. Corpora are tiny (69-450 B); growing them is stream B work. Three of eight planted faults are caught by one unit only (affine_hint_flip: store:45f; plain_number_wrong: store:45g; interval_guard_off: pinned soak seed 144), so those units are not candidates for sporadic demotion until a second guard exists; a defaults test (switch values asserted) is the cheap one for the interval guard. Pilot faults are clustered where work was done; zero kills means "not distinguished", not "redundant".

Second guards written 2026-12-30 (branch test-guards): store sections 36d (defaults) and 36e (affine hints, no store), `plain_number_tests()` in number.h, and the counter gate for the learning-only seek fault. After them no planted fault depends on a single unit. Remaining caveat: the fault set is still eight faults chosen by the author; the next pilot should add faults in parsing, output, containers and dates, and should list `counters` as a unit.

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

## 8. Three streams (owner's principles, 2026-12-30)
The owner's statement: new code is tested thoroughly before it is pushed; old, well-tested code need not be retested every time, but new code may call old code in new ways or hand it new values; reliable code can still hide bugs, so there must be ongoing tests with different inputs probing other conditions and untested corners, without requiring the gates to do all of that every time; and old and new code are compared for PERFORMANCE on consistent input. That makes three streams with different rules, and sections 4 to 6 above are the first of them; the decisions are in section 9.

### 8.1 Stream A, the gate: new code thoroughly, old code by cache and sample
- **A change is not only its own lines.** The impact tier (4.1) selects units by the lines they reach; the owner's point adds the BOUNDARY: (1) the CALLERS of a changed function (units that reach a call site of it) run, since its results changed; (2) the CALLEES it now calls in a new way (new argument values, a new order of calls) are exercised through the changed code, not by their own old tests, which feed them the old values. So a change to `qtl/` carries (a) a unit that reaches each changed function (diff coverage, 5.4), (b) a **reach counter with a floor** for the new path (5.3), (c) a **differential oracle**: the old behaviour kept behind a switch and compared on the same random workload, answers identical, counters different (done by hand this session for the leaf seek, the tail prefilter, the sampled splits and the arithmetic ranges; made a rule here), and (d) a **planted-fault control** that the new unit kills (`seek_control.py` is the pattern).
- **Old code that a change does not touch** is skipped by the results cache and visited by the sporadic tier (4.2, 4.3); its `n` follows its record.
- The gate's cost is therefore proportional to the size and reach of the change, not to the size of the suite.

### 8.2 Stream B, exploration: different inputs, untested corners, outside the gate
Runs in the background and between gates, never blocks a push, and its findings enter stream A as pinned units.
- **B1 rolling seeds:** the soak (and any seeded unit) runs further seeds than the gate does, a larger window each time (hundreds of seeds, more rounds), with the cumulative number of seeds and of distinct generated conditions logged. A sampled count is a lower bound; the ledger says how many.
- **B2 wider generators:** vary what the gate holds fixed: leaf sizes, value pools, number of columns, strings with NUL, junk bytes, infinities, short rows, duplicate rows, bulk loads with few or many distinct leading values, tails of every length, merge timing, save and reload. The parameter space is stated and each run draws from it; the run records which cells it visited.
- **B3 targets from the coverage report:** every unreached line or function (REPORT.md) is a target; a generator or a unit is written until it reaches it (or the code is declared dead and removed). The ratchet (5.4) keeps the list from growing.
- **B4 differential modes:** every optimization switch pair (seek, tail prefilter, sampled splits, arithmetic ranges, leaf ranges, whole-leaf shortcut, count shortcut) is run on the same random workload with the switch on and off; answers must be equal. This covers combinations of switches the gate never tries together.
- **B5 other builds:** the same randomized units under ASan and UBSan, the release build (`NDEBUG`), another compiler (g++), another optimization level; each is a different failure class.
- **B6 quality of the tests themselves:** the planted-fault pilot is rerun now and then and its kill matrix compared; a fault that nothing kills is a task.
- **B7 triage:** a failure found here is minimized (smallest seed, rounds, rows), reproduced with the logged seed, fixed, and added to the pinned corpus (stream A) with the fault that exposed it.
Resource rule: B runs while the machine is idle or on a schedule; it is allowed to be slow and to be killed; it does not share a machine with a timing measurement of stream C.

### 8.3 Stream C, performance: old against new, on the same input
- **Fixed inputs.** `tools/bench/` (mixed benchmark with seed and checksums, composite lookup, seek cutoff, the 200,000-row benchmark, the unique-id and tail probes). The inputs are generated from seeds, their checksums are recorded, and the answers must equal the old version's before any time is compared.
- **Deterministic first.** The engine's counters (`traversal_stats`: vertices visited, rows evaluated, leaves, leaves sought, tail rows rejected, lattice size) are exact and noise-free: they are GATED, with the accepted value kept per benchmark (for example the 19-kind mixed benchmark: 4,133 leaves, 8,265 vertices). A change that moves them must say so. Times are measured in CPU time or instructions retired (wall-clock was off by 2 times on this machine, AGENTS.md) and are ADVISORY.
- **Paired A/B.** Old and new binaries are built from the baseline commit and the change, run alternately on the same input several times, and compared as ratios with their spread; the baseline commit is the last one that passed the full gate. A difference counts only beyond the spread of the pairs.
- **A ledger of baselines** (per benchmark, input hash, compiler, machine): `tools/bench/BASELINE.md` holds the human-readable numbers; a machine-readable file next to it holds what the planner compares against. It is updated when a change is accepted, with the reason.
- **When it runs:** on a change to code the benchmark reaches (the impact tier, using the same coverage map), and in the sporadic tier otherwise; the full set before a push that changes the engine.
- **Known limit:** the benchmarks are the ones we wrote (and the lookups, joins, sorted probes and the SQL layer have fewer than the point lookups); a regression in a shape nothing measures is invisible. Stream B3 applies to benchmarks too: list the code paths no benchmark reaches.

Note (owner, 2026-12-30): CPU time also depends on whether the process ran on a fast or a slow core (and on niced background load), so a time is a weak signal even as CPU time. Only exact counters (leaves, vertices, rows evaluated, sought, prefiltered) may gate; times are advisory and, to compare old and new, must be paired A/B runs, interleaved, repeated, reported as a ratio with its spread, never as one number against a stored baseline.

### 8.4 What this changes in the build order (section 6)
Add after step 4: (4b) the differential-oracle rule and the reach floors in the gate; (4c) the benchmark ledger with the counter gates and the paired A/B runner; (5b) stream B as a scheduled job (the soak with larger windows and the generator parameter space; the switch-pair modes) with its own log and the pinned corpus it feeds.

### 8.5 Policy (owner, 2026-12-31): the gate tests what changed; completeness is for quality assurance
If testing only what has changed works, the gate skips tests of unchanged code. More complete testing still happens, for quality assurance and to discover gaps in the tests, but it is not the gate: it is impractical to test all possible conditions. Where possible a design should let simple, provable properties guarantee the behaviour wanted, so that tests check the properties (and the finite objects they reduce to) and not samples of an infinite domain.
What this asks of the machinery, and what exists (2026-12-31):
- THE GATE: the floor (cheap tests, always) + the units that executed a changed line (`tools/gates/plan.py`, validated: it selected every killer of 8 planted faults and of 23 random mutants) + a content-hash results cache for what is unchanged (`tools/gates/cache.py`, with a control). Both are DRY RUNS today: `make check` still runs everything with -B. Before the gate can rest on them: an end-to-end control on the real tree (edit a real header, see exactly the dependent tests rerun; plant a fault in it, see the gate fail), the selection written down as a rule the gate prints with its reasons, and a decision on what counts as 'changed' (test code, makefile, tools, data formats).
- QUALITY ASSURANCE (not gating, scheduled or run when idle, its findings feed the gate): the full `make -B check`, `make harden`, the soak's explore profile, the stream B explorer, random-mutant batches (`random_mutants.py`), the pilot, the call graph and coverage reports. A failure here is a gap in the gate: fix it AND add the guard that would have caught it (every mutant gap so far became a test with a control).
- THE RISK, stated: a gate that skips something that mattered is a false pass. What limits it: the QA stream finds such a case sooner or later; the selection tools have controls; a full run before a push to a shared branch is a choice the owner can keep or drop (section 9).
- COMPILERS (owner, 2026-12-31): new code must compile on both clang++ and g++ (g++-13 from Homebrew builds `store.h` in 9 s, so compiling both is cheap). Tests of code we expect to work may ALTERNATE between the two compilers from one run to the next, so each compiler sees each unit regularly without doubling the cost. When code needs a fix, the fix is tested with BOTH. In `tools/gates/run.py`: the selected units RUN on one compiler, chosen by the run id (`--rotate`), and every needed binary is also BUILT with the other (`build only`); a unit that failed on its last run is recorded in `tools/gates/failed.json` and runs on both compilers until it passes on both; `--both` forces both. Not covered: the sanitizer build (`make harden`) is clang-only here, and the two libraries are libc++ and the Homebrew libstdc++; Chris's Linux runs add glibc.
- DESIGN FOR PROVABLE PROPERTIES: the number encoding is the example. Its specification is five properties (encode and decode agree; byte order is numeric order; negation is the byte complement; an encoding is self-terminating; one value, one encoding), and the design reduces them to FINITE objects: a table of about 12,000 exponent rows whose sortedness and prefix-freeness can be checked exhaustively once, and per-row digit coding whose monotonicity is a short argument; `property_tests()` and `exponent_group_tests()` check exactly that, over every exponent. The same shape applies to the leaf seek (correctness follows from `block`'s invariant that its sorted part is sorted by the whole row and from `column_bounds` returning closed bounds), to splitting (the rows of a leaf partition), and to range arithmetic (its guard conditions). Candidates to build: invariant checkers (`block::check()`, `lattice::check()`) callable from the soak after every operation, so a break names the invariant and not a wrong answer ten steps later.

## 9. Decisions for the owner
**Decided 2027-01-01 (owner): `make check` is the incremental gate.** It runs tools/gates/run.py (selection by coverage, each needed unit built with clang++ and g++, run on one of them by rotation, failed units on both); a change the planner cannot place, or no baseline, selects everything. The complete run of every test in tests-manifest is `make -B check-all` (QA, gap discovery, and the full run before a push to a shared branch if the owner keeps one: decision 4 below is still open). After a push refresh the baseline (coverage.py build, run, export) or the planner selects everything.
1. Is "the more reliable, the larger n" the intended reading, and how large a share of a gate may the sporadic tier cost?
2. May the usual gate run the store sections once, under the sanitizers, and plain only sporadically?
3. Skip units by the results cache (5 to 7 above), or run every unit every gate and use selection only to reorder and to add extra seeds?
4. Is a full run before each push to the shared remote acceptable (it keeps one full gate per push, as now)?
5. The dead store fuzz loop: revive, or remove?
6. Stream B: where and when does it run (this machine, idle hours, a schedule), and how long may a run take?
7. Stream C: which counters are gated exactly, and how much CPU-time difference counts as a regression (I suggest the spread of the paired runs, and at least 10 percent)?
