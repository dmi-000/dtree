#!/usr/bin/env python3
"""End-to-end control of the incremental gate: for each fault that the FULL pilot killed, does the gate's own selection kill it too? usage, from the repository root:
  tools/gates/gate_control.py [FAULT ...]          (default: every fault in tools/coverage/out/mutation/ that some unit killed)
For a fault, the selection is what tools/gates/run.py would make of a change to those lines: the floor, plus the units that executed them (tools/gates/plan.py impact), or EVERY
unit when a line is unreached; then ONLY those units are built and run on a copy of the tree with the fault planted (the pilot's own harness). The gate catches the fault when at
least one selected unit fails. The control exists so that 'the planner selected every killer' (an analysis of stored results) is also true when the selected units are really run:
that the unit names map to runnable units, that sections and stdin and soak arguments go through, and that nothing is skipped on the way.
Prints one line per fault: units selected, units failed, and the units that killed it in the full pilot but were NOT selected. Exit 0 when every fault is caught, 1 otherwise."""
import importlib.util, json, os, sys

ROOT = os.getcwd()
def load(path, name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(ROOT, path)); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); return m
plan = load("tools/gates/plan.py", "plan"); pilot = load("tools/coverage/mutation_pilot.py", "pilot")


def main():
    cov = plan.covered(); stamp = json.load(open(plan.STAMP)); texts = {g: plan.old_texts(stamp, [g])[g].splitlines() for g in stamp if g.startswith("qtl/")}
    floor = [u for u in plan.manifest_units() if u != "store"]; floor += [u + "_corpus" for u in list(floor) if u + "_corpus" in cov]
    names = sys.argv[1:] or sorted(n for n in pilot.FAULTS if os.path.exists(os.path.join(plan.OUT, "mutation", n + ".json")) and any(
        st not in ("ok", "NOBUILD") for st in json.load(open(os.path.join(plan.OUT, "mutation", n + ".json")))["units"].values()))
    escaped = 0; print("%-26s %8s %7s  %s" % ("fault", "selected", "failed", "killed by the full pilot but not selected"))
    for name in names:
        layer, f, old, new = pilot.FAULTS[name]; text = plan.old_texts(stamp, [f])[f]; i = text.find(old)
        if i < 0: print("%-26s the fault's text is not in the stamped %s" % (name, f)); escaped += 1; continue
        first = text.count("\n", 0, i) + 1; n = old.count("\n") + (0 if old.endswith("\n") else 1)
        units, _, unreached = plan.impact(cov, {f: [(first, n)]}, texts)
        sel = set(cov) if unreached else set(floor) | set(units)
        full = json.load(open(os.path.join(plan.OUT, "mutation", name + ".json")))["units"]; killers = {u.replace(":", "_") for u, st in full.items() if st not in ("ok", "NOBUILD")}
        want = {u[0] for u in pilot.units() if u[0].replace(":", "_") in sel}
        res = pilot.run_fault(name, only=want)
        failed = sorted(u for u, st in res["units"].items() if st != "ok")
        notsel = sorted(killers - {x.replace(":", "_") for x in want})
        caught = bool(failed); escaped += not caught
        print("%-26s %8d %7d  %s%s" % (name, len(want), len(failed), ", ".join(notsel) if notsel else "-", "" if caught else "   ** NOT CAUGHT by the selected units **"), flush=True)
    print("\n%d fault(s), %d escaped the gate's selection" % (len(names), escaped)); sys.exit(1 if escaped else 0)


if __name__ == "__main__":
    main()
