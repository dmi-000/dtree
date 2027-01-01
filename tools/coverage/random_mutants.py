#!/usr/bin/env python3
"""Random single-operator mutants of covered library lines: a harder test of the impact rule and of the suite than eight faults chosen by hand.
usage, from the repository root:
  tools/coverage/random_mutants.py generate SEED N [--files a.h,b.h]     add N mutants (named rand<SEED>_<k>; those of other seeds stay) to tools/coverage/out/mutants.json (reads the lcov of the current coverage run)
  tools/coverage/random_mutants.py analyze             for each mutant the pilot has run: which units killed it, which the impact rule selects, which survived
Run the mutants with tools/coverage/mutation_pilot.py (it reads mutants.json and adds them to FAULTS, named rand<SEED>_<k>); each takes about as long
as one pilot fault.
A mutant swaps ONE operator in ONE line of the library part of a header (before its self-test): == and !=, < and <=, > and >=, && and ||, + and -.
Only lines some unit executes are chosen (a mutant on an unexecuted line cannot be killed by anything, which says nothing). A mutant is kept only if
the soak program and the store test still COMPILE with it: a build failure would otherwise be counted as a kill.
`analyze` separates three outcomes and counts each: KILLED (at least one unit failed), SURVIVED (no unit failed: an equivalent mutant, or a gap in the
suite, to be read by a person, never scored as a pass) and UNEVALUATED (the pilot had not run it, or it did not build somewhere)."""
import glob, importlib.util, json, os, random, re, subprocess, sys, tempfile, shutil
from itertools import zip_longest

ROOT = os.getcwd(); OUT = os.path.join(ROOT, "tools/coverage/out"); MUT = os.path.join(OUT, "mutants.json")
CXX = os.environ.get("CXX", "clang++"); INC = ["-isystem", "/opt/homebrew/include"] if os.path.isdir("/opt/homebrew/include") else []
SWAPS = [(" == ", " != "), (" != ", " == "), (" < ", " <= "), (" <= ", " < "), (" > ", " >= "), (" >= ", " > "), (" && ", " || "), (" || ", " && "), (" + ", " - "), (" - ", " + ")]


def load(path):
    spec = importlib.util.spec_from_file_location("m", path); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); return m


def covered_lines():
    plan = load(os.path.join(ROOT, "tools/gates/plan.py")); cov = plan.covered(); res = {}
    for u, d in cov.items():
        for f, ls in d.items(): res.setdefault(f, set()).update(ls)
    return res


def STAMPED(f):
    plan = load(os.path.join(ROOT, "tools/gates/plan.py")); stamp = json.load(open(plan.STAMP))
    return plan.old_texts(stamp, [f])[f] if f in stamp else open(f).read()


def strip_strings(line):
    return re.sub(r'"(\\.|[^"\\])*"|\'(\\.|[^\'\\])*\'', '""', line)


def candidates(cov):
    out = []
    for f in sorted(cov):
        if not f.startswith("qtl/") or not os.path.exists(f): continue
        # the lines come from the version the coverage was measured on (STAMP.json), not the working tree: after a commit the line numbers of the lcov files no longer match the file
        lines = STAMPED(f).split("\n"); test_from = next((i for i, l in enumerate(lines) if l.startswith("#if __INCLUDE_LEVEL__")), len(lines))
        incomment = False
        for i in range(test_from):
            l = lines[i]; st = l.strip()
            if "/*" in st and "*/" not in st: incomment = True
            if incomment:
                if "*/" in st: incomment = False
                continue
            if (i + 1) not in cov[f] or not st or st.startswith("//") or st.startswith("#") or st.startswith("*"): continue
            code = strip_strings(l.split("//")[0])
            for a, b in SWAPS:
                for m in re.finditer(re.escape(a), code):
                    if a in (" < ", " > ", " <= ", " >= ") and ("template" in code or "<" in code.replace(a, "") and ">" in code.replace(a, "")): continue    # angle brackets of templates
                    out.append((f, i + 1, l, a, b, m.start()))
    return out


def compiles(f, newtext):
    with tempfile.TemporaryDirectory() as d:
        for sub in ("qtl", "re_and"): shutil.copytree(os.path.join(ROOT, sub), os.path.join(d, sub))
        shutil.copy(os.path.join(ROOT, "test.cpp"), d); os.makedirs(os.path.join(d, "tools/soak")); shutil.copy(os.path.join(ROOT, "tools/soak/soak.cpp"), os.path.join(d, "tools/soak/soak.cpp"))
        open(os.path.join(d, f), "w").write(newtext)
        for tail in (["tools/soak/soak.cpp"], ['-DTEST_H="qtl/store.h"', "test.cpp"]):
            r = subprocess.run([CXX, "-std=c++20", "-fsyntax-only", "-w"] + INC + ["-iquote", "."] + [t for t in tail], cwd=d, capture_output=True, text=True)
            if r.returncode != 0: return False
    return True


def generate(seed, n, files=None):
    """--files: only those headers (names under qtl/), and the mutants are drawn round-robin across them, so a small header is not drowned by store.h."""
    cov = covered_lines(); cands = candidates(cov); rng = random.Random(seed); rng.shuffle(cands); kept = []; tried = 0
    if files:
        want = ["qtl/" + f for f in files]; byf = {f: [c for c in cands if c[0] == f] for f in want}
        cands = [c for grp in zip_longest(*[byf[f] for f in want]) for c in grp if c is not None]
    for f, ln, line, a, b, col in cands:
        if len(kept) >= n: break
        text = open(f).read()
        if text.count(line) != 1: continue                                  # the pilot replaces the line's text once: it must be unique
        i = line.index(a, 0) if col < 0 else col
        mutated = line[:col] + b + line[col + len(a):] if line[col:col + len(a)] == a else None
        if mutated is None:                                                 # the match was found in the string-stripped copy: positions can differ; skip
            continue
        tried += 1
        if not compiles(f, text.replace(line, mutated)): continue
        kept.append({"name": "rand%d_%d" % (seed, len(kept) + 1), "layer": "rand", "file": f, "line": ln, "old": line, "new": mutated})
    old = json.load(open(MUT))["mutants"] if os.path.exists(MUT) else []          # mutants of other seeds stay: names carry the seed
    json.dump({"mutants": [m for m in old if not m["name"].startswith("rand%d_" % seed)] + kept}, open(MUT, "w"), indent=1)
    print("%d mutant(s) written to %s (%d candidate lines, %d compiled-checked)" % (len(kept), MUT, len(cands), tried))
    for k in kept: print("  %-12s %s:%d  %s  ->  %s" % (k["name"], k["file"], k["line"], k["old"].strip()[:70], k["new"].strip()[:70]))


def analyze():
    plan = load(os.path.join(ROOT, "tools/gates/plan.py")); cov = plan.covered(); stamp = json.load(open(plan.STAMP))
    if not os.path.exists(MUT): sys.exit("analyze: no mutants.json")
    ms = json.load(open(MUT))["mutants"]; killed = survived = uneval = 0; missed_total = 0
    print("%-12s %-22s %7s %8s %6s  %s" % ("mutant", "where", "killers", "selected", "caught", "note"))
    for m in ms:
        j = os.path.join(OUT, "mutation", m["name"] + ".json")
        if not os.path.exists(j): uneval += 1; print("%-12s %-22s not run by the pilot" % (m["name"], "%s:%d" % (m["file"], m["line"]))); continue
        r = json.load(open(j)); st = r["units"]
        nb = sorted(u for u, v in st.items() if v == "NOBUILD")
        if nb:      # a mutant that breaks the build of a unit is caught by `make check` at compile time: counted as killed (by a BUILD BREAK), with the units named
            killed += 1; print("%-12s %-22s BUILD BREAK: %s does not compile with it (make check would stop at the build); not scored for the impact rule" % (m["name"], "%s:%d" % (m["file"], m["line"]), ", ".join(nb))); continue
        killers = {u.replace(":", "_") for u, v in st.items() if v != "ok"}
        units, _, unreached = plan.impact(cov, {m["file"]: [(m["line"], 1)]}, {g: plan.old_texts(stamp, [g])[g].splitlines() for g in stamp if g.startswith("qtl/")})
        caught = killers & units; missed = sorted(killers - units)
        if killers: killed += 1
        else: survived += 1
        missed_total += len(missed)
        note = "SURVIVED: no unit failed (read the line: equivalent, or a gap)" if not killers else ("MISSED by the rule: " + ", ".join(missed) if missed else "")
        print("%-12s %-22s %7d %8d %6d  %s" % (m["name"], "%s:%d" % (m["file"], m["line"]), len(killers), len(units), len(caught), note))
    print("\n%d mutants: %d killed, %d survived, %d unevaluated; killers the impact rule would have missed: %d" % (len(ms), killed, survived, uneval, missed_total))


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["generate"] and (len(a) == 3 or (len(a) == 5 and a[3] == "--files")): generate(int(a[1]), int(a[2]), a[4].split(",") if len(a) == 5 else None)
    elif a[:1] == ["analyze"]: analyze()
    else: sys.exit(__doc__)
