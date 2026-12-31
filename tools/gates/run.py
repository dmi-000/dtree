#!/usr/bin/env python3
"""The incremental gate (TEST_SUITE_DESIGN.md 8.5): run only the units the change needs. usage, from the repository root:
  tools/gates/run.py [--dry] [--units U,U,...] [--cxx A,B] [--rotate ID] [--both] [--no-record]
Selection: `tools/gates/plan.py --json` (the floor, plus every unit that executed a line the change touches, or EVERY unit when something unreached or outside qtl/ changed),
or the units named by --units (lcov names: number, store_45i, string_corpus, soak_mixed_144, ...). Then each needed binary is built (-O1) in a COPY of the working tree and
each unit run the way tools/coverage/mutation_pilot.py runs them (store sections by DTREE_SECTIONS, stdin-driven tests on their corpus, the soak with its arguments), and a unit
passes when it exits with the status tests-manifest expects. Prints the selection with its reasons, then one line per unit. Exit 0 all pass, 1 a unit failed, 2 no plan.
--dry prints the selection and runs nothing. NOT yet what `make check` runs: that is the owner's decision (TEST_SUITE_DESIGN.md 9), and a full run stays the quality-assurance stream.
Counters (`make counters`) are listed when the plan asks for them and are not run here.
Compilers (TEST_SUITE_DESIGN.md 8.5): --cxx lists the compilers (default: clang++ and /opt/homebrew/bin/g++-13 when it exists). Every needed binary is BUILT with each of them (new
code must compile on both); the units RUN on one, the PRIMARY, chosen from --rotate ID (default: the date, so it alternates from day to day); a unit that failed on its last run is
in tools/gates/failed.json and runs on ALL compilers until it passes on all of them, because a fix is tested with both; --both runs every unit on every compiler; --no-record leaves failed.json alone."""
import importlib.util, json, os, subprocess, sys

ROOT = os.getcwd()


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(ROOT, path)); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); return m


FAILED = os.environ.get("DTREE_FAILED_FILE", "tools/gates/failed.json")           # the record of units that failed their last run (the control points it elsewhere)


def default_cxx():
    c = [os.environ.get("CXX", "clang++")]
    g = "/opt/homebrew/bin/g++-13"
    return c + ([g] if os.path.exists(g) and g not in c else [])


def primary_index(rotate, n):
    """Which of n compilers runs the units this time: the same id always gives the same one, consecutive ids alternate."""
    import hashlib
    return int(hashlib.sha1(str(rotate).encode()).hexdigest(), 16) % n


def next_failed(prev, ran):
    """prev: {unit: [compilers that failed it]}; ran: {unit: {compiler: passed?}} for this run -> the new record. A unit's failures are the compilers that failed it NOW, plus earlier
    failures on compilers that did not run it this time; a unit with none is dropped (it passed everywhere it needed to)."""
    out = {u: list(c) for u, c in prev.items()}
    for u, per in ran.items():
        now = {c for c, ok in per.items() if not ok}; kept = {c for c in prev.get(u, []) if c not in per}
        if now | kept: out[u] = sorted(now | kept)
        else: out.pop(u, None)
    return out


def main():
    a = sys.argv[1:]
    dry = "--dry" in a
    if "--units" in a: plan = {"units": a[a.index("--units") + 1].split(","), "reasons": ["units named on the command line"], "all": False, "counters": False}
    else:
        r = subprocess.run([sys.executable, "tools/gates/plan.py", "--json"], capture_output=True, text=True)
        if r.returncode != 0: print(r.stdout + r.stderr); sys.exit(2)
        plan = json.loads(r.stdout.strip().splitlines()[-1])
    print("gate: %d unit(s) selected%s" % (len(plan["units"]), " (everything: " + "; ".join(plan["reasons"][:3]) + ")" if plan["all"] else ""))
    for why in plan["reasons"][:12]: print("  - " + why)
    if plan.get("counters"): print("  - the counter gate (make counters) is also due; not run here")
    if dry: print("units: " + ", ".join(plan["units"])); return
    cxxs = a[a.index("--cxx") + 1].split(",") if "--cxx" in a else default_cxx()
    rotate = a[a.index("--rotate") + 1] if "--rotate" in a else __import__("datetime").date.today().isoformat()
    primary = cxxs[primary_index(rotate, len(cxxs))]; both = "--both" in a
    failed = json.load(open(os.path.join(ROOT, FAILED))) if os.path.exists(os.path.join(ROOT, FAILED)) else {}
    pilot = load("tools/coverage/mutation_pilot.py", "pilot")
    want = {u.replace(":", "_") for u in plan["units"]}; names = {u[0] for u in pilot.units() if u[0].replace(":", "_") in want}
    missing = want - {n.replace(":", "_") for n in names}
    if missing: print("gate: units the runner does not know (counted as FAILED): " + ", ".join(sorted(missing)))
    print("gate: compilers %s; primary this run (rotate %s): %s%s" % (", ".join(os.path.basename(x) for x in cxxs), rotate, os.path.basename(primary), "; --both" if both else ""))
    # 1. every needed binary must BUILD with every compiler
    unbuilt = {}
    for cc in cxxs:
        r = pilot.run_fault(None, only=names, build_only=True, cxx=cc)
        for b, ok in r["built"].items():
            if not ok: unbuilt.setdefault(b, []).append(os.path.basename(cc))
    # 2. units run on the primary; the ones that failed last time, and all with --both, on every compiler
    plan_runs = {cc: {u for u in names if both or cc == primary or u.replace(":", "_") in failed or u in failed} for cc in cxxs}
    ran = {}; bad = 0
    for cc in cxxs:
        if not plan_runs[cc]: continue
        res = pilot.run_fault(None, only=plan_runs[cc], cxx=cc)
        for u in sorted(res["units"]):
            st = res["units"][u]; ok = st == "ok"; bad += not ok; ran.setdefault(u, {})[os.path.basename(cc)] = ok
            print("%-4s %-18s %-8s%s" % ("ok" if ok else "FAIL", u, os.path.basename(cc), "" if ok else "   " + st))
    for b, ccs in sorted(unbuilt.items()): print("FAIL build %-12s does not compile with %s" % (b, ", ".join(ccs))); bad += 1
    if "--no-record" not in a:
        rec = next_failed(failed, {u.replace(":", "_"): per for u, per in ran.items()}); os.makedirs(os.path.dirname(os.path.join(ROOT, FAILED)), exist_ok=True); json.dump(rec, open(os.path.join(ROOT, FAILED), "w"), indent=1, sort_keys=True)
    print("\ngate: %s (%d unit(s) run, %d failure(s)%s)" % ("PASSED" if not bad and not missing else "FAILED", len(ran), bad, ", %d unknown" % len(missing) if missing else ""))
    sys.exit(1 if bad or missing else 0)


if __name__ == "__main__":
    main()
