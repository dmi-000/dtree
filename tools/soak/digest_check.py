#!/usr/bin/env python3
"""The pinned soak profile must keep generating the SAME inputs (same input, same output: results, counters and the pinned control seed are only comparable if the inputs are). usage: tools/soak/digest_check.py SOAK_BINARY plain|mixed
Runs the soak (20 seeds, 100 rounds) and compares the digest of its inputs with tools/soak/digests.txt. Exit 1 if they differ or the run fails."""
import re, subprocess, sys
exe, mode = sys.argv[1], sys.argv[2]; label = "%s 20 seeds x 100 rounds" % mode
want = None
for l in open("tools/soak/digests.txt"):
    if l.startswith(label): want = l.split()[-1]
args = [exe] + (["--mixed"] if mode == "mixed" else []) + ["1", "20", "100"]
r = subprocess.run(args, capture_output=True, text=True); out = r.stdout + r.stderr
m = re.search(r"inputs digest (\w+)", out); line = [l for l in out.splitlines() if l.startswith("soak: ") and "seeds" in l]
print(line[-1][:200] if line else "soak: no summary line")
if r.returncode != 0: print("soak: %s FAILED (exit %d)" % (mode, r.returncode)); sys.exit(1)
if not m or want is None: print("soak: no digest to compare (%s)" % mode); sys.exit(1)
if m.group(1) != want:
    print("soak: INPUTS CHANGED: the %s profile generated different inputs (digest %s, pinned %s). If the generator was changed on purpose, re-pin tools/soak/digests.txt, the guard control seed and the counter baseline." % (mode, m.group(1), want)); sys.exit(1)
print("soak: inputs of the %s profile unchanged (digest %s)" % (mode, want))
