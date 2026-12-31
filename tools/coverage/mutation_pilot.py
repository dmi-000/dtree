#!/usr/bin/env python3
"""Planted-fault pilot (DESIGN_NOTES 70): which test units notice which fault? usage, from the repository root: tools/coverage/mutation_pilot.py [FAULT_NAMES...]
Each fault is a one-line text replacement planted in a TEMPORARY copy of qtl/; the manifest tests (except store), the soak (plain and mixed, 3 seeds of 100 rounds) and every store SECTION run alone (DTREE_SECTIONS)
are built at -O1 and run; a unit that exits with a code other than its expected one, or does not finish in the time allowed, KILLS the fault. Results are cached per fault in tools/coverage/out/mutation/<fault>.json
(delete a file to redo it); the matrix is written to tools/coverage/out/MUTATION.md. A fault no unit kills is reported as SURVIVED: either a gap in the suite or a fault with no observable effect (an equivalent mutant: say which)."""
import os, sys, json, shutil, subprocess, tempfile, importlib.util, concurrent.futures as cf, time
ROOT = os.getcwd(); OUT = os.path.join(ROOT, "tools/coverage/out/mutation"); os.makedirs(OUT, exist_ok=True)
spec = importlib.util.spec_from_file_location("cov", os.path.join(ROOT, "tools/coverage/coverage.py")); cov = importlib.util.module_from_spec(spec); spec.loader.exec_module(cov)
CXX = os.environ.get("CXX", "clang++"); INC = ["-isystem", "/opt/homebrew/include"] if os.path.isdir("/opt/homebrew/include") else []
FAULTS = {   # name: (layer, file, old text, new text)
 "string_complement":   ("string",   "qtl/string.h",   "(char)(0x100-c)", "(char)(0xff-c)"),
 "plain_number_wrong":  ("number",   "qtl/number.h",   "return std::string(std::string_view(again.raw()._this))==raw;", "return std::string(std::string_view(again.raw()._this))!=raw;"),
 "interval_guard_off":  ("interval", "qtl/interval.h", "inline bool use_canonical_range_guard=true;", "inline bool use_canonical_range_guard=false;"),
 "merge_order_reversed":("block",    "qtl/block.h",    "return framed_bytes(a) < framed_bytes(b); };\n    std::sort(tail.begin()", "return framed_bytes(a) > framed_bytes(b); };\n    std::sort(tail.begin()"),
 "bound_upper_off":     ("block",    "qtl/block.h",    "(upper ? *cv <= key : *cv < key)", "(upper ? *cv < key : *cv < key)"),
 "affine_hint_flip":    ("tree",     "qtl/tree.h",     "const bool flip = a<0;", "const bool flip = a>0;"),
 "tail_prefilter_off":  ("store",    "qtl/store.h",    "(b.lo && *cv < std::string_view(*b.lo))", "(b.lo && *cv <= std::string_view(*b.lo))"),
 "seek_narrows_past_range": ("store", "qtl/store.h",   "          if( c == 0 && !point ){ break; }\n", ""),
}
_MUT = os.path.join(ROOT, "tools/coverage/out/mutants.json")
if os.path.exists(_MUT):       # random mutants (tools/coverage/random_mutants.py generate): run and reported like the planted faults
    for _m in json.load(open(_MUT))["mutants"]: FAULTS[_m["name"]] = (_m["layer"], _m["file"], _m["old"], _m["new"])
def units():
    us = []
    for n, j in cov.JOBS.items():
        if n.startswith("soak"): continue
        us.append((n, j[0], [], j[2], j[3], dict(j[4])))
    us.append(("soak", ["tools/soak/soak.cpp"], ["1", "3", "100"], 0, "soak", {})); us.append(("soak_mixed", ["tools/soak/soak.cpp"], ["--mixed", "1", "3", "100"], 0, "soak", {}))
    us.append(("soak_mixed_144", ["tools/soak/soak.cpp"], ["--mixed", "144", "1", "100"], 0, "soak", {}))     # the pinned control seed of the guard of range arithmetic: the only seed known to see that fault
    return us
def run_fault(name, only=None, build_only=False, cxx=None):
    layer, f, old, new = FAULTS[name] if name else ("none", None, None, None)      # name None: no fault, the units of `only` run on a copy of the working tree (tools/gates/run.py)
    res = {"fault": name, "layer": layer, "file": f, "units": {}, "built": {}}
    with tempfile.TemporaryDirectory() as d:
        for sub in ("qtl", "re_and", "tools"): shutil.copytree(os.path.join(ROOT, sub), os.path.join(d, sub), ignore=shutil.ignore_patterns("out"))
        for fn in ("test.cpp", "tests-manifest"): shutil.copy(os.path.join(ROOT, fn), d)
        if f:
            p = os.path.join(d, f); s = open(p).read()
            if s.count(old) != 1: sys.exit("%s: the text to mutate occurs %d times in %s" % (name, s.count(old), f))
            open(p, "w").write(s.replace(old, new))
        bins = {}; us = [u for u in units() if only is None or u[0] in only]
        for n, tail, args, code, bn, env in us: bins[bn] = tail
        def build(bn):
            cmd = [cxx or CXX, "-std=c++20", "-O1", "-w"] + INC + ["-iquote", "."] + bins[bn] + ["-o", os.path.join(d, "bin_" + bn.replace(":", "_"))]
            r = subprocess.run(cmd, cwd=d, capture_output=True, text=True); return bn, r.returncode
        with cf.ThreadPoolExecutor(int(os.environ.get("JOBS", "4"))) as ex:
            for bn, rc in ex.map(build, list(bins)): res["built"][bn] = rc == 0
        if build_only:                                                       # compile every needed binary and stop: "this code compiles with that compiler"
            for n, *_ in us: res["units"][n] = "ok" if res["built"].get(next(u[4] for u in us if u[0] == n)) else "NOBUILD"
            return res
        def run1(u):
            n, tail, args, code, bn, env = u
            if not res["built"].get(bn): return n, "NOBUILD"
            wd = os.path.join(d, "cwd_" + n.replace(":", "_")); os.makedirs(os.path.join(wd, "build"), exist_ok=True)
            t0 = time.time()
            sin, env2 = cov.stdin_for(dict(os.environ, ASAN_OPTIONS="detect_leaks=0", **env), n.replace(":", "_") + "_pilot")
            try: r = subprocess.run([os.path.join(d, "bin_" + bn)] + args, cwd=wd if n.startswith("soak") else d, env=env2, stdin=sin, capture_output=True, timeout=int(os.environ.get("TIMEOUT", "900")))
            except subprocess.TimeoutExpired: return n, "TIMEOUT"
            return n, ("ok" if r.returncode == code else "KILLED(exit %d)" % r.returncode)
        with cf.ThreadPoolExecutor(int(os.environ.get("JOBS", "4"))) as ex:
            for n, st in ex.map(run1, us): res["units"][n] = st
    return res
def main():
    if sys.argv[1:2] == ["--supplement"]:            # add a unit that did not exist when a fault was run: --supplement UNIT [FAULT...]
        unit = sys.argv[2]; names = sys.argv[3:] or list(FAULTS)
        for name in names:
            o = os.path.join(OUT, name + ".json")
            if not os.path.exists(o): continue
            res = json.load(open(o))
            if unit in res["units"]: continue
            print("supplement", name, unit, flush=True); add = run_fault(name, only={unit}); res["units"].update(add["units"]); json.dump(res, open(o, "w"), indent=1)
        report(); return
    names = sys.argv[1:] or list(FAULTS)
    for name in names:
        o = os.path.join(OUT, name + ".json")
        if os.path.exists(o): continue
        print("fault", name, flush=True); res = run_fault(name); json.dump(res, open(o, "w"), indent=1)
        k = [u for u, st in res["units"].items() if st != "ok"]; print("  killed by %d units: %s" % (len(k), ", ".join(k[:12]) + (" ..." if len(k) > 12 else "")), flush=True)
    report()
def report():
    rs = [json.load(open(f)) for f in sorted(os.path.join(OUT, x) for x in os.listdir(OUT) if x.endswith(".json"))]
    if not rs: return
    allu = list(rs[0]["units"]); lines = ["# Planted-fault pilot (tools/coverage/mutation_pilot.py)\n", "A cell is `X` where the unit fails (kills the fault), `.` where it passes, `?` where it did not build or run.\n"]
    lines.append("| fault | layer | killed by | units |\n|---|---|---|---|")
    for r in rs:
        k = [u for u, st in r["units"].items() if st not in ("ok",)]
        lines.append("| %s | %s | %d of %d | %s |" % (r["fault"], r["layer"], len(k), len(r["units"]), ("SURVIVED" if not k else ", ".join(k)[:300])))
    lines.append("\n## Which faults each unit kills\n\n| unit | kills | faults |\n|---|---|---|")
    for u in allu:
        ks = [r["fault"] for r in rs if r["units"].get(u, "?") not in ("ok",)]
        lines.append("| %s | %d | %s |" % (u, len(ks), ", ".join(ks)))
    lines.append("\n## Faults killed by exactly one unit (that unit is the only protection)\n")
    for r in rs:
        k = [u for u, st in r["units"].items() if st != "ok"]
        if len(k) == 1: lines.append("- %s (%s): only %s" % (r["fault"], r["layer"], k[0]))
    open(os.path.join(ROOT, "tools/coverage/out/MUTATION.md"), "w").write("\n".join(lines) + "\n"); print("\n".join(lines[:14]))
if __name__ == "__main__": main()
