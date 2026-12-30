#!/usr/bin/env python3
"""Control for the leaf seek (DESIGN_NOTES 66d): plants a fault in a TEMPORARY copy of qtl/ and requires that the mixed soak fails on it.

The fault: the seek narrows on column 1 even when column 0 is not a point (so `(c0=7 and c1=40) or (c0=8 and c1=41)` skips rows it must return). A soak whose lookups never reach the seek,
or whose model does not check them, would pass on the faulty copy and this script would say so. Usage (from the repository root): tools/soak/seek_control.py [CXX]
Exit 0: the soak caught the fault, as it must. Exit 1: it did not (the soak cannot see this kind of fault).
"""
import os, shutil, subprocess, sys, tempfile
cxx = sys.argv[1] if len(sys.argv) > 1 else "c++"
root = os.getcwd()
with tempfile.TemporaryDirectory() as d:
    shutil.copytree(os.path.join(root, "qtl"), os.path.join(d, "qtl")); shutil.copytree(os.path.join(root, "tools"), os.path.join(d, "tools")); shutil.copytree(os.path.join(root, "re_and"), os.path.join(d, "re_and"))
    os.makedirs(os.path.join(d, "build"))
    p = os.path.join(d, "qtl", "store.h"); s = open(p).read()
    a = "          if( c == 0 && !point ){ break; }\n"
    b = "          if( !point ){ break; }\n        }\n        // A run that matches"
    if a not in s or b not in s: sys.exit("seek_control: the lines to mutate were not found in qtl/store.h; update this script with the code")
    s = s.replace(a, "").replace(b, "          if( !point && c > 0 ){ break; }\n        }\n        // A run that matches")
    open(p, "w").write(s)
    inc = [] if not os.path.isdir("/opt/homebrew/include") else ["-isystem", "/opt/homebrew/include"]
    subprocess.run([cxx, "-std=c++20", "-O1", "-w"] + inc + ["-iquote", ".", "-o", "soak_mut", "tools/soak/soak.cpp"], cwd=d, check=True)
    r = subprocess.run(["./soak_mut", "--mixed", "1", "3", "100"], cwd=d, capture_output=True, text=True)
    out = [l for l in (r.stdout + r.stderr).splitlines() if l.startswith("soak:") or l.startswith("SOAK FAIL")]
    print("\n".join(out[:3]))
    if r.returncode == 1: print("soak: seek control OK: with the seek narrowing on column 1 past a range on column 0, the mixed soak fails, as it must"); sys.exit(0)
    print("soak: SEEK CONTROL FAILED: the mixed soak did not fail on the planted fault"); sys.exit(1)
