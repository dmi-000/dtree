#!/usr/bin/env python3
"""Control for the leaf seek (DESIGN_NOTES 66d): plants a fault in a TEMPORARY copy of qtl/ and requires that the mixed soak fails on it.

The faults: the seek narrows on column 1 even when column 0 is not a point (so `(c0=7 and c1=40) or (c0=8 and c1=41)` skips rows it must return). A soak whose lookups never reach the seek,
or whose model does not check them, would pass on the faulty copy and this script would say so. Usage (from the repository root): tools/soak/seek_control.py [CXX]
Exit 0: the soak caught every fault, as it must. Exit 1: it missed one (the soak cannot see that kind of fault).
"""
import os, shutil, subprocess, sys, tempfile
cxx = sys.argv[1] if len(sys.argv) > 1 else "c++"
root = os.getcwd()
# Each fault: (what it is, [(text that must be in qtl/store.h, its replacement)]). The mixed soak must fail on each, in a temporary copy.
FAULTS = [
  ("the seek narrows on column 1 even when column 0 is a range",
   [("          if( !point ){ break; }\n        }\n        // A run that matches", "          if( !point && c > 0 ){ break; }\n        }\n        // A run that matches")]),
  ("the seek of a range on column 0 drops the last row of its run (DESIGN_NOTES 74)",
   [("          lo = nlo; hi = std::max(nlo, nhi); narrowed = true;\n", "          lo = nlo; hi = std::max(nlo, nhi); if( c0_range && hi > lo ){ --hi; } narrowed = true;\n")]),
  ("the tail prefilter rejects a row equal to the lower bound (DESIGN_NOTES 66f)",
   [("(b.lo && *cv < std::string_view(*b.lo))", "(b.lo && *cv <= std::string_view(*b.lo))")]),
]
ok_all = True
for what, edits in FAULTS:
  with tempfile.TemporaryDirectory() as d:
    shutil.copytree(os.path.join(root, "qtl"), os.path.join(d, "qtl")); shutil.copytree(os.path.join(root, "tools"), os.path.join(d, "tools")); shutil.copytree(os.path.join(root, "re_and"), os.path.join(d, "re_and"))
    os.makedirs(os.path.join(d, "build"))
    p = os.path.join(d, "qtl", "store.h"); s = open(p).read()
    for a, b in edits:
        if a not in s: sys.exit("seek_control: the text to mutate was not found in qtl/store.h (%s); update this script with the code" % what)
        s = s.replace(a, b)
    open(p, "w").write(s)
    inc = [] if not os.path.isdir("/opt/homebrew/include") else ["-isystem", "/opt/homebrew/include"]
    subprocess.run([cxx, "-std=c++20", "-O1", "-w"] + inc + ["-iquote", ".", "-o", "soak_mut", "tools/soak/soak.cpp"], cwd=d, check=True)
    r = subprocess.run(["./soak_mut", "--mixed", "1", "3", "100"], cwd=d, capture_output=True, text=True)
    out = [l for l in (r.stdout + r.stderr).splitlines() if l.startswith("soak:") or l.startswith("SOAK FAIL")]
    print("\n".join(out[:3]))
    if r.returncode == 1: print("soak: seek control OK: with " + what + ", the mixed soak fails, as it must")
    else: print("soak: SEEK CONTROL FAILED: the mixed soak did not fail with " + what); ok_all = False
sys.exit(0 if ok_all else 1)
