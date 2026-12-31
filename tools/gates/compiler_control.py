#!/usr/bin/env python3
"""Control for the compiler rules of tools/gates/run.py (TEST_SUITE_DESIGN.md 8.5). usage, from the repository root:  tools/gates/compiler_control.py
Pure rules first (no compiler needed): the primary compiler is a function of the run id, consecutive ids use both compilers, and the same id always the same one; a unit that fails
on one compiler is recorded with that compiler, stays recorded until it passes everywhere it ran, keeps an earlier failure on a compiler that did not run it this time, and is dropped
once clean. Then one real run on the units `number` and `date` with every compiler present: both must build with each, each unit must run once on the primary only, and with --both on
every compiler. Exit 0 when every expectation holds."""
import importlib.util, os, subprocess, sys

ROOT = os.getcwd(); bad = 0
spec = importlib.util.spec_from_file_location("run", os.path.join(ROOT, "tools/gates/run.py")); run = importlib.util.module_from_spec(spec); spec.loader.exec_module(run)


def expect(what, got, want):
    global bad
    if got != want: bad += 1; print("FAIL %-60s got %r, wanted %r" % (what, got, want))
    else: print("ok   %-60s %r" % (what, got))


ids = ["2026-12-%02d" % d for d in range(1, 29)]; picks = [run.primary_index(i, 2) for i in ids]
expect("the same run id always gives the same primary", [run.primary_index("x", 2) for _ in range(3)], [run.primary_index("x", 2)] * 3)
expect("over 28 consecutive ids both compilers are the primary", sorted(set(picks)), [0, 1])
expect("neither compiler is primary less than a third of the time", min(picks.count(0), picks.count(1)) * 3 >= len(picks), True)
expect("a fresh failure is recorded with its compiler", run.next_failed({}, {"u": {"clang++": True, "g++": False}}), {"u": ["g++"]})
expect("a passing run drops nothing it did not run", run.next_failed({"u": ["g++"]}, {"v": {"clang++": True}}), {"u": ["g++"]})
expect("an earlier failure on a compiler that did not run stays", run.next_failed({"u": ["g++"]}, {"u": {"clang++": True}}), {"u": ["g++"]})
expect("passing on the failing compiler clears it", run.next_failed({"u": ["g++"]}, {"u": {"clang++": True, "g++": True}}), {})
expect("failing on the other compiler moves the record", run.next_failed({"u": ["g++"]}, {"u": {"clang++": False, "g++": True}}), {"u": ["clang++"]})
cxx = run.default_cxx()
if len(cxx) < 2: print("note: one compiler only (%s): the real run below is skipped" % cxx[0])
else:
    base = [sys.executable, "tools/gates/run.py", "--units", "number,date", "--cxx", ",".join(cxx), "--no-record"]
    one = subprocess.run(base + ["--rotate", "A"], capture_output=True, text=True).stdout
    both = subprocess.run(base + ["--both"], capture_output=True, text=True).stdout
    names = [os.path.basename(c) for c in cxx]; prim = names[run.primary_index("A", len(names))]
    count = lambda out, cc, u: sum(1 for l in out.splitlines() if l.startswith("ok") and l.split()[1] == u and l.split()[2] == cc)
    expect("both units ran on the primary (" + prim + ") exactly once", (count(one, prim, "number"), count(one, prim, "date")), (1, 1))
    expect("neither ran on the other compiler without --both", sum(count(one, c, u) for c in names if c != prim for u in ("number", "date")), 0)
    expect("with --both each unit ran on every compiler", sorted((c, u) for c in names for u in ("number", "date") if count(both, c, u)), sorted((c, u) for c in names for u in ("number", "date")))
    expect("every binary built with every compiler (no build failure line)", "does not compile" in one + both, False)
if len(cxx) >= 2:
    import json, tempfile
    with tempfile.TemporaryDirectory() as d:
        ff = os.path.join(d, "failed.json"); json.dump({"number": [names[1 - run.primary_index("A", len(names))]]}, open(ff, "w"))     # number failed last time, on the compiler that is NOT primary
        out = subprocess.run(base + ["--rotate", "A"], capture_output=True, text=True, env=dict(os.environ, DTREE_FAILED_FILE=ff)).stdout
        expect("a recorded failure: number runs on EVERY compiler", sorted(c for c in names if count(out, c, "number")), sorted(names))
        expect("a recorded failure: date, not recorded, runs on the primary only", sorted(c for c in names if count(out, c, "date")), [prim])
        rec = json.load(open(ff))
        subprocess.run([a for a in base if a != "--no-record"] + ["--rotate", "A"], capture_output=True, text=True, env=dict(os.environ, DTREE_FAILED_FILE=ff))
        expect("after it passes on every compiler the record is cleared", json.load(open(ff)), {})
print("\n%s" % ("every expectation holds" if not bad else "%d expectation(s) FAILED" % bad)); sys.exit(1 if bad else 0)
