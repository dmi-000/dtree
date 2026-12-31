#!/usr/bin/env python3
"""Control for tools/fuzz/explore.py: can it find a crash the fixed corpus cannot? usage, from the repository root:  tools/fuzz/explore_control.py NAME [--runs N]
A clean explorer run proves nothing unless the explorer is shown able to find something. This plants a crash (std::abort) on a line of qtl/NAME.h that
  - the explorer's inputs execute (measured with the coverage build tools/coverage/out/bin/NAME, 300 inputs, seed 1), and
  - the fixed corpus does not (tools/coverage/out/lcov/NAME_corpus.lcov),
builds the sanitizer test with it in a scratch copy, then requires: the corpus alone PASSES on the planted build (the crash is invisible to it) and
the explorer FINDS the crash. Needs the coverage run (coverage.py build run export). Exit 0 control holds, 1 it does not, 2 could not set up.
The planted line is the first candidate that still compiles, in a deterministic order, so the control is repeatable."""
import glob, os, re, shutil, subprocess, sys, tempfile

ROOT = os.getcwd(); OUT = os.path.join(ROOT, "tools/coverage/out")
INC = ["-isystem", "/opt/homebrew/include"] if os.path.isdir("/opt/homebrew/include") else []
CXX = os.environ.get("CXX", "clang++")


def lines_of(lcov, header):
    cur = False; s = set()
    for l in open(lcov):
        if l.startswith("SF:"): cur = os.path.relpath(l[3:].strip(), ROOT) == header
        elif cur and l.startswith("DA:"):
            n, c = l[3:].split(",")[:2]
            if int(c) > 0: s.add(int(n))
    return s


def xcrun(*a): return subprocess.run(["xcrun"] + list(a), capture_output=True, text=True)


def main():
    a = sys.argv[1:]
    if not a: sys.exit(__doc__)
    name = a[0]; runs = int(a[a.index("--runs") + 1]) if "--runs" in a else 300; header = "qtl/%s.h" % name
    cbin = os.path.join(OUT, "bin", name); corpus_lcov = os.path.join(OUT, "lcov", name + "_corpus.lcov")
    if not os.path.exists(cbin) or not os.path.exists(corpus_lcov): print("control: run tools/coverage/coverage.py build run export first"); sys.exit(2)
    with tempfile.TemporaryDirectory() as d:
        # 1. lines the explorer reaches
        env = dict(os.environ, LLVM_PROFILE_FILE=os.path.join(d, "ex_%p.profraw"))
        subprocess.run([sys.executable, os.path.join(ROOT, "tools/fuzz/explore.py"), name, "--bin", cbin, "--runs", str(runs), "--keep", os.path.join(d, "f")], env=env, capture_output=True, cwd=ROOT)
        raws = glob.glob(os.path.join(d, "ex_*.profraw"))
        if not raws: print("control: the explorer produced no profile"); sys.exit(2)
        pd = os.path.join(d, "ex.profdata"); xcrun("llvm-profdata", "merge", "-sparse", *raws, "-o", pd)
        lc = os.path.join(d, "ex.lcov"); open(lc, "w").write(xcrun("llvm-cov", "export", "-format=lcov", "-instr-profile=" + pd, cbin).stdout)
        extra = sorted(lines_of(lc, header) - lines_of(corpus_lcov, header))
        src = open(header).read().split("\n"); test_from = next((i for i, l in enumerate(src) if l.startswith("#if __INCLUDE_LEVEL__")), len(src))
        cands = [n for n in extra if n <= test_from and re.match(r"\s*[A-Za-z_:][\w:<>,\s\*&\.\->\[\]\(\)]*;\s*$", src[n - 1]) and not re.match(r"\s*(return|break|continue|goto|throw|case|else|using|typedef|static_assert)\b", src[n - 1])]
        print("control %s: the explorer reaches %d line(s) of %s that the corpus does not (%d usable as a plant)" % (name, len(extra), header, len(cands)))
        for ln in cands[:12]:
            w = os.path.join(d, "w"); shutil.rmtree(w, ignore_errors=True); os.makedirs(w)
            for sub in ("qtl", "re_and"): shutil.copytree(os.path.join(ROOT, sub), os.path.join(w, sub))
            shutil.copy(os.path.join(ROOT, "test.cpp"), w)
            lines = open(os.path.join(w, header)).read().split("\n"); orig = lines[ln - 1]
            lines[ln - 1] = re.match(r"\s*", orig).group(0) + "{ std::abort(); } " + orig.strip()
            open(os.path.join(w, header), "w").write("\n".join(lines))
            exe = os.path.join(w, name + ".san.test.out")
            r = subprocess.run([CXX, "-std=c++20", "-w", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"] + INC + ["-iquote", ".", "-DTEST_H=\"%s\"" % header, "test.cpp", "-o", exe], cwd=w, capture_output=True, text=True)
            if r.returncode != 0: continue
            print("  planted an abort before line %d of %s: %s" % (ln, header, orig.strip()[:90]))
            # 2. the corpus alone must pass
            cdir = os.path.join(ROOT, "fuzz", name + ".in"); data = b"".join(open(os.path.join(cdir, f), "rb").read() for f in sorted(os.listdir(cdir))) if os.path.isdir(cdir) else b""
            exp = [int(l.split()[1]) for l in open(os.path.join(ROOT, "tests-manifest")) if l.split()[:1] == [name]][0]
            rc = subprocess.run([exe], input=data, capture_output=True, cwd=ROOT, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0")).returncode
            print("  the fixed corpus alone: exit %d (expected %d): %s" % (rc, exp, "passes, the plant is invisible to it" if rc == exp else "FAILS: the plant is visible to the corpus, so this control proves nothing"))
            if rc != exp: sys.exit(1)
            # 3. the explorer must find it
            e = subprocess.run([sys.executable, os.path.join(ROOT, "tools/fuzz/explore.py"), name, "--bin", exe, "--runs", str(runs), "--keep", os.path.join(d, "g")], capture_output=True, text=True, cwd=ROOT)
            print("  " + "\n  ".join(e.stdout.strip().splitlines()[:4]))
            if e.returncode == 1: print("control holds: the explorer finds a crash the corpus cannot"); sys.exit(0)
            print("control FAILS: the explorer did not find the planted crash in %d inputs" % runs); sys.exit(1)
        print("control: no plantable line compiled"); sys.exit(2)


if __name__ == "__main__":
    main()
