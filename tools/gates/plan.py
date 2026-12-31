#!/usr/bin/env python3
"""Which tests does a change need? (TEST_SUITE_DESIGN.md 4.2 and 4.3, step 4 of the build order.) A DRY RUN: it prints a plan and changes no gate.

usage, from the repository root:
  tools/gates/plan.py                    the units the working tree's change needs, against the version the coverage was measured on
  tools/gates/plan.py --sporadic RUN     also the sporadic draw for run id RUN (any string; the same id always draws the same units)
  tools/gates/plan.py --validate         check the rule against the planted faults of tools/coverage/mutation_pilot.py (needs its results)

The rule (impact tier): a unit is needed when it EXECUTES a line the change touches. The per-unit executed lines are the lcov files that
tools/coverage/coverage.py wrote; the version they were measured on is named by tools/coverage/out/STAMP.json (a git blob per source file), so the
change is the diff of that blob against the working tree, in the coordinates of the old file (the lines the coverage speaks of):
  - a changed or deleted line: the units that executed it;
  - lines only inserted after line a: the units that executed line a or a+1 (the insertion point's neighbours);
  - a changed line no unit executes and that no instrumented line carries (a declaration, a default value, a constant): the units that executed
    any line naming an identifier on it (identifiers with an underscore, 6 or more characters);
  - a changed line that is executable but that no unit reaches: reported as UNREACHED, and the plan then asks for the floor of every manifest test;
  - a change outside qtl/ and re_and/ follows the table POLICY below.
Always run (the floor, 4.1): the manifest tests other than store. Sporadic (4.3): every other unit u is drawn with probability 1/n_u by a hash of
(u, RUN); n_u is POLICY['n'] by default and 1 (always) for a unit the pilot found to be the only one that catches a planted fault.
Limits, stated: coverage tells which lines a unit executes, not which it would notice (the planted-fault pilot is the check, --validate); a change
that is only to which lines run in a caller is found through the caller's own lines; the table is read from -O0 runs of the current build only."""
import glob, hashlib, importlib.util, json, os, re, subprocess, sys

ROOT = os.getcwd(); OUT = os.path.join(ROOT, "tools/coverage/out"); LCOV = os.path.join(OUT, "lcov"); STAMP = os.path.join(OUT, "STAMP.json")
POLICY = {
    "n": 4,                                                    # a unit that is neither impacted nor pinned runs in about 1 of n gates
    "all": ["makefile", "tests-manifest", "test.cpp", "tools/gates/"],      # a change here can alter every unit
    "soak": ["tools/soak/"],                                  # the soak units and the checks that use them
    "counters": ["tools/bench/counters", "tools/bench/mixed.cpp"],
    "none": [".md", ".gitignore", "tools/fuzz/", "tools/coverage/coverage.py", "tools/coverage/classify.py", "tools/coverage/mutation_pilot.py", "tools/bench/ab.py", "tools/bench/BASELINE.md"],
}


def sh(*a):
    return subprocess.run(a, capture_output=True, text=True, cwd=ROOT)


def covered():
    """{unit: {file: set(lines executed)}} from the lcov files; file names are repo-relative."""
    res = {}
    for f in sorted(glob.glob(os.path.join(LCOV, "*.lcov"))):
        unit = os.path.basename(f)[:-5]; cur = None; d = {}
        for l in open(f):
            if l.startswith("SF:"):
                p = os.path.relpath(l[3:].strip(), ROOT); cur = d.setdefault(p, set()) if (p.startswith("qtl/") or p.startswith("re_and/")) else None
            elif l.startswith("DA:") and cur is not None:
                n, c = l[3:].split(",")[:2]
                if int(c) > 0: cur.add(int(n))
        res[unit] = d
    return res


def instrumented(path_lines):
    """Lines of each file that carry any executable code in some unit's export (DA with any count, including 0)."""
    res = {}
    for f in sorted(glob.glob(os.path.join(LCOV, "*.lcov"))):
        cur = None
        for l in open(f):
            if l.startswith("SF:"):
                p = os.path.relpath(l[3:].strip(), ROOT); cur = res.setdefault(p, set()) if p in path_lines else None
            elif l.startswith("DA:") and cur is not None: cur.add(int(l[3:].split(",")[0]))
    return res


def hunks(old_text, new_text):
    """[(old_start, old_count)] of a zero-context diff of two texts, in the coordinates of the old text."""
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        a, b = os.path.join(d, "a"), os.path.join(d, "b"); open(a, "w").write(old_text); open(b, "w").write(new_text)
        r = subprocess.run(["git", "diff", "--no-index", "-U0", "--no-color", a, b], capture_output=True, text=True)
    out = []
    for l in r.stdout.splitlines():
        m = re.match(r"@@ -(\d+)(?:,(\d+))? \+\d+(?:,\d+)? @@", l)
        if m: out.append((int(m.group(1)), int(m.group(2)) if m.group(2) is not None else 1))
    return out


def impact(cov, changes, texts):
    """changes: {file: [(old_start, old_count)]}, texts: {file: old file's lines (list of str)} -> (set of units, [reasons], [unreached lines])."""
    inst = instrumented(set(changes)); units = set(); reasons = []; unreached = []
    for f, hs in changes.items():
        src = texts[f]
        for a, n in hs:
            lines = set(range(a, a + n)) if n > 0 else {a, a + 1}
            hit = {u for u, d in cov.items() if d.get(f, set()) & lines}
            if hit: units |= hit; reasons.append("%s:%d-%d executed by %d unit(s)" % (f, min(lines), max(lines), len(hit))); continue
            if any(x in inst.get(f, set()) for x in lines):
                unreached.append("%s:%d-%d" % (f, min(lines), max(lines))); continue
            # no instrumented line there: a declaration, a default, a constant -> the units that execute a line naming an identifier on it
            ids = set()
            for x in lines:
                if 1 <= x <= len(src): ids |= {t for t in re.findall(r"[A-Za-z_][A-Za-z_0-9]*", src[x - 1]) if "_" in t and len(t) >= 6}
            sym = set()
            for g, gl in texts.items():
                for i, line in enumerate(gl, 1):
                    if any(re.search(r"\b%s\b" % re.escape(t), line) for t in ids): sym |= {u for u, d in cov.items() if i in d.get(g, set())}
            if sym: units |= sym; reasons.append("%s:%d-%d is a declaration naming %s: %d unit(s) execute code naming it" % (f, min(lines), max(lines), ", ".join(sorted(ids)) or "-", len(sym)))
            else: reasons.append("%s:%d-%d has no executable line and no identifier to follow (comment or blank?)" % (f, min(lines), max(lines)))
    return units, reasons, unreached


def old_texts(stamp, files):
    out = {}
    for f in files:
        b = stamp.get(f)
        r = sh("git", "cat-file", "-p", b) if b else None
        out[f] = r.stdout if r is not None and r.returncode == 0 else ""
    return out


def manifest_units():
    return [l.split()[0] for l in open(os.path.join(ROOT, "tests-manifest")) if l.strip()]


def pinned():
    """Units that were the ONLY unit to catch some planted fault (tools/coverage/out/mutation/*.json): never demoted to the sporadic draw."""
    res = set()
    for f in glob.glob(os.path.join(OUT, "mutation", "*.json")):
        k = [u.replace(":", "_") for u, st in json.load(open(f))["units"].items() if st != "ok"]
        if len(k) == 1: res.add(k[0])
    return res


def draw(unit, run, n):
    return int(hashlib.sha1((unit + "/" + run).encode()).hexdigest(), 16) % n == 0


def plan(args):
    cov = covered()
    if not cov: sys.exit("plan: no lcov files in %s: run tools/coverage/coverage.py build run export first" % LCOV)
    if not os.path.exists(STAMP): sys.exit("plan: %s is missing: the coverage must be (re)made with the current coverage.py" % STAMP)
    stamp = json.load(open(STAMP)); changed_files = []
    for f, b in stamp.items():
        if not os.path.exists(f) or sh("git", "hash-object", f).stdout.strip() != b: changed_files.append(f)
    for f in glob.glob("qtl/*.h") + glob.glob("re_and/*.h"):
        if f not in stamp: changed_files.append(f)                       # a new header
    # files outside the stamped sources: from git, against HEAD and the index and the working tree
    extra = [l[3:] for l in sh("git", "status", "--porcelain", "--untracked-files=no").stdout.splitlines() if l[3:] not in stamp]
    code = [f for f in changed_files if f.startswith("qtl/") or f.startswith("re_and/")]
    olds = old_texts(stamp, code); changes = {}; texts = {}
    for f in code:
        new = open(f).read() if os.path.exists(f) else ""
        hs = hunks(olds[f], new)
        if hs: changes[f] = hs
        texts[f] = olds[f].splitlines()
    for f in glob.glob("qtl/*.h") + glob.glob("re_and/*.h"):                # identifiers are followed across every header, at the stamped version
        if f not in texts: texts[f] = old_texts(stamp, [f])[f].splitlines() if f in stamp else []
    units, reasons, unreached = impact(cov, changes, texts) if changes else (set(), [], [])
    allu = sorted(cov)
    # A unit that exists now but has no coverage data (a new store section, a new test) cannot be selected by the lines it executed, so it ALWAYS runs: new tests are exactly what a gate must run.
    spec = importlib.util.spec_from_file_location("cov_units", os.path.join(ROOT, "tools/coverage/coverage.py")); cm = importlib.util.module_from_spec(spec); spec.loader.exec_module(cm)
    new_units = sorted({n.replace(":", "_") for n in cm.JOBS} | {"soak_mixed_144"}) ; new_units = [u for u in new_units if u not in cov]
    floor = [u for u in manifest_units() if u != "store"]
    if new_units: units |= set(new_units); reasons.append("%d unit(s) with no coverage data, always run: %s" % (len(new_units), ", ".join(new_units[:8]) + (" ..." if len(new_units) > 8 else "")))
    floor += [u + "_corpus" for u in list(floor) if u + "_corpus" in cov]          # a stdin-driven test does nothing under /dev/null: its corpus run is the test
    other = sorted(set(changed_files) - set(code)) + extra
    def under(f, keys): return any(f == k or f.startswith(k) or (k.startswith(".") and f.endswith(k)) for k in keys)
    flag_all = flag_soak = flag_counters = False
    for f in other:
        if under(f, POLICY["none"]): continue
        if under(f, POLICY["all"]): flag_all = True; reasons.append("%s changed: it can alter every unit" % f)
        elif under(f, POLICY["soak"]): flag_soak = True; reasons.append("%s changed: the soak units" % f)
        elif under(f, POLICY["counters"]): flag_counters = True; reasons.append("%s changed: the counter gate" % f)
        else: flag_all = True; reasons.append("%s changed and matches no policy row: treated as touching every unit" % f)
    if flag_soak: units |= {u for u in allu if u.startswith("soak")}
    if unreached: flag_all = True
    pin = pinned(); sporadic = []
    if args.get("sporadic"):
        for u in allu:
            if u in units or u in floor: continue
            n = 1 if u in pin else POLICY["n"]
            if draw(u, args["sporadic"], n): sporadic.append(u + (" (pinned: the only unit catching a planted fault)" if u in pin else ""))
    if args.get("json"):
        run = sorted(set(allu) | set(new_units)) if flag_all else sorted(set(floor) | units)
        print(json.dumps({"all": bool(flag_all), "units": run, "impact": sorted(units), "floor": floor, "reasons": reasons, "unreached": unreached, "counters": bool(flag_counters)})); return units, flag_all
    print("plan: %d changed source file(s) against the coverage's own version (%d line group(s))" % (len(changed_files) + len(extra), sum(len(v) for v in changes.values())))
    for r in reasons: print("  - " + r)
    if unreached: print("  - UNREACHED by every unit: " + ", ".join(unreached) + "  -> run everything (no unit can be shown to need less)")
    if flag_all: print("\nRUN: every unit (%d)" % len(allu))
    else:
        run = sorted(set(floor) | units)
        print("\nRUN (impact %d unit(s)%s, floor %d manifest test(s)):" % (len(units), "" if units else ": none", len(floor)))
        for u in run: print("  " + u + ("   [impact]" if u in units else "   [floor]"))
        if flag_counters: print("  make counters   [counter gate]")
        if sporadic: print("SPORADIC draw for run %r:" % args["sporadic"]); [print("  " + u) for u in sporadic]
    return units, flag_all


def validate():
    """For each planted fault: the units the rule selects for its changed line, against the units that actually killed it (the pilot's JSON)."""
    spec = importlib.util.spec_from_file_location("pilot", os.path.join(ROOT, "tools/coverage/mutation_pilot.py"))
    pilot = importlib.util.module_from_spec(spec); spec.loader.exec_module(pilot)
    cov = covered(); stamp = json.load(open(STAMP)); worst = 0
    print("%-26s %6s %8s %8s %s" % ("fault", "killers", "selected", "caught", "killers the rule would NOT have selected"))
    for name, (layer, f, old, new) in pilot.FAULTS.items():
        j = os.path.join(OUT, "mutation", name + ".json")
        if not os.path.exists(j): print("%-26s no pilot result" % name); continue
        killers = {u.replace(":", "_") for u, st in json.load(open(j))["units"].items() if st != "ok"}
        text = old_texts(stamp, [f])[f]; i = text.find(old)
        if i < 0: print("%-26s the fault's text is not in the stamped %s" % (name, f)); continue
        first = text.count("\n", 0, i) + 1; n = old.count("\n") + (0 if old.endswith("\n") else 1)
        units, reasons, unreached = impact(cov, {f: [(first, n)]}, {f: text.splitlines(), **{g: old_texts(stamp, [g])[g].splitlines() for g in stamp if g.startswith("qtl/") and g != f}})
        sel = set(units); caught = killers & sel; missed = sorted(killers - sel)
        if unreached: missed = ["(change is UNREACHED: the rule would run everything)"] + ([] if True else missed)
        worst = max(worst, len(killers - sel))
        print("%-26s %6d %8d %8d %s" % (name, len(killers), len(sel), len(caught), ", ".join(missed) if missed else "-"))
    return worst


if __name__ == "__main__":
    a = sys.argv[1:]
    if "--validate" in a: sys.exit(1 if validate() else 0)
    args = {"json": "--json" in a}
    if "--sporadic" in a: args["sporadic"] = a[a.index("--sporadic") + 1]
    plan(args)
