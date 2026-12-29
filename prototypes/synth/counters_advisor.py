#!/usr/bin/env python3
"""Advisor decisions from the STORE'S OWN COUNTERS only. usage: counters_advisor.py SERVER
The 14 queries (and the two hand-solved rewrites) run round-robin in ONE store, as a workload would; at rounds 1, 3, 10, 30 the decision rule of advisor.py is applied to the counters of that round:
baseline cost = max(rows evaluated, rows returned) (the cheaper of the query and its rewrite); a candidate's fetch size = the rows returned by the conjunct run ALONE in a fresh store (no Python counts).
The decisions are compared with those of advisor.py, which used exact counts from Python and a 5-round baseline."""
import sys
import os
SERVER = sys.argv[1]; sys.argv = [sys.argv[0], SERVER]
MODE = os.environ.get("MODE", "rewrites")   # rewrites: as before | norewrite: the rewrites are not in the workload and not used | trained: no rewrite used, but a user also runs the range form of the LEFT condition as a separate query
ns = {}; exec(open("advisor.py").read().split("fails = 0")[0], ns)
Srv, qtext, info_q, QUERIES, RAW, ALT, is_bare, lit = (ns[k] for k in ("Srv", "qtext", "QUERIES", "QUERIES", "RAW", "ALT", "is_bare", "lit"))
THRESH = ns["THRESH"] if "THRESH" in ns else 4
names = [q[0] for q in QUERIES]; conj = {q[0]: q[2] for q in QUERIES}
lines = {q[0]: "Q " + qtext(q[2]) for q in QUERIES}
if MODE == "rewrites": lines.update({q[0] + " [rewrite]": "Q " + qtext(ALT[q[0]]) for q in QUERIES if q[0] in ALT})
if MODE == "trained": lines["(a user query) name range Smi..Smj"] = "Q " + qtext(ALT["LEFT(name,3) = 'Smi' (prefix fn)"])
lines.update({r[0]: "Q " + r[2] for r in RAW})
snap = {1: {}, 3: {}, 10: {}, 30: {}, 100: {}}
base = Srv(["table", ns["CSV"], ns["SCHEMA"]])
for rnd in range(1, 101):
    for n, l in lines.items():
        ids, ms, ev, vis = base.ask(l)
        if rnd in snap: snap[rnd][n] = (len(ids), ev, ms)
base.close()
# fetch size of each non-bare conjunct, from the store (a fresh one: the count does not need training)
fresh = Srv(["table", ns["CSV"], ns["SCHEMA"]]); fetch = {}
for q in QUERIES:
    for lhs, pf, op, k in q[2]:
        if not is_bare(lhs) and (lhs, op, k) not in fetch: fetch[(lhs, op, k)] = len(fresh.ask("Q " + qtext([(lhs, pf, op, k)]))[0])
fresh.close()
def decide(rnd):
    out = {}
    for q in QUERIES:
        n = q[0]; rows, ev, ms = snap[rnd][n]; cost = max(ev, rows)
        if MODE == "rewrites" and n + " [rewrite]" in snap[rnd]: r2, e2, _ = snap[rnd][n + " [rewrite]"]; cost = min(cost, max(e2, r2))
        opts = [fetch[(lhs, op, k)] for lhs, pf, op, k in q[2] if not is_bare(lhs)]
        out[n] = "no candidate" if not opts else ("suggest" if cost >= THRESH * min(opts) else "decline"), cost, (min(opts) if opts else None)
    return out
# the decisions of advisor.py (exact Python counts, 5-round baseline), recorded from run2_final.log
ref = {n: ("suggest" if l.split("-> ")[1].strip().startswith("SUGGEST") else "decline") for n, l in
       ((l[3:49].strip(), l) for l in open("run2_final.log") if "-> SUGGEST" in l or "-> decline" in l)}
print(f"{'query':46s} {'advisor.py':>10s} | " + " | ".join(f"round {r:>2d}: cost  fetch  decision" for r in snap))
agree = {r: 0 for r in snap}; tot = 0
D = {r: decide(r) for r in snap}
for q in QUERIES:
    n = q[0]; ra = ref.get(n, "no candidate"); tot += 1
    cells = []
    for r in snap:
        d, cost, f = D[r][n]; agree[r] += d == ra; cells.append(f"{cost:7d} {str(f):>6s}  {d:12s}" + ("" if d == ra else "*"))
    print(f"{n:46s} {ra:>10s} | " + " | ".join(cells))
un = [r[0] for r in RAW]
print(f"\nagreement with the exact-count advisor: " + ", ".join(f"round {r}: {agree[r]}/{tot}" for r in snap) + f"   (unevaluated by the miner in both: {len(un)}: {un})")
print("* = differs from advisor.py")
