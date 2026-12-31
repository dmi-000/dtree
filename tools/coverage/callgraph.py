#!/usr/bin/env python3
"""A static call graph of the library, from the LLVM IR of every test binary, joined to what the tests actually ran (DESIGN_NOTES 70).
usage, from the repository root:
  tools/coverage/callgraph.py build                    compile each distinct test binary to IR (-O0, no inlining) and write tools/coverage/out/callgraph.json
  tools/coverage/callgraph.py callers NAME [-d N]      who calls the functions whose demangled name contains NAME (N levels, default 1)
  tools/coverage/callgraph.py callees NAME [-d N]      what they call
  tools/coverage/callgraph.py reach UNIT               from main of UNIT's binary: functions the tests RAN that the graph cannot reach (its blind spots), and functions it reaches that no test ran
  tools/coverage/callgraph.py dead                     library functions the compiler EMITTED that nothing calls, nothing takes the address of, and no test ran
An edge is a direct `call` or `invoke` in the IR. Not edges, stated: indirect calls (std::function, a function pointer, a virtual call) and the resumption of a
coroutine (the generators of store.h, `search_*`): they are counted per function (`indirect`) and a function whose address is TAKEN anywhere is listed as a possible
target (`addr`). So the graph is a LOWER bound on who calls whom; `reach` measures how far, by comparing it with what really ran (the lcov function counts), and that
number, not this docstring, says how far to trust a `callers` answer. A function in no caller list is not therefore unused: look at `addr` and `indirect` first.
`dead` and classify.py's DEAD list answer DIFFERENT halves and overlap in one function of 22/23 (checked): the graph holds only functions the compiler emitted, and an unused
inline, template or member function is not emitted at all (number::sgn, string::plength, block::compare_rows are not in the IR), so those are found only by the name search;
the graph finds the non-inline functions defined in headers (emitted in every translation unit) that nothing calls. Read both lists. False positives of `dead`: entry points
the runtime calls (__asan_default_options) and the self-test's main in container.h.
Needs the coverage run for locations and counts (tools/coverage/coverage.py build run export); the IR is a cache keyed by out/STAMP.json like the rest."""
import collections, glob, importlib.util, json, os, re, subprocess, sys

ROOT = os.getcwd(); OUT = os.path.join(ROOT, "tools/coverage/out"); IR = os.path.join(OUT, "ir"); GRAPH = os.path.join(OUT, "callgraph.json")
spec = importlib.util.spec_from_file_location("cov", os.path.join(ROOT, "tools/coverage/coverage.py")); cov = importlib.util.module_from_spec(spec); spec.loader.exec_module(cov)
CXX = os.environ.get("CXX", "clang++"); INC = cov.INC
SYM = r'@(?:"[^"]+"|[\w.$]+)'
DEF = re.compile(r"^define .*?(" + SYM + r")\(")
CALLEE = re.compile(r"\b(?:call|invoke)\b[^@%]*?(" + SYM + r")\(")          # `call <attrs> <type> @callee(`
INDIRECT = re.compile(r"\b(?:call|invoke)\b[^@%]*?(%[\w.]+)\(")             # `call <type> %fn(`
ANYSYM = re.compile(SYM)


CLONE = re.compile(r"\.(?:resume|destroy|cleanup)(?:\.\d+)?$")
def clean(s): return CLONE.sub("", s[1:].strip('"'))      # a coroutine is split into a ramp function and .resume/.destroy/.cleanup clones: one function for our purposes


def binaries():
    """binary name -> build command tail (the units that share a binary share it)."""
    out = {}
    for n, j in cov.JOBS.items(): out.setdefault(j[3], j[0])
    return out


def build_ir():
    os.makedirs(IR, exist_ok=True)
    stamp = os.path.join(IR, "STAMP.json"); now = cov.current_stamp()
    if os.path.exists(stamp) and json.load(open(stamp)) != now:
        for f in glob.glob(os.path.join(IR, "*.ll")): os.remove(f)
    for b, tail in sorted(binaries().items()):
        ll = os.path.join(IR, b + ".ll")
        if os.path.exists(ll): continue
        print("ir", b, flush=True)
        cmd = [CXX, "-std=c++20", "-O0", "-g0", "-w", "-S", "-emit-llvm"] + INC + ["-iquote", "."] + [t for t in tail] + ["-o", ll]
        if subprocess.run(cmd).returncode != 0: sys.exit("callgraph: could not compile %s to IR" % b)
    json.dump(now, open(stamp, "w"))


def parse(ll):
    """-> (defs: {name: {calls:set, indirect:int}}, taken: {name: set(takers)}) for one IR file."""
    defs = {}; taken = collections.defaultdict(set); cur = None
    for line in open(ll, errors="replace"):
        if cur is None:
            m = DEF.match(line)
            if m:
                cur = clean(m.group(1)); defs.setdefault(cur, {"calls": set(), "indirect": 0})
            elif line.startswith("@") and "@" in line[1:]:                      # a global (vtable, table of pointers) naming functions
                g = clean(ANYSYM.match(line).group(0)); [taken[clean(s)].add(g) for s in ANYSYM.findall(line[1:])]
            continue
        if line.startswith("}"): cur = None; continue
        if " call " in line or " invoke " in line:
            m = CALLEE.search(line); callee = clean(m.group(1)) if m else None
            if callee: defs[cur]["calls"].add(callee)
            elif INDIRECT.search(line): defs[cur]["indirect"] += 1
            for s in ANYSYM.findall(line):                                       # any other symbol on the line is an operand: its address is being passed
                if callee is None or clean(s) != callee: taken[clean(s)].add(cur)
        else:
            for s in ANYSYM.findall(line): taken[clean(s)].add(cur)
    return defs, taken


def lcov_info():
    """mangled name -> (file, line) from any unit's export, and unit -> {mangled: count}."""
    loc = {}; ran = {}
    for f in sorted(glob.glob(os.path.join(OUT, "lcov", "*.lcov"))):
        unit = os.path.basename(f)[:-5]; sf = None; fn = {}; cnt = {}
        for l in open(f):
            if l.startswith("SF:"): sf = os.path.relpath(l[3:].strip(), ROOT)
            elif l.startswith("FN:"): ln, nm = l[3:].strip().split(",", 1); fn[nm] = (sf, int(ln)); loc.setdefault(nm, (sf, int(ln)))
            elif l.startswith("FNDA:"): c, nm = l[5:].strip().split(",", 1); cnt[nm] = cnt.get(nm, 0) + int(c)
        ran[unit] = {nm for nm, c in cnt.items() if c > 0}
    return loc, ran


def build():
    build_ir()
    nodes = {}; bins = {}; edges = {}
    for b in sorted(binaries()):
        defs, taken = parse(os.path.join(IR, b + ".ll")); bins[b] = sorted(defs); edges[b] = {n: sorted(d["calls"]) for n, d in defs.items()}
        for n, d in defs.items():
            x = nodes.setdefault(n, {"calls": set(), "indirect": 0, "bins": [], "addr": set()})
            x["calls"] |= d["calls"]; x["indirect"] = max(x["indirect"], d["indirect"]); x["bins"].append(b)
        for n, ts in taken.items():
            if n in nodes or n.startswith("_Z"): nodes.setdefault(n, {"calls": set(), "indirect": 0, "bins": [], "addr": set()})["addr"] |= ts
    names = sorted(nodes)
    dm = subprocess.run(["c++filt"], input="\n".join(names), capture_output=True, text=True).stdout.split("\n")
    loc, ran = lcov_info()
    g = {"nodes": {n: {"demangled": dm[i], "calls": sorted(nodes[n]["calls"]), "indirect": nodes[n]["indirect"], "bins": nodes[n]["bins"], "addr": sorted(nodes[n]["addr"] - {n}), "loc": loc.get(n)} for i, n in enumerate(names)},
         "edges": edges, "unit_binary": {n.replace(":", "_"): j[3] for n, j in cov.JOBS.items()}}
    json.dump(g, open(GRAPH, "w")); print("callgraph: %d functions in %d binaries, %d edges, %d with indirect calls, %d with an address taken" % (
        len(names), len(bins), sum(len(v["calls"]) for v in g["nodes"].values()), sum(1 for v in g["nodes"].values() if v["indirect"]), sum(1 for v in g["nodes"].values() if v["addr"])))


def load():
    if not os.path.exists(GRAPH): sys.exit("callgraph: run `build` first")
    g = json.load(open(GRAPH)); callers = collections.defaultdict(set)
    for n, v in g["nodes"].items():
        for c in v["calls"]: callers[c].add(n)
    return g, callers


def show(g, n):
    v = g["nodes"].get(n); where = ("%s:%d" % tuple(v["loc"])) if v and v["loc"] else "?"
    return "%-34s %s%s" % (where, (v["demangled"] if v else n)[:110], "  [address taken by %d]" % len(v["addr"]) if v and v["addr"] else "")


def matches(g, pat): return sorted(n for n, v in g["nodes"].items() if pat in v["demangled"] and not n.startswith("_ZNSt") and not n.startswith("_ZSt"))


def walk(g, pat, depth, down):
    g, callers = load()
    ms = matches(g, pat)
    if not ms: print("no function whose name contains", pat); return
    for m in ms[:12]:
        print("== " + show(g, m)); frontier = {m}; seen = {m}
        for d in range(depth):
            nxt = set()
            for f in frontier: nxt |= (set(g["nodes"][f]["calls"]) if down else callers[f]) - seen
            for f in sorted(nxt, key=lambda x: g["nodes"].get(x, {}).get("demangled", x))[:40]:
                if f in g["nodes"] and not f.startswith("_ZNSt") and not f.startswith("_ZSt"): print("  " * (d + 1) + ("-> " if down else "<- ") + show(g, f))
            seen |= nxt; frontier = nxt
        if not down and not callers[m]: print("  (no direct caller in the IR%s)" % ("; its address is taken" if g["nodes"][m]["addr"] else ""))
    if len(ms) > 12: print("... and %d more matches" % (len(ms) - 12))


def closure(E, roots, addr=None):
    """Functions reachable from roots by direct calls; with addr = {function: takers}, also every function whose address a reachable function takes."""
    seen = set(); stack = [r for r in roots if r in E]
    taken_by = collections.defaultdict(list)
    if addr:
        for f, ts in addr.items():
            for t in ts: taken_by[t].append(f)
    while stack:
        f = stack.pop()
        if f in seen: continue
        seen.add(f); stack += [c for c in E.get(f, []) if c not in seen]
        if addr: stack += [c for c in taken_by.get(f, []) if c not in seen]
    return seen


def reach(unit):
    g, callers = load(); loc, ran = lcov_info()
    if unit not in ran: sys.exit("callgraph: no lcov for unit %s (units: %s ...)" % (unit, ", ".join(sorted(ran)[:6])))
    b = g["unit_binary"].get(unit, unit); E = g["edges"][b]; nodes = g["nodes"]
    roots = ["main"] + [f for f in E if f.startswith("__cxx_global_var_init") or f.startswith("_GLOBAL__sub_I_")]     # static initialisers run before main
    addr = {f: set(nodes[f]["addr"]) & set(E) for f in E if f in nodes and nodes[f]["addr"]}
    direct = closure(E, roots); wide = closure(E, roots, addr)
    lib = lambda n: n in nodes and nodes[n]["loc"] and nodes[n]["loc"][0].startswith(("qtl/", "re_and/"))
    ran_lib = {n for n in ran[unit] if lib(n)}; pct = lambda s: 100.0 * len(ran_lib & s) / max(1, len(ran_lib))
    blind = sorted(n for n in ran_lib if n not in wide); only_static = sorted(n for n in direct if lib(n) and n in E and n not in ran[unit])
    print("unit %s (binary %s): the tests ran %d library functions; reached from main and the static initialisers by direct calls: %d (%.0f%%); also following the address of a function taken by a reachable one: %d (%.0f%%)" % (
        unit, b, len(ran_lib), len(ran_lib & direct), pct(direct), len(ran_lib & wide), pct(wide)))
    print("\nRAN but reached by neither (%d): the graph's remaining blind spots (indirect calls through objects, coroutine resumption); first 15:" % len(blind))
    for n in blind[:15]: print("  " + show(g, n))
    print("\nREACHABLE by direct calls but no test ran it (%d): code the tests do not cover; first 15:" % len(only_static))
    for n in only_static[:15]: print("  " + show(g, n))


def dead():
    g, callers = load(); loc, ran = lcov_info(); anyran = set().union(*ran.values()) if ran else set()
    out = []
    for n, v in g["nodes"].items():
        if not v["loc"] or not v["loc"][0].startswith(("qtl/", "re_and/")): continue
        if callers[n] or v["addr"] or n in anyran: continue
        out.append(n)
    out.sort(key=lambda n: (g["nodes"][n]["loc"][0], g["nodes"][n]["loc"][1]))
    print("%d library functions with no direct caller, no address taken, and no test that ran them (of %d in the graph):" % (len(out), len(g["nodes"])))
    for n in out: print("  " + show(g, n))


if __name__ == "__main__":
    a = sys.argv[1:]
    if not a: sys.exit(__doc__)
    depth = int(a[a.index("-d") + 1]) if "-d" in a else 1
    if a[0] == "build": build()
    elif a[0] == "callers" and len(a) > 1: walk(None, a[1], depth, False)
    elif a[0] == "callees" and len(a) > 1: walk(None, a[1], depth, True)
    elif a[0] == "reach" and len(a) > 1: reach(a[1])
    elif a[0] == "dead": dead()
    else: sys.exit(__doc__)
