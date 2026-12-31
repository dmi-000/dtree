#!/usr/bin/env python3
"""Paired old/new performance comparison on one input (TEST_SUITE_DESIGN.md 8.3, stream C).
usage, from the repository root:   tools/bench/ab.py OLD_REF NEW_REF [--pairs N] [--rows R] [--rounds K] [--seed S] [--env NAME=VALUE ...]
  OLD_REF, NEW_REF   any git revision (a branch, a commit, HEAD, HEAD~3); the working tree is not used, so uncommitted edits are not measured
Both revisions are exported (git archive) into scratch directories and tools/bench/mixed.cpp of NEW_REF is built against each one (the same
workload on both; if OLD_REF lacks an API the benchmark uses, its build fails and that is reported, not hidden). The pair runs go ABBA ABBA ...
so that a drift in load, or a run landing on a fast core and the next on a slow one, hits both sides alike; each pair gives one ratio per
query kind (new ms/query divided by old). Reported per kind: the median ratio and the range over pairs; and a verdict only when EVERY pair
agrees on the direction AND the median lies outside the noise band. The band is MEASURED, not assumed: every pair also runs the old binary a second
time (old against old), and a kind's band is the largest departure from 1 that old-against-old showed on that kind (at least 3%). Without it, a
revision compared with itself showed 'slower in every pair' on a quarter of the kinds at 4 pairs (2026-12-30), which is what chance gives. A time is
never compared with a stored number from another day.
Separately and exactly: the engine's counters (rows visited, pruned, evaluated, yielded) and the answer checksums are compared between the two
revisions on the first pair. A different checksum means the two revisions answer a query differently, which outranks any speed.
Exit status: 0 completed, 1 a checksum differs (answers differ), 2 could not build or run."""
import json, os, re, statistics, subprocess, sys, tempfile

ROOT = os.getcwd()
CXX = os.environ.get("CXX", "clang++")
INC = ["-isystem", "/opt/homebrew/include"] if os.path.isdir("/opt/homebrew/include") else []
LINE = re.compile(r"^\s*(\d+)\s+(.*?)\s+([\d.]+) ms/query\s+(\d+) rows\s+visited (\d+) pruned (\d+) evaluated (\d+) yielded (\d+)\s+checksum (\w+)")


def export(ref, dest):
    os.makedirs(dest)
    p = subprocess.Popen(["git", "archive", ref], cwd=ROOT, stdout=subprocess.PIPE)
    subprocess.run(["tar", "-x", "-C", dest], stdin=p.stdout, check=True)
    if p.wait() != 0: sys.exit("ab: git archive %s failed" % ref)


def build(tree, bench_src, exe):
    r = subprocess.run([CXX, "-std=c++20", "-O1", "-w"] + INC + ["-iquote", tree, bench_src, "-o", exe], capture_output=True, text=True)
    if r.returncode != 0:
        print("ab: the benchmark does not build against", tree, "\n" + r.stderr[:1500]); sys.exit(2)


def run(exe, args, env):
    r = subprocess.run([exe] + args, capture_output=True, text=True, env=dict(os.environ, **env), cwd=ROOT)
    if r.returncode != 0: print("ab: run failed:", exe, r.stderr[:500]); sys.exit(2)
    out = {}
    for l in r.stdout.splitlines():
        m = LINE.match(l)
        if m: out[int(m.group(1))] = dict(name=m.group(2).strip(), ms=float(m.group(3)), rows=int(m.group(4)), counters=tuple(int(m.group(i)) for i in range(5, 9)), checksum=m.group(9))
    if len(out) < 5: print("ab: could not parse the benchmark's output:\n" + r.stdout[:600]); sys.exit(2)
    return out


def main():
    a = sys.argv[1:]
    if len(a) < 2: sys.exit(__doc__)
    old, new = a[0], a[1]; pairs = 5; rows = 4000; rounds = 5; seed = 1; env = {"ARITH": "1"}
    i = 2
    while i < len(a):
        if a[i] == "--pairs": pairs = int(a[i + 1]); i += 2
        elif a[i] == "--rows": rows = int(a[i + 1]); i += 2
        elif a[i] == "--rounds": rounds = int(a[i + 1]); i += 2
        elif a[i] == "--seed": seed = int(a[i + 1]); i += 2
        elif a[i] == "--env": k, v = a[i + 1].split("=", 1); env[k] = v; i += 2
        else: sys.exit(__doc__)
    args = [str(rows), str(rounds), str(seed), "1"]
    with tempfile.TemporaryDirectory() as d:
        trees = {"old": os.path.join(d, "old"), "new": os.path.join(d, "new")}
        export(old, trees["old"]); export(new, trees["new"])
        bench = os.path.join(trees["new"], "tools/bench/mixed.cpp")
        exes = {k: os.path.join(d, "mixed_" + k) for k in trees}
        for k in trees: build(trees[k], bench, exes[k])
        exes["aa"] = exes["old"]                                                   # the second copy of old: the noise reference
        runs = {"old": [], "new": [], "aa": []}
        orders = [("old", "new", "aa"), ("aa", "new", "old"), ("new", "aa", "old"), ("old", "aa", "new"), ("aa", "old", "new"), ("new", "old", "aa")]
        for p in range(pairs):
            for side in orders[p % 6]:                                            # every position in the run order is visited alike
                runs[side].append(run(exes[side], args, env))
        o0, n0 = runs["old"][0], runs["new"][0]
        differing = [k for k in sorted(o0) if k in n0 and o0[k]["checksum"] != n0[k]["checksum"]]
        cdiff = [k for k in sorted(o0) if k in n0 and o0[k]["counters"] != n0[k]["counters"]]
        print("ab %s (old) vs %s (new): %d rows, %d rounds, seed %d, %d pairs, order alternating, env %s" % (old, new, rows, rounds, seed, pairs, json.dumps(env)))
        print("answers: %s" % ("IDENTICAL on every kind (checksums)" if not differing else "DIFFER on kinds %s" % differing))
        print("counters (visited/pruned/evaluated/yielded): %s" % ("identical on every kind" if not cdiff else "differ on %d kinds: %s" % (len(cdiff), ", ".join(str(k) for k in cdiff))))
        print("\n kind  query                                    new/old median   range over pairs   noise band   verdict")
        for k in sorted(o0):
            rs = [runs["new"][p][k]["ms"] / runs["old"][p][k]["ms"] for p in range(pairs) if k in runs["new"][p] and k in runs["old"][p] and runs["old"][p][k]["ms"] > 0]
            if not rs: continue
            aa = [runs["aa"][p][k]["ms"] / runs["old"][p][k]["ms"] for p in range(pairs) if k in runs["aa"][p] and k in runs["old"][p] and runs["old"][p][k]["ms"] > 0]
            band = max([0.03] + [abs(x - 1) for x in aa]); med = statistics.median(rs)
            v = ("faster" if max(rs) < 1 and med < 1 - band else "slower" if min(rs) > 1 and med > 1 + band else "no difference found")
            print("%5d  %-40s %8.3f        %6.3f .. %6.3f      +-%.3f    %s" % (k, o0[k]["name"][:40], med, min(rs), max(rs), band, v))
        tot = [sum(runs["new"][p][k]["ms"] for k in o0 if k in runs["new"][p]) / sum(runs["old"][p][k]["ms"] for k in o0 if k in runs["old"][p]) for p in range(pairs)]
        taa = [sum(runs["aa"][p][k]["ms"] for k in o0 if k in runs["aa"][p]) / sum(runs["old"][p][k]["ms"] for k in o0 if k in runs["old"][p]) for p in range(pairs)]
        tband = max([0.03] + [abs(x - 1) for x in taa]); tmed = statistics.median(tot)
        print("\nall kinds, summed ms/query: median ratio %.3f, range %.3f .. %.3f, noise band +-%.3f (old against old: %.3f .. %.3f): %s" % (tmed, min(tot), max(tot), tband, min(taa), max(taa),
              "faster" if max(tot) < 1 and tmed < 1 - tband else "slower" if min(tot) > 1 and tmed > 1 + tband else "no difference found"))
        print("Times are wall-clock per query on a machine with fast and slow cores and other load: read the range, not just the median.")
    sys.exit(1 if differing else 0)


if __name__ == "__main__":
    main()
