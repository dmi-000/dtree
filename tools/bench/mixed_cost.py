#!/usr/bin/env python3
"""What does one vertex visit cost, and one row evaluation? Runs build/mixed (splitting on, so the lattice fragments as it does under mixed
queries), freezes the lattice, then times every kind of query against its own traversal counters and fits
    seconds = a * vertices_visited + b * rows_evaluated + c * rows_yielded
usage: tools/bench/mixed_cost.py ROWS ROUNDS [BINARY]      (needs numpy). Timing, not instructions: run when the machine is quiet, and read the fit error."""
import re, subprocess, sys
import numpy as np
rows = sys.argv[1] if len(sys.argv) > 1 else "10000"; rounds = sys.argv[2] if len(sys.argv) > 2 else "10"; binary = sys.argv[3] if len(sys.argv) > 3 else "build/mixed"
out = subprocess.run([binary, rows, rounds, "1", "1", "0", "1"], capture_output=True, text=True).stdout
q = [l.split() for l in out.splitlines() if l.startswith("Q ")]
print(next(l for l in out.splitlines() if l.startswith("queries")))
X = np.array([[float(r[3]), float(r[4]), float(r[5])] for r in q]); y = np.array([float(r[2]) for r in q])
coef = np.linalg.lstsq(X, y, rcond=None)[0]
err = np.abs(X @ coef - y) / y
print(f"{len(q)} queries on the frozen lattice; vertices visited per query: min {int(X[:,0].min())}, median {int(np.median(X[:,0]))}, max {int(X[:,0].max())}")
print(f"fit: seconds = {coef[0]*1e9:.0f} ns * vertices_visited + {coef[1]*1e9:.0f} ns * rows_evaluated + {coef[2]*1e9:.0f} ns * rows_yielded")
print(f"     relative error: median {np.median(err)*100:.1f}%, worst {err.max()*100:.1f}%;  one vertex visit = {coef[0]/coef[1]:.1f} row evaluations")
