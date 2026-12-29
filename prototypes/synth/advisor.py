#!/usr/bin/env python3
"""Synthetic-column advisor on a synthetic table and a mixed query set. usage: advisor.py SERVER   (SERVER = synth_server built in the blockport4 scratch tree)
Phases: (A) baseline on the store with only the base columns (5 warm rounds), answers checked against Python; (B) candidates mined from the queries' own expressions (`lhs op constant`);
(C) predicted candidate counts from the data (exact), (D) greedy choice of a SET under a row budget, (E) the chosen families built as tagged index rows, predictions and answers checked, (F) the same candidates as extra COLUMNS, measured."""
import csv, itertools, re, subprocess, sys, time
from fractions import Fraction
from solver import solve, decimal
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
 ("RIGHT(code,1)='X' and cat='c2'",       3, [C(f"RIGHT({col(3)},1)", lambda r: r[3][-1:], "=", "X"), C(col(7), lambda r: r[7], "=", "c2")], "accept"),
 ("LENGTH(name)=5 and cat='c2'",          2, [C(f"LENGTH({col(1)})", lambda r: len(r[1]), "=", 5), C(col(7), lambda r: r[7], "=", "c2")], "accept"),
 ("name='Smith' and cat='c2' (two bare columns)", 3, [C(col(1), lambda r: r[1], "=", "Smith"), C(col(7), lambda r: r[7], "=", "c2")], "decline"),
]
RAW = [("price > qty (two columns; no `lhs op constant` form)", 2, f"{col(4)} > {col(5)}", lambda r: r[4] > r[5])]
OPS = {"=": lambda a, b: a == b, ">": lambda a, b: a > b, "<": lambda a, b: a < b, ">=": lambda a, b: a >= b, "<=": lambda a, b: a <= b}
lit = lambda k: ("'%s'" % k) if isinstance(k, str) else decimal(Fraction(k))      # exact decimal text (a solved bound is a Fraction)
is_bare = lambda lhs: re.fullmatch(r"column\(\d+\)", lhs) is not None
# REWRITES by the solver (solver.py): a conjunct `lhs op constant` whose lhs is affine in one column, or LEFT(col,n) = 'k', becomes a predicate on the bare column; measured as an alternative to a new column.
# What the solver cannot solve stays as written (its reasons are printed in phase A2).
SOLVER_NOTES = {}
def auto_alt(name, conj):
    out = []; changed = False
    for lhs, pf, op, k in conj:
        if is_bare(lhs): out.append((lhs, pf, op, k)); continue
        r = solve(lhs, op, k if isinstance(k, str) else Fraction(k))
        if r[0] == "rewrite": out += [(c, None, o, v) for c, o, v in r[1]]; changed = True
        else: out.append((lhs, pf, op, k)); SOLVER_NOTES.setdefault(name, []).append(f"{lhs}: {r[0]}" + (f" ({r[1]})" if len(r) > 1 else ""))
    return out if changed else None
ALT = {}
for _n, _w, _c, _e in QUERIES:
    _a = auto_alt(_n, _c)
    if _a: ALT[_n] = _a
class Srv:
    def __init__(self, args, env=None):
        import os
        self.p = subprocess.Popen([SERVER] + args, env=dict(os.environ, **(env or {})), stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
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
FETCH_ENV = {"SPLIT_MIN_ROWS": "1000"}      # a point lookup on the sorted column would otherwise split the lattice at every id: 70,000 lookups made each one take 13 ms (section 64)
def calibrate():
    """unit costs in microseconds, measured on this machine and this engine, warm (server time only):
    c_id: one id returned by an index lookup;  c_fetch: one table row fetched by id (a lookup on the sorted column 0);  c_col: one row returned by a lookup on an EXTRA COLUMN of the table."""
    import random; rnd = random.Random(4)
    ix = Srv(["index", CSV, SCHEMA, "F0=RIGHT(column(3),1)"]); n = ms = 0
    for _ in range(3): a = ix.ask("R F0 = 'Y'")
    c_id = a[1] * 1000 / max(len(a[0]), 1); ix.close()
    tb = Srv(["table", CSV, SCHEMA, "X0=RIGHT(column(3),1)"])
    for _ in range(3): a = tb.ask(f"Q column(8) = 'Y'")
    c_col = a[1] * 1000 / max(len(a[0]), 1); tb.close()
    tb = Srv(["table", CSV, SCHEMA], env=FETCH_ENV)                                             # fetching by id, with a minimum leaf size (see FETCH_ENV)
    ids = [rnd.randrange(N) for _ in range(2000)]
    for i in ids: tb.ask(f"Q column(0) = {i}")                      # warm
    t = sum(tb.ask(f"Q column(0) = {i}")[1] for i in ids); c_fetch = t * 1000 / len(ids); tb.close()
    return c_id, c_fetch, c_col
fails = 0
# ---------------------------------------------------------------- A. baseline
C_ID, C_FETCH, C_COL = calibrate()
print(f"calibrated unit costs (us, warm): index id {C_ID:.2f}, table row fetched by id {C_FETCH:.1f}, row from a lookup on an extra column {C_COL:.2f}")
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
for _n, _d in info.items(): _d["ms"] = min(_d["ms3"], _d.get("alt_ms5", 1e18))      # the cheaper of the query as written and its solver rewrite, warm, measured
base.close()
print("\nA. BASELINE on the store (only the base columns), answers checked against Python:")
print(f"{'query':46s} {'rows':>6s} {'eval r1':>8s} {'eval r5':>8s} {'ms r1':>7s} {'ms r5':>7s}  answers")
for name, d in info.items(): print(f"{name:46s} {len(d['want']):6d} {d['ev1']:8d} {d['ev3']:8d} {d['ms1']:7.1f} {d['ms3']:7.1f}  {'correct' if d['ok'] else 'WRONG'}")
print("\nA2. REWRITES BY THE SOLVER of expression queries onto bare columns, same store, same rounds (the alternative to a new column); queries it could not rewrite, with its reason:")
for n_, why in SOLVER_NOTES.items(): print(f"   not rewritten: {n_:40s} " + "; ".join(x[:90] for x in why))
for name, d in info.items():
    if "alt_ev1" in d: print(f"   {name:40s} rewritten as: {qtext(ALT[name])}\n   {'':40s} as written: eval r1 {d['ev1']}, r5 {d['ev3']}, ms r5 {d['ms3']:.1f}  |  on bare columns: eval r1 {d['alt_ev1']}, r5 {d['alt_ev5']}, ms r5 {d['alt_ms5']:.1f}  {'correct' if d['alt_ok'] else 'WRONG'}")
# ---------------------------------------------------------------- B/C. candidates and predictions
# ---------------------------------------------------------------- B. candidate families: single expressions and COMPOSITES (pairs of equality conjuncts, at least one not a bare column)
singles = sorted({(lhs,) for d in info.values() if d["conj"] for lhs, pf, op, k in d["conj"] if not is_bare(lhs)})
composites = sorted({tuple(sorted((a[0], b[0]))) for d in info.values() if d["conj"] for a, b in itertools.combinations(d["conj"], 2)
                     if a[2] == "=" and b[2] == "=" and a[0] != b[0] and not (is_bare(a[0]) and is_bare(b[0]))})
cands = singles + composites
fam_name = lambda f: f[0] if len(f) == 1 else " + ".join(f)
def hits(conj): return {int(r[0]) for r in T if all(OPS[op](pf(r), k) for lhs, pf, op, k in conj)}
nhits = {}
def nh(conj):
    key = tuple((lhs, op, k) for lhs, pf, op, k in conj)
    if key not in nhits: nhits[key] = len(hits(conj))
    return nhits[key]
print(f"\nB. CANDIDATE families mined from the queries' own expressions: {len(singles)} single, {len(composites)} composite (two equality conjuncts; two bare columns are never combined: the store's lattice splits on several columns itself)")
for f in cands: print("   ", ("single    " if len(f) == 1 else "composite ") + fam_name(f))
THRESH = 4
LOOKUP_MS = 0.05            # a fixed cost per lookup (parse, route, first vertex); small against the per-row costs
def lookups_for(d, F):
    """the lookups the families in F offer this query: (family, covered conjuncts, rows the lookup returns)"""
    out = []
    for f in F:
        if len(f) == 1:
            for cj in d["conj"] or []:
                if cj[0] == f[0]: out.append((f, [cj], nh([cj])))
        else:
            m = [next((cj for cj in d["conj"] or [] if cj[0] == l and cj[2] == "="), None) for l in f]
            if all(m): out.append((f, m, nh(m)))
    return out
def plan_for(d, F):
    """the cheapest plan, in milliseconds, over subsets of the available lookups and over the two designs:
      index  : the ids every lookup returns (C_ID each) + the table rows then fetched by id for what the plan covers (C_FETCH each);
      column : the families as extra COLUMNS of the table: the rows the covered conjuncts select, returned by the lookup itself (C_COL each).
    Used only when THRESH times cheaper than the query as written (measured); returns (ms, plan, design) or (baseline, None, None)."""
    L = lookups_for(d, F); best = (d["ms"], None, None)
    for r in range(1, len(L) + 1):
        for sub in itertools.combinations(L, r):
            covered = {id(cj): cj for _, cs, _ in sub for cj in cs}; nc = nh(list(covered.values()))
            for design, ms in (("index", len(sub) * LOOKUP_MS + (sum(n for _, _, n in sub) * C_ID + nc * C_FETCH) / 1000), ("column", len(sub) * LOOKUP_MS + nc * C_COL / 1000)):
                if ms * THRESH <= d["ms"] and ms < best[0]: best = (ms, sub, design)
    return best
single_set = set(singles)
print(f"\nC. per query: measured baseline (ms, warm; the cheaper of the query as written and its solver rewrite) against the PREDICTED cost of the best plan, with single families only and with composites too, as an id index (ids {C_ID:.2f} us + rows fetched {C_FETCH:.0f} us each) or as extra columns ({C_COL:.2f} us per row) (suggest if baseline >= {THRESH}x the plan)")
decisions = {}
for name, d in info.items():
    if not d["conj"]: print(f"   {name:46s} UNEVALUATED: no `expression op constant` form for the miner"); decisions[name] = "unevaluated"; continue
    if not lookups_for(d, set(cands)): print(f"   {name:46s} no candidate family applies (bare columns only): baseline {d['ms']:.1f} ms"); decisions[name] = "no candidate"; continue
    c1 = plan_for(d, single_set); c2 = plan_for(d, set(cands)); acc = c2[1] is not None
    print(f"   {name:46s} baseline {d['ms']:7.1f} ms  best plan, singles only {c1[0]:7.1f}  with composites {c2[0]:7.1f}  {c2[2] or '':6s} -> {'SUGGEST' if acc else 'decline'}"); decisions[name] = "suggest" if acc else "decline"
    if d["exp"] == "decline" and acc: fails += 1; print("      BUG: a control (cheap as written, after its rewrite, or two bare columns) was accepted")
# ---------------------------------------------------------------- D. greedy set under a row budget
BUDGET = 3
chosen = []; value = lambda F: sum(d["w"] * max(0.0, d["ms"] - plan_for(d, F)[0]) for d in info.values() if d["conj"])
alone = {f: value({f}) for f in cands}
print(f"\nD. CHOOSING a set under a budget of {BUDGET} index rows (or columns) per table row; weighted saving = frequency x (baseline ms - plan ms)")
print("   saving of each family ALONE:"); [print(f"      {alone[f]:9.0f}  {fam_name(f)}") for f in sorted(cands, key=lambda f: -alone[f])]
while len(chosen) < BUDGET:
    gains = {f: value(set(chosen) | {f}) - value(set(chosen)) for f in cands if f not in chosen}
    f, g = max(gains.items(), key=lambda kv: kv[1], default=(None, 0))
    if f is None or g <= 0: break
    chosen.append(f); print(f"   pick {len(chosen)}: marginal saving {g:9.0f}  {fam_name(f)}")
print(f"   total saving of the chosen set {value(set(chosen)):.0f}; the sum of the chosen families' stand-alone savings {sum(alone[f] for f in chosen):.0f} (overstates when two families serve one query)")
users = {n: d for n, d in info.items() if d["conj"] and plan_for(d, set(chosen))[1] is not None}
# ---------------------------------------------------------------- E. tagged index rows (a composite key is the two values joined by |, as text: equality lookups only)
tag = {f: "F%d" % i for i, f in enumerate(chosen)}
is_str = {}
for d in info.values():
    for lhs, pf, op, k in d["conj"] or []: is_str[lhs] = isinstance(k, str)
as_text = lambda lhs: lhs if is_str[lhs] else f"NUMERIC_TO_STRING({lhs})"
fam_def = lambda f: f[0] if len(f) == 1 else f"CONCAT({as_text(f[0])},'|',{as_text(f[1])})"
key_text = lambda f, cs: None if len(f) == 1 else "'" + "|".join(k if isinstance(k, str) else decimal(Fraction(k)) for _, _, _, k in cs) + "'"
tbl = Srv(["table", CSV, SCHEMA], env=FETCH_ENV); idx = Srv(["index", CSV, SCHEMA] + [f"{tag[f]}={fam_def(f)}" for f in chosen]); print(f"\nE. INDEX ROWS built from the definitions: {idx.ready[2]} rows in {idx.ready[3]} s (dropped as unknown: {idx.ready[4]})")
print(f"{'query':46s} {'ids':>7s} {'pred ms':>8s} {'lookups ms':>10s} {'fetch ms':>9s} {'total ms':>9s} {'base ms':>8s}  plan / answers   (the rows are fetched by id from the table, warm, server time)")
for name, d in users.items():
    cost, plan, design = plan_for(d, set(chosen)); got = None; ms3 = 0.0; fetched = 0; covered = {}
    sub = lookups_for(d, set(chosen)); plan = sub if plan is None else plan
    # the index design is measured whatever the predicted winner: all lookups the chosen families offer, the cheapest subset by the index formula
    best = None
    for r in range(1, len(sub) + 1):
        for cand in itertools.combinations(sub, r):
            cv = {id(cj): cj for _, cs, _ in cand for cj in cs}; ms = len(cand) * LOOKUP_MS + (sum(n for _, _, n in cand) * C_ID + nh(list(cv.values())) * C_FETCH) / 1000
            if best is None or ms < best[0]: best = (ms, cand)
    pred_ms, plan = best
    for f, cs, n in plan:
        if len(f) == 1: lk = f"R {tag[f]} {cs[0][2]} {lit(cs[0][3])}"
        else:
            cs = sorted(cs, key=lambda cj: f.index(cj[0])); lk = f"R {tag[f]} = {key_text(f, cs)}"
        a, b = rounds(idx, lk); ms3 += b[1]; got = b[0] if got is None else got & b[0]; fetched += len(b[0])
        assert len(b[0]) == n, (name, fam_name(f), len(b[0]), n)
        for cj in cs: covered[id(cj)] = cj
    rest = [cj for cj in d["conj"] if id(cj) not in covered]; final = {i for i in got if all(OPS[op](pf(T[i]), k) for lhs, pf, op, k in rest)}
    ok = final == d["want"]; fails += not ok
    import random as _rnd
    order = _rnd.Random(7).sample(sorted(got), len(got))                          # an index returns ids in KEY order, not id order. Ascending ids are a worst case of the engine: every lookup splits the lattice and the next one visits all the vertices made so far (about 12 ms each at 12,000 lookups, against 41 us in random order)
    fetch_ms = 0.0
    for i in order: fetch_ms += tbl.ask(f"Q column(0) = {i}")[1]
    fetch_ms = 0.0
    for i in order: fetch_ms += tbl.ask(f"Q column(0) = {i}")[1]               # second pass: warm
    tot = ms3 + fetch_ms
    print(f"{name:46s} {fetched:7d} {pred_ms:8.1f} {ms3:10.1f} {fetch_ms:9.1f} {tot:9.1f} {d['ms']:8.1f}  {' + '.join(('composite ' if len(f) > 1 else '') + tag[f] for f, _, _ in plan)}  {'correct' if ok else 'WRONG'}")
idx.close(); tbl.close()
# ---------------------------------------------------------------- F. the same families as extra COLUMNS
ext = Srv(["table", CSV, SCHEMA] + [f"X{i}={fam_def(f)}" for i, f in enumerate(chosen)]); print(f"\nF. THE SAME FAMILIES AS EXTRA COLUMNS of the table (columns 8..): loaded in {ext.ready[3]} s")
colof = {f: col(8 + i) for i, f in enumerate(chosen)}
print(f"{'query':46s} {'pred ms':>8s} {'ms r1':>7s} {'ms r5':>7s} {'eval r5':>8s}  {'base ms':>8s}  answers")
for name, d in users.items():
    sub = lookups_for(d, set(chosen)); best = None
    for r in range(1, len(sub) + 1):
        for cand in itertools.combinations(sub, r):
            cv = {id(cj): cj for _, cs, _ in cand for cj in cs}; ms = len(cand) * LOOKUP_MS + nh(list(cv.values())) * C_COL / 1000
            if best is None or ms < best[0]: best = (ms, cand)
    pred_ms, plan = best; frag = []; covered = {}
    for f, cs, n in plan:
        if len(f) == 1: frag.append(f"({colof[f]} {cs[0][2]} {lit(cs[0][3])})")
        else: cs = sorted(cs, key=lambda cj: f.index(cj[0])); frag.append(f"({colof[f]} = {key_text(f, cs)})")
        for cj in cs: covered[id(cj)] = cj
    frag += [f"({cj[0]} {cj[2]} {lit(cj[3])})" for cj in d["conj"] if id(cj) not in covered]
    r1, r5 = rounds(ext, "Q " + " AND ".join(frag)); ok = r5[0] == d["want"]; fails += not ok
    print(f"{name:46s} {pred_ms:8.1f} {r1[1]:7.1f} {r5[1]:7.1f} {r5[2]:8d}  {d['ms']:8.1f}  {'correct' if ok else 'WRONG'}")
ext.close()
nun = sum(1 for v in decisions.values() if v == "unevaluated")
print(f"\nHEADLINE: {len(info)} queries; {len(info) - nun} evaluated, {nun} UNEVALUATED; suggested families {len(chosen)} ({sum(1 for f in chosen if len(f) > 1)} composite) serving {len(users)} queries; "
      f"declined {sum(1 for v in decisions.values() if v in ('decline', 'no candidate'))}; failures {fails}")
sys.exit(1 if fails else 0)
