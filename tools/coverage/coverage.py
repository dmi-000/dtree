#!/usr/bin/env python3
"""Coverage of qtl/*.h by each test (DESIGN_NOTES 70): which code no test reaches (missed coverage) and which tests reach the same code (redundancy).
usage, from the repository root:   tools/coverage/coverage.py build|run|export|report [NAMES...]      (NAMES: manifest tests and `soak`, `soak_mixed`; default: all)
  build   instrumented binaries (clang -fprofile-instr-generate -fcoverage-mapping, -O0) into tools/coverage/out/bin/
  run     each binary with LLVM_PROFILE_FILE set, stdin from /dev/null (the way `make check` runs it); skipped if the profile exists (a long run is cached: delete it to redo)
  export  llvm-cov export -format=lcov per test, restricted to qtl/ and re_and/ (cached)
  report  tools/coverage/out/REPORT.md: per file the lines no test reaches; functions no test reaches; per test its unique functions; tests whose functions another test covers entirely
Needs llvm-cov and llvm-profdata (xcrun finds them on macOS). Counts are of a -O0 build; a line is `DA:` in the lcov export (executable code), a function is `FN:` (a template instantiation is one function per instantiation, grouped by file and line)."""
import os, re, subprocess, sys, collections, glob, shutil
ROOT = os.getcwd(); OUT = os.path.join(ROOT, "tools/coverage/out"); BIN = os.path.join(OUT, "bin"); PROF = os.path.join(OUT, "prof"); LCOV = os.path.join(OUT, "lcov")
CXX = os.environ.get("CXX", "clang++")
GROUPS = [("soak", "soak_mixed")]      # runs of one program that differ only in a flag: judged together when asking whether a test is redundant
INC = ["-isystem", "/opt/homebrew/include"] if os.path.isdir("/opt/homebrew/include") else []
FLAGS = ["-std=c++20", "-O0", "-g", "-w", "-fprofile-instr-generate", "-fcoverage-mapping"] + INC + ["-iquote", "."]
manifest = [l.split() for l in open("tests-manifest") if l.strip()]
# name -> (build command tail, run args, expected exit code)
JOBS = {}
for name, code in manifest:
    if name == "re_interval": JOBS[name] = (["re_and/re_interval_test.cpp"], [], int(code))
    else: JOBS[name] = (["-DTEST_H=\"qtl/%s.h\"" % name, "test.cpp"], [], int(code))
JOBS["soak"] = (["tools/soak/soak.cpp"], ["1", "20", "100"], 0)
JOBS["soak_mixed"] = (["tools/soak/soak.cpp"], ["--mixed", "1", "20", "100"], 0)
def tool(n): return subprocess.check_output(["xcrun", "--find", n], text=True).strip() if shutil.which("xcrun") else shutil.which(n)
def names(rest): return rest or list(JOBS)
def build(ns):
    os.makedirs(BIN, exist_ok=True)
    for n in ns:
        out = os.path.join(BIN, n)
        if os.path.exists(out): continue
        tail = JOBS[n][0]; cmd = [CXX] + FLAGS + [t.strip('"') if t.startswith('-DTEST_H') is False else t for t in tail] + ["-o", out]
        print("build", n, flush=True); subprocess.run(cmd, check=True)
def run(ns):
    os.makedirs(PROF, exist_ok=True); procs = []
    for n in ns:
        raw = os.path.join(PROF, n + ".profraw"); data = os.path.join(PROF, n + ".profdata")
        if os.path.exists(data): continue
        env = dict(os.environ, LLVM_PROFILE_FILE=raw, ASAN_OPTIONS="detect_leaks=0")
        cwd = ROOT
        if n.startswith("soak"):                      # the soak saves to build/soak_<seed>.tmp: one directory per job, or two soaks running together overwrite each other's files
            cwd = os.path.join(OUT, "cwd_" + n); os.makedirs(os.path.join(cwd, "build"), exist_ok=True)
        p = subprocess.Popen([os.path.join(BIN, n)] + JOBS[n][1], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env, cwd=cwd)
        procs.append((n, p, raw, data))
        if len(procs) >= int(os.environ.get("JOBS", "4")): fin(procs.pop(0))
    for x in procs: fin(x)
def fin(x):
    n, p, raw, data = x; rc = p.wait(); want = JOBS[n][2]
    print("run %-12s exit %d (expected %d)%s" % (n, rc, want, "" if rc == want else "   <-- UNEXPECTED"), flush=True)
    subprocess.run([tool("llvm-profdata"), "merge", "-sparse", raw, "-o", data], check=True)
def export(ns):
    os.makedirs(LCOV, exist_ok=True)
    for n in ns:
        o = os.path.join(LCOV, n + ".lcov")
        if os.path.exists(o): continue
        r = subprocess.run([tool("llvm-cov"), "export", "-format=lcov", "-instr-profile=" + os.path.join(PROF, n + ".profdata"), os.path.join(BIN, n), "-ignore-filename-regex=(boost|/Applications/|/opt/homebrew/|test\\.cpp|tools/|_test\\.cpp)"], capture_output=True, text=True, check=True)
        open(o, "w").write(r.stdout); print("export", n, flush=True)
NAMES = collections.defaultdict(set)       # (file, line) -> mangled names of the functions that start there
def parse(path):
    lines = collections.defaultdict(int); funcs = collections.defaultdict(int); fname = None; fnline = {}
    for l in open(path):
        l = l.strip()
        if l.startswith("SF:"): fname = os.path.relpath(l[3:], ROOT) if l[3:].startswith("/") else l[3:]
        elif l.startswith("DA:"): ln, c = l[3:].split(",")[:2]; lines[(fname, int(ln))] += int(c)
        elif l.startswith("FN:"): ln, nm = l[3:].split(",", 1); fnline[(fname, nm)] = int(ln); NAMES[(fname, int(ln))].add(nm)
        elif l.startswith("FNDA:"): c, nm = l[5:].split(",", 1); funcs[(fname, fnline.get((fname, nm), 0))] += int(c)
    return lines, funcs
def ranges(ls):
    out = []; ls = sorted(ls)
    for x in ls:
        if out and x <= out[-1][1] + 1: out[-1][1] = x
        else: out.append([x, x])
    return ", ".join(str(a) if a == b else "%d-%d" % (a, b) for a, b in out)
def report(ns):
    data = {n: parse(os.path.join(LCOV, n + ".lcov")) for n in ns if os.path.exists(os.path.join(LCOV, n + ".lcov"))}
    ns = list(data)
    alllines = set(); allfuncs = set()
    for n in ns: alllines |= set(data[n][0]); allfuncs |= set(data[n][1])
    cov_l = {k for k in alllines if any(data[n][0].get(k, 0) > 0 for n in ns)}
    cov_f = {k for k in allfuncs if any(data[n][1].get(k, 0) > 0 for n in ns)}
    out = ["# Coverage of qtl/ by the tests (generated by tools/coverage/coverage.py report)\n", "Tests included: " + ", ".join(ns) + ".\n",
           "Executable lines %d, reached by some test %d (%.1f%%); functions (per file and line) %d, reached %d (%.1f%%).\n" % (len(alllines), len(cov_l), 100.0 * len(cov_l) / max(1, len(alllines)), len(allfuncs), len(cov_f), 100.0 * len(cov_f) / max(1, len(allfuncs)))]
    byfile = collections.defaultdict(list)
    for k in alllines - cov_l: byfile[k[0]].append(k[1])
    out.append("\n## Lines no test reaches, per file (executable lines only)\n\n| file | executable | never reached | line ranges |\n|---|---|---|---|")
    tot = collections.Counter(k[0] for k in alllines)
    for f in sorted(byfile, key=lambda f: -len(byfile[f])): out.append("| %s | %d | %d | %s |" % (f, tot[f], len(byfile[f]), ranges(byfile[f])[:400]))
    out.append("\n## Functions no test reaches\n\nEach: file:line demangled name (one of the instantiations that start there).\n"); byf = collections.defaultdict(list)
    for k in allfuncs - cov_f: byf[k[0]].append(k[1])
    allnames = sorted({nm for k in allfuncs - cov_f for nm in NAMES.get(k, ())})
    dem = dict(zip(allnames, subprocess.run(["c++filt"], input="\n".join(allnames), capture_output=True, text=True).stdout.split("\n"))) if allnames else {}
    short = lambda nm: re.sub(r"\s+", " ", dem.get(nm, nm))[:110]
    for f in sorted(byf):
        out.append("\n**%s**: %d functions\n" % (f, len(byf[f])))
        for ln in sorted(byf[f]): out.append("- %d  %s" % (ln, short(sorted(NAMES.get((f, ln), {"?"}))[0])))
    out.append("\n## Per test: functions it reaches, functions only it reaches\n\n| test | functions reached | only this test reaches | lines reached | lines only this test reaches | lines only this test (and its twin) reaches |\n|---|---|---|---|---|---|")
    redundant = []
    for n in ns:
        fm = {k for k, c in data[n][1].items() if c > 0}; lm = {k for k, c in data[n][0].items() if c > 0}
        others_f = set().union(*[{k for k, c in data[m][1].items() if c > 0} for m in ns if m != n]) if len(ns) > 1 else set()
        others_l = set().union(*[{k for k, c in data[m][0].items() if c > 0} for m in ns if m != n]) if len(ns) > 1 else set()
        grp = next((g for g in GROUPS if n in g), (n,))
        others_gl = set().union(*[{k for k, c in data[m][0].items() if c > 0} for m in ns if m not in grp]) if len(ns) > len(grp) else set()
        out.append("| %s | %d | %d | %d | %d | %d |" % (n, len(fm), len(fm - others_f), len(lm), len(lm - others_l), len(lm - others_gl)))
        if not (lm - others_gl): redundant.append(n)
    out.append("\n## Tests (or twin groups: soak and soak_mixed) with no line that only they reach: their coverage is a subset of the others' union\n")
    out.append(", ".join(redundant) if redundant else "none")
    out.append("\n(Redundant in COVERAGE only: a test with no unique line can still catch faults the others miss, because it checks different values on the same lines. See DESIGN_NOTES 70 for the mutation check.)")
    open(os.path.join(OUT, "REPORT.md"), "w").write("\n".join(out) + "\n"); print("\n".join(out[:4]))
if __name__ == "__main__":
    if len(sys.argv) < 2: sys.exit(__doc__)
    step, rest = sys.argv[1], sys.argv[2:]; ns = names(rest)
    {"build": build, "run": run, "export": export, "report": report}[step](ns)
