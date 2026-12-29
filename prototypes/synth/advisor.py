#!/usr/bin/env python3
"""Synthetic-column advisor on a synthetic table and a mixed query set. usage: advisor.py SERVER   (SERVER = synth_server built in the blockport4 scratch tree)
Phases: (A) baseline on the store with only the base columns (5 warm rounds), answers checked against Python; (B) candidates mined from the queries' own expressions (`lhs op constant`);
(C) predicted candidate counts from the data (exact), (D) greedy choice of a SET under a row budget, (E) the chosen families built as tagged index rows, predictions and answers checked, (F) the same candidates as extra COLUMNS, measured."""
import csv, itertools, re, subprocess, sys, time
SERVER = sys.argv[1]; SCHEMA = "nsnsnnss"; CSV = "table.csv"
rows = [r for r in csv.reader(open(CSV))]
T = [[float(x) if SCHEMA[i] == "n" else x for i, x in enumerate(r)] for r in rows]
N = len(T)
col = lambda i: f"column({i})"
# ---- the query set: conjuncts (lhs engine text, python function of a row, op, constant); `raw` queries have no  lhs op constant  form
def C(lhs, pf, op, k): return (lhs, pf, op, k)
UP = f"TRANSLATE({col(1)},'a-z','A-Z')"; WD = f"({col(2)} - 7*FLOOR({col(2)}/7))"
bare = lambda i: (col(i), (lambda r, i=i: r[i]))
QUERIES = [  # name, weight, conjuncts, expectation (author's belief: 'accept' | 'decline' | 'measure')
 ("name = 'Smith'",                       5, [C(col(1), lambda r: r[1], "=", "Smith")], "decline"),
 ("name > 'zy'",                          1, [C(col(1), lambda r: r[1], ">", "zy")], "decline"),
 ("zip >= '941' and < '942' (prefix)",    3, [C(col(6), lambda r: r[6], ">=", "941"), C(col(6), lambda r: r[6], "<", "942")], "decline"),
 ("LEFT(name,3) = 'Smi' (prefix fn)",     2, [C(f"LEFT({col(1)},3)", lambda r: r[1][:3], "=", "Smi")], "decline"),
 ("price*2+1 > 995 (monotone)",           2, [C(f"{col(4)}*2+1", lambda r: r[4] * 2 + 1, ">", 995)], "decline"),
 ("UPPER(name) = 'SMITH'",                8, [C(UP, lambda r: r[1].upper(), "=", "SMITH")], "accept"),
 ("weekday(day) = 3",                     4, [C(WD, lambda r: r[2] % 7, "=", 3)], "accept"),
 ("weekday(day) = 3 and cat = 'c2'",      4, [C(WD, lambda r: r[2] % 7, "=", 3), C(col(7), lambda r: r[7], "=", "c2")], "accept"),
 ("RIGHT(code,1) = 'X'",                  3, [C(f"RIGHT({col(3)},1)", lambda r: r[3][-1:], "=", "X")], "accept"),
 ("LENGTH(name) = 5",                     2, [C(f"LENGTH({col(1)})", lambda r: len(r[1]), "=", 5)], "accept"),
 ("price*qty > 49000 (product, rare)",    3, [C(f"{col(4)}*{col(5)}", lambda r: r[4] * r[5], ">", 49000)], "measure"),
 ("price*qty = 4000 (product, equal)",    3, [C(f"{col(4)}*{col(5)}", lambda r: r[4] * r[5], "=", 4000)], "measure"),
 ("UPPER(name)='SMITH' and weekday=3",    4, [C(UP, lambda r: r[1].upper(), "=", "SMITH"), C(WD, lambda r: r[2] % 7, "=", 3)], "accept"),
]
# hand-SOLVED rewrites of a query's expression onto bare columns (not mined: an automatic solver would do this for linear and prefix forms); measured as alternatives to a new column
ALT = {"price*2+1 > 995 (monotone)": [C(col(4), lambda r: r[4], ">", 497)],
       "LEFT(name,3) = 'Smi' (prefix fn)": [C(col(1), lambda r: r[1], ">=", "Smi"), C(col(1), lambda r: r[1], "<", "Smj")]}
RAW = [("price > qty (two columns; no `lhs op constant` form)", 2, f"{col(4)} > {col(5)}", lambda r: r[4] > r[5])]
OPS = {"=": lambda a, b: a == b, ">": lambda a, b: a > b, "<": lambda a, b: a < b, ">=": lambda a, b: a >= b, "<=": lambda a, b: a <= b}
lit = lambda k: ("'%s'" % k) if isinstance(k, str) else str(k)
is_bare = lambda lhs: re.fullmatch(r"column\(\d+\)", lhs) is not None
class Srv:
    def __init__(self, args):
        self.p = subprocess.Popen([SERVER] + args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        self.ready = self.p.stdout.readline().split(); assert self.ready[0] == "READY", self.ready
    def ask(self, line):
        self.p.stdin.write(line + "\n"); self.p.stdin.flush(); h = self.p.stdout.readline().split(); assert h[0] == "OK", h
        n = int(h[1]); ids = {int(self.p.stdout.readline()) for _ in range(n)} if not line.startswith("K") else set()
        return ids, float(h[2]), int(h[3]), int(h[4])
    def close(self): self.p.stdin.close(); self.p.wait()
def qtext(conj, repl=None):
    return " AND ".join("(%s %s %s)" % ((repl or {}).get(lhs, lhs), op, lit(k)) for lhs, pf, op, k in conj)
def oracle(conj): return {int(r[0]) for r in T if all(OPS[op](pf(r), k) for lhs, pf, op, k in conj)}
def rounds(srv, line, n=5):
    out = [srv.ask(line) for _ in range(n)]; return out[0], out[-1]
fails = 0
# ---------------------------------------------------------------- A. baseline
print(f"table: {N:,} rows, {len(SCHEMA)} columns; {len(QUERIES) + len(RAW)} queries")
base = Srv(["table", CSV, SCHEMA]); print(f"base store loaded in {base.ready[3]} s")
info = {}
for name, w, conj, exp in QUERIES:
    want = oracle(conj); r1, r5 = rounds(base, "Q " + qtext(conj)); ok = r1[0] == want and r5[0] == want; fails += not ok
    info[name] = dict(w=w, conj=conj, exp=exp, want=want, ev1=r1[2], ev3=r5[2], ms1=r1[1], ms3=r5[1], vis3=r5[3], ok=ok, cost=max(r5[2], len(want)))
    if name in ALT:
        a1, a5 = rounds(base, "Q " + qtext(ALT[name])); aok = a5[0] == want; fails += not aok
        info[name].update(alt_ev1=a1[2], alt_ev5=a5[2], alt_ms1=a1[1], alt_ms5=a5[1], alt_ok=aok, cost=min(info[name]["cost"], max(a5[2], len(want))))
for name, w, text, pf in RAW:
    want = {int(r[0]) for r in T if pf(r)}; r1, r5 = rounds(base, "Q " + text); ok = r1[0] == want; fails += not ok
    info[name] = dict(w=w, conj=None, exp="unliftable", want=want, ev1=r1[2], ev3=r5[2], ms1=r1[1], ms3=r5[1], vis3=r5[3], ok=ok, cost=max(r5[2], len(want)))
base.close()
print("\nA. BASELINE on the store (only the base columns), answers checked against Python:")
print(f"{'query':46s} {'rows':>6s} {'eval r1':>8s} {'eval r5':>8s} {'ms r1':>7s} {'ms r5':>7s}  answers")
for name, d in info.items(): print(f"{name:46s} {len(d['want']):6d} {d['ev1']:8d} {d['ev3']:8d} {d['ms1']:7.1f} {d['ms3']:7.1f}  {'correct' if d['ok'] else 'WRONG'}")
print("\nA2. HAND-SOLVED REWRITES of expression queries onto bare columns, same store, same rounds (the alternative to a new column):")
for name, d in info.items():
    if "alt_ev1" in d: print(f"   {name:40s} as written: eval r1 {d['ev1']}, r5 {d['ev3']}, ms r5 {d['ms3']:.1f}  |  on bare columns: eval r1 {d['alt_ev1']}, r5 {d['alt_ev5']}, ms r5 {d['alt_ms5']:.1f}  {'correct' if d['alt_ok'] else 'WRONG'}")
# ---------------------------------------------------------------- B/C. candidates and predictions
cands = sorted({lhs for d in info.values() if d["conj"] for lhs, pf, op, k in d["conj"] if not is_bare(lhs)})
pyf = {lhs: pf for d in info.values() if d["conj"] for lhs, pf, op, k in d["conj"]}
def hits(conj): return {int(r[0]) for r in T if all(OPS[op](pf(r), k) for lhs, pf, op, k in conj)}
print(f"\nB. CANDIDATE synthetic columns mined from the queries' own expressions: {len(cands)}")
for c in cands: print("   ", c)
THRESH = 4
def cost_with(d, fams):
    """candidates fetched when the families in `fams` serve the query (intersection of their conjuncts); None if no family applies or the gain is under THRESH x"""
    use = [cj for cj in d["conj"] or [] if cj[0] in fams]
    if not use: return d["cost"], False
    n = len(hits(use))
    return (n, True) if n * THRESH <= d["cost"] else (d["cost"], False)
print(f"\nC. per query: baseline cost (max of rows evaluated and rows returned, warm; the cheaper of the query as written and its hand-solved rewrite) against the exact candidates each candidate column would fetch (rule: suggest if baseline >= {THRESH}x candidates)")
decisions = {}
for name, d in info.items():
    if not d["conj"]: print(f"   {name:46s} UNEVALUATED: no `expression op constant` form for the miner"); decisions[name] = "unevaluated"; continue
    opts = [(lhs, len(hits([cj]))) for cj in d["conj"] for lhs in [cj[0]] if not is_bare(lhs)]
    if not opts: print(f"   {name:46s} no synthetic candidate (bare columns only): baseline {d['cost']}"); decisions[name] = "no candidate"; continue
    best = min(n for _, n in opts); acc = d["cost"] >= THRESH * best
    print(f"   {name:46s} baseline {d['cost']:7d}  best single candidate fetches {best:7d}  -> {'SUGGEST' if acc else 'decline'}"); decisions[name] = "suggest" if acc else "decline"
    if d["exp"] == "decline" and acc: fails += 1; print("      BUG: a control (cheap as written or after its rewrite) was accepted")
# ---------------------------------------------------------------- D. greedy set under a row budget
BUDGET = 3
chosen = []; value = lambda fams: sum(d["w"] * max(0, d["cost"] - cost_with(d, fams)[0]) for d in info.values() if d["conj"])
alone = {c: value({c}) for c in cands}
print(f"\nD. CHOOSING a set under a budget of {BUDGET} index rows per table row (1 row per family); weighted saving = frequency x (baseline - candidates)")
print("   saving of each candidate ALONE:"); [print(f"      {alone[c]:9d}  {c}") for c in sorted(cands, key=lambda c: -alone[c])]
while len(chosen) < BUDGET:
    gains = {c: value(set(chosen) | {c}) - value(set(chosen)) for c in cands if c not in chosen}
    c, g = max(gains.items(), key=lambda kv: kv[1], default=(None, 0))
    if c is None or g <= 0: break
    chosen.append(c); print(f"   pick {len(chosen)}: marginal saving {g:9d}  {c}")
print(f"   total saving of the chosen set {value(set(chosen))}; the sum of the chosen candidates' stand-alone savings {sum(alone[c] for c in chosen)} (overstates when two candidates serve one query)")
users = {n: d for n, d in info.items() if d["conj"] and cost_with(d, set(chosen))[1]}
# ---------------------------------------------------------------- E. tagged index rows
tag = {c: "F%d" % i for i, c in enumerate(chosen)}
idx = Srv(["index", CSV, SCHEMA] + [f"{tag[c]}={c}" for c in chosen]); print(f"\nE. INDEX ROWS built from the definitions: {idx.ready[2]} rows in {idx.ready[3]} s (dropped as unknown: {idx.ready[4]})")
print(f"{'query':46s} {'predicted':>9s} {'actual':>7s} {'base ms r5':>10s} {'index ms r5':>11s} {'index ms r1':>11s}  answers")
for name, d in users.items():
    use = [cj for cj in d["conj"] if cj[0] in chosen]; got = None; ms1 = ms3 = 0.0; pred = {}
    for lhs, pf, op, k in use:
        a, b = rounds(idx, f"R {tag[lhs]} {op} {lit(k)}"); ms1 += a[1]; ms3 += b[1]; got = b[0] if got is None else got & b[0]
        pred[lhs] = len(hits([(lhs, pf, op, k)])); assert len(b[0]) == pred[lhs], (name, lhs, len(b[0]), pred[lhs])
    rest = [cj for cj in d["conj"] if cj[0] not in chosen]; final = {i for i in got if all(OPS[op](pf(T[i]), k) for lhs, pf, op, k in rest)}
    ok = final == d["want"]; fails += not ok; nact = len(got); npred = len(hits(use))
    fails += nact != npred
    print(f"{name:46s} {npred:9d} {nact:7d} {d['ms3']:10.1f} {ms3:11.1f} {ms1:11.1f}  {'correct' if ok else 'WRONG'}{'' if nact == npred else '  PREDICTION DIFFERS'}")
idx.close()
# ---------------------------------------------------------------- F. the same candidates as extra columns
ext = Srv(["table", CSV, SCHEMA] + [f"X{i}={c}" for i, c in enumerate(chosen)]); print(f"\nF. THE SAME COLUMNS AS EXTRA COLUMNS of the table (columns 8..): loaded in {ext.ready[3]} s")
repl = {c: col(8 + i) for i, c in enumerate(chosen)}
print(f"{'query':46s} {'eval r1':>8s} {'eval r5':>8s} {'ms r1':>7s} {'ms r5':>7s}  {'base eval r5':>12s} {'base ms r5':>10s}  answers")
for name, d in users.items():
    r1, r5 = rounds(ext, "Q " + qtext(d["conj"], repl)); ok = r5[0] == d["want"]; fails += not ok
    print(f"{name:46s} {r1[2]:8d} {r5[2]:8d} {r1[1]:7.1f} {r5[1]:7.1f}  {d['ev3']:12d} {d['ms3']:10.1f}  {'correct' if ok else 'WRONG'}")
ext.close()
nun = sum(1 for v in decisions.values() if v == "unevaluated")
print(f"\nHEADLINE: {len(info)} queries; {len(info) - nun} evaluated, {nun} UNEVALUATED; suggested families {len(chosen)} serving {len(users)} queries; "
      f"declined {sum(1 for v in decisions.values() if v in ('decline', 'no candidate'))}; failures {fails}")
sys.exit(1 if fails else 0)
