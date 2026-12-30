#!/usr/bin/env python3
"""Control for the guard of range arithmetic (DESIGN_NOTES 65c, 70): with SOAK_NO_GUARD=1 the mixed soak must FAIL on the pinned seed, or the soak cannot see an unsound range guard.
usage: tools/soak/guard_control.py SOAK_BINARY PINNED_SEED
The seed that fails depends on every random draw the soak makes, so any change to tools/soak/soak.cpp can make the pinned seed stop failing (it did on 2026-12-30: seed 144 became seed 40). If the pinned seed passes
this script searches seeds 1 to 600 and prints the first that fails, then exits 1: the gate stays red until the seed in the makefile is updated; if no seed fails in 600 the soak has lost the ability to see this fault.
Exit 0: the pinned seed fails with the guard off, as it must."""
import os, subprocess, sys
exe, pinned = sys.argv[1], int(sys.argv[2]); env = dict(os.environ, SOAK_NO_GUARD="1")
def fails(first, count): return subprocess.run([exe, "--mixed", str(first), str(count), "100"], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 1
if fails(pinned, 1):
    print("soak: control OK: with the guard of range arithmetic OFF, the mixed soak fails on seed %d, as it must" % pinned); sys.exit(0)
print("soak: CONTROL STALE: the mixed soak did not fail on seed %d with the guard off; searching seeds 1 to 600 ..." % pinned, flush=True)
for s in range(1, 601):
    if fails(s, 1): print("soak: the first seed that fails with the guard off is %d: put it in the makefile (and check the guard-on soak passes on it)" % s); sys.exit(1)
print("soak: CONTROL LOST: no seed from 1 to 600 fails with the guard off; the soak cannot see an unsound range guard"); sys.exit(1)
