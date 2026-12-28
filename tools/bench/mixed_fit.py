#!/usr/bin/env python3
"""Runs build/mixed once per query kind and per split mode, collects instructions retired (/usr/bin/time -l) and the traversal
counters, checks that the two modes return the same answers (a checksum per kind), subtracts the load, and fits
    instructions = a * vertices_visited + b * rows_evaluated + c * rows_yielded
over all the runs, which says what one vertex visit and one row evaluation cost, so a rule for when a split pays can be a formula.
usage: tools/bench/mixed_fit.py ROWS ROUNDS [BINARY]       (macOS /usr/bin/time -l; the fit needs numpy)"""
import re, subprocess, sys
import numpy as np

rows = sys.argv[1] if len(sys.argv) > 1 else "10000"
rounds = sys.argv[2] if len(sys.argv) > 2 else "10"
binary = sys.argv[3] if len(sys.argv) > 3 else "build/mixed"

def run(split, kind, r):
    p = subprocess.run(["/usr/bin/time", "-l", binary, rows, str(r), str(split), "1", str(kind)], capture_output=True, text=True)
    ins = int(re.search(r"(\d+)\s+instructions retired", p.stderr).group(1))
    return ins, p.stdout

# the load alone (no queries) is the same in both modes; subtract it
load = run(1, 1, 0)[0]
print(f"load only: {load/1e9:.3f} G instructions")
data = []                       # (kind, split, instructions, visited, pruned, evaluated, yielded, checksum, ms_per_query)
for kind in range(1, 17):
    sums = {}
    for split in (0, 1):
        ins, out = run(split, kind, int(rounds))
        m = re.search(r"visited (\d+) pruned (\d+) evaluated (\d+) yielded (\d+)\s+checksum (\w+)", out)
        ms = float(re.search(r"([\d.]+) ms/query", out).group(1))
        v, pr, ev, y, cs = int(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4)), m.group(5)
        sums[split] = cs
        data.append((kind, split, ins - load, v, pr, ev, y, cs, ms))
    if sums[0] != sums[1]:
        print(f"ANSWERS DIFFER for kind {kind}: checksum off {sums[0]} on {sums[1]}")
        sys.exit(1)
print("answers identical in both modes for every kind (checksum of the returned rows)")
print(f"{'kind':>4} {'split':>5} {'G instr':>9} {'ms/query':>9} {'visited':>9} {'pruned':>8} {'evaluated':>10} {'yielded':>9}")
for d in data:
    print(f"{d[0]:>4} {d[1]:>5} {d[2]/1e9:>9.3f} {d[8]:>9.3f} {d[3]:>9} {d[4]:>8} {d[5]:>10} {d[6]:>9}")
X = np.array([[d[3], d[5], d[6]] for d in data], dtype=float)
y = np.array([d[2] for d in data], dtype=float)
coef, res, rank, sv = np.linalg.lstsq(X, y, rcond=None)
pred = X @ coef
err = np.abs(pred - y) / y
print(f"\nfit: instructions = {coef[0]:.0f} * vertices_visited + {coef[1]:.0f} * rows_evaluated + {coef[2]:.0f} * rows_yielded")
print(f"     over {len(data)} runs; relative error of the fit: median {np.median(err)*100:.1f}%, worst {err.max()*100:.1f}%")
print(f"     so one vertex visit costs about {coef[0]/coef[1]:.1f} row evaluations")
