#!/usr/bin/env python3
"""Control for the counter gate (tools/bench/counters.py): does it see a change that leaves every answer alone?
usage, from the repository root:   tools/bench/counters_control.py [MUTANT ...]        default: rand8_1 rand8_8 rand8_9
Each MUTANT is a name in tools/coverage/out/mutants.json (tools/coverage/random_mutants.py generate). It is planted in a scratch copy of qtl/ and the gate is
run there against THIS tree's baseline; the gate must report a difference (exit 1). The default three are the random mutants that changed no answer and so
survived every test until counters_all.cpp existed: the count shortcut at equality, nested arithmetic refused for range answers, a statistic.
Exit 0 every mutant is seen, 1 one is not."""
import json, os, shutil, subprocess, sys, tempfile
ROOT = os.getcwd(); names = sys.argv[1:] or ["rand8_1", "rand8_8", "rand8_9"]
ms = {m["name"]: m for m in json.load(open(os.path.join(ROOT, "tools/coverage/out/mutants.json")))["mutants"]}
bad = 0
for n in names:
    m = ms[n]
    with tempfile.TemporaryDirectory() as d:
        for sub in ("qtl", "re_and"): shutil.copytree(os.path.join(ROOT, sub), os.path.join(d, sub))
        os.makedirs(os.path.join(d, "tools/bench")); [shutil.copy(os.path.join(ROOT, "tools/bench", f), os.path.join(d, "tools/bench", f)) for f in os.listdir(os.path.join(ROOT, "tools/bench")) if f.endswith((".py", ".cpp", ".json"))]
        p = os.path.join(d, m["file"]); s = open(p).read()
        if s.count(m["old"]) != 1: print("%s: the mutant's text is not in %s any more" % (n, m["file"])); bad += 1; continue
        open(p, "w").write(s.replace(m["old"], m["new"]))
        r = subprocess.run([sys.executable, "tools/bench/counters.py"], cwd=d, capture_output=True, text=True)
        diffs = [l for l in r.stdout.splitlines() if l.startswith("counters:") and "baseline" in l]
        print("%-9s %s:%d  gate exit %d, %d differing counter group(s)%s" % (n, m["file"], m["line"], r.returncode, len(diffs), "" if r.returncode == 1 else "   NOT SEEN"))
        if r.returncode != 1: bad += 1
sys.exit(1 if bad else 0)
