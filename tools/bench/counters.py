#!/usr/bin/env python3
"""Deterministic counter gate (TEST_SUITE_DESIGN.md 8.3, stream C): the engine's traversal counters on seeded workloads, compared EXACTLY with a recorded baseline.
usage, from the repository root:  tools/bench/counters.py [--update]
Runs tools/bench/mixed.cpp (19 kinds with ARITH=1, 10,000 rows, 10 rounds, seed 1, splitting on) built at -O1, and records for every kind: vertices visited, pruned, leaf rows evaluated, rows yielded, the checksum of the rows
returned, and for the whole run the number of leaves and vertices. The counters do not depend on the machine's speed or load, so a difference is a change in what the engine DOES, never noise: the run exits 1 and
prints each difference. Times are not recorded (they are advisory and live in tools/bench/BASELINE.md). --update rewrites tools/bench/counters.baseline.json: do that only when the change is meant, and say why in the commit.
Determinism is itself checked: the workload is run twice and the two outputs must be identical, or the gate refuses to compare."""
import json, os, re, shlex, subprocess, sys, tempfile
ROOT = os.getcwd(); BASE = os.path.join(ROOT, "tools/bench/counters.baseline.json")
# COUNTERS_FLAGS: extra compiler flags, e.g. the sanitizers and the library's checks (make harden passes HARDEN_FLAGS): the counts must come out exactly the same, and the benchmark programs, which nothing else
# sanitizes, are then run under them (owner's request, 2027-01-02). Note the counters are compared with the baseline either way; a difference under the sanitizers is undefined behaviour changing a result.
EXTRA = shlex.split(os.environ.get("COUNTERS_FLAGS", ""))
CXX = os.environ.get("CXX", "clang++"); INC = ["-isystem", "/opt/homebrew/include"] if os.path.isdir("/opt/homebrew/include") else []
# name: (program, arguments, environment). `mixed` prints four counters per query kind; `all` (counters_all.cpp) prints all thirteen for a few queries that mixed
# does not have (composite seek, tail prefilter, COUNT, nested arithmetic): the random mutants rand8_1, rand8_8, rand8_9 survived every test until it existed.
WORKLOADS = {"mixed_19kinds_10000x10_seed1": ("mixed", ["10000", "10", "1", "1"], {"ARITH": "1"}),
             "all_counters_10queries_6000x4_seed1": ("all", ["6000", "4", "1"], {})}
SOURCES = {"mixed": "tools/bench/mixed.cpp", "all": "tools/bench/counters_all.cpp"}
def build(d):
    exes = {}
    for k in sorted({w[0] for w in WORKLOADS.values()}):
        exes[k] = os.path.join(d, k); subprocess.run([CXX, "-std=c++20", "-O1", "-w"] + EXTRA + INC + ["-iquote", ".", SOURCES[k], "-o", exes[k]], check=True, cwd=ROOT)
    return exes
LINE = re.compile(r"^\s*(\d+)\s.*?visited (\d+) pruned (\d+) evaluated (\d+) yielded (\d+)\s+checksum (\w+)")
ALLLINE = re.compile(r"^C (\d+) .*? \| (.*)$")
def run(exe, args, env):
    r = subprocess.run([exe] + args, capture_output=True, text=True, env=dict(os.environ, **env), cwd=ROOT, check=True); out = {}
    for l in r.stdout.splitlines():
        m = ALLLINE.match(l)
        if m: out["query%02d" % int(m.group(1))] = {k: (v if k == "checksum" else int(v)) for k, v in (x.split("=") for x in m.group(2).split())}; continue
        m = LINE.match(l)
        if m: out["kind%02d" % int(m.group(1))] = {"visited": int(m.group(2)), "pruned": int(m.group(3)), "evaluated": int(m.group(4)), "yielded": int(m.group(5)), "checksum": m.group(6)}
        m = re.search(r"leaves (\d+), vertices (\d+)", l)
        if m: out["lattice"] = {"leaves": int(m.group(1)), "vertices": int(m.group(2))}
    if len(out) < 5: sys.exit("counters: could not parse the benchmark's output:\n" + r.stdout[:600])
    return out
def main():
    with tempfile.TemporaryDirectory() as d:
        exe = build(d); res = {}
        for name, (prog, args, env) in WORKLOADS.items():
            a = run(exe[prog], args, env); b = run(exe[prog], args, env)
            if a != b: sys.exit("counters: %s is NOT deterministic (two runs differ); the gate cannot compare it" % name)
            res[name] = a
    if "--update" in sys.argv:
        json.dump(res, open(BASE, "w"), indent=1, sort_keys=True); print("counters: baseline written (%d workloads)" % len(res)); return
    if not os.path.exists(BASE): sys.exit("counters: no baseline (run with --update once)")
    old = json.load(open(BASE)); bad = 0
    for name, cur in res.items():
        for k in sorted(set(cur) | set(old.get(name, {}))):
            if cur.get(k) != old.get(name, {}).get(k): bad += 1; print("counters: %s %s: baseline %s, now %s" % (name, k, old.get(name, {}).get(k), cur.get(k)))
    for name in old:
        if name not in res: bad += 1; print("counters: workload %s is in the baseline but was not run" % name)
    print("counters: %s (%d workloads, %d differences)" % ("OK" if not bad else "DIFFERENT", len(res), bad)); sys.exit(1 if bad else 0)
main()
