#!/usr/bin/env python3
"""solver_test.py [SERVER]: (1) exact-arithmetic tests of `solve` on random affine expressions against direct evaluation, with hard cases; (2) the SAME rewrites run through the engine on the 100,000-row table and compared with the original expression as answer sets (needs SERVER)."""
import random, sys
from fractions import Fraction
from solver import solve, decimal, CMP
rng = random.Random(3); fails = 0; checked = 0; declined = {}
def lit(x): return decimal(Fraction(x)) if not isinstance(x, str) else "'%s'" % x
def render(c, a, b, form):          # a*col + b written in several shapes, so that the parser is exercised
    a = Fraction(a); b = Fraction(b); A, B = decimal(a), decimal(b)
    if a == 0: return f"0*column({c})+{B}"
    if form == 3 and a.numerator == 1: return f"column({c})/{a.denominator}+{B}"           # a division by a constant
    return [f"column({c})*{A}+{B}", f"{B}+{A}*column({c})", f"(column({c})*{A}+{B})", f"column({c})*{A}+{B}"][form % 4]
def eval_aff(a, b, x): return a * x + b
# --- (1) exact tests
vals = [Fraction(n, d) for n in range(-30, 31) for d in (1, 2, 4)]
for _ in range(4000):
    a = Fraction(rng.choice([0, 1, -1, 2, -2, 3, Fraction(1, 2), Fraction(-5, 4), 7, -10, Fraction(3, 10), Fraction(1, 4)])); b = Fraction(rng.choice([0, 1, -1, 5, -7, Fraction(1, 2), 100, Fraction(-3, 8)]))
    k = rng.choice(vals); op = rng.choice(list(CMP)); form = rng.randrange(4)
    txt = render(2, a, b, form); res = solve(txt, op, k); checked += 1
    if res[0] == "declined": declined[res[1].split(" ")[0] + "..."] = declined.get(res[1].split(" ")[0] + "...", 0) + 1; continue
    for x in vals:
        want = CMP[op](eval_aff(a, b, x), k)
        if res[0] == "always": got = True
        elif res[0] == "never": got = False
        else: got = all(CMP[o](x, c) for _, o, c in res[1])
        if got != want: fails += 1; print("FAIL", txt, op, k, res, "x=", x); break
# hard declines must be declined for the right reason, not rewritten
for txt, why in [("column(4)*column(5)", "two columns"), ("column(1)+column(2)", "two columns"), ("column(4)*column(4)", "nonlinear"), ("column(4)*3", None)]:
    r = solve(txt, ">", 6); checked += 1
    if (why is None) != (r[0] == "rewrite") or (why and why.split()[0] not in r[1]): fails += 1; print("FAIL decline", txt, r)
r = solve("column(4)*3", ">", 1); checked += 1
if r[0] != "declined" or "terminating" not in r[1]: fails += 1; print("FAIL 1/3 must be declined", r)
r = solve("column(4)*3", "=", 3); checked += 1
if r != ("rewrite", [("column(4)", "=", Fraction(1))]): fails += 1; print("FAIL exact 1", r)
# LEFT
for n, k, op in [(3, "Smi", "="), (3, "Sm", "="), (3, "Smit", "="), (1, "z", "="), (2, "ab", ">"), (3, "", "=")]:
    r = solve(f"LEFT(column(1),{n})", op, k); checked += 1
    for s in ["", "S", "Sm", "Smi", "Smit", "Smith", "Smj", "Sm~", "smi", "a", "ab", "abc", "z", "zz", "{"]:
        want = (s[:n] == k) if op == "=" else None
        if op != "=": 
            if r[0] != "declined": fails += 1; print("FAIL LEFT inequality must be declined", r)
            break
        got = True if r[0] == "always" else False if r[0] == "never" else all(CMP[o](s, c) for _, o, c in r[1])
        if got != want: fails += 1; print("FAIL LEFT", n, repr(k), repr(s), r); break
print(f"(1) exact tests: {checked} cases, {fails} failures; declined by reason: {declined}")
# --- (2) through the engine
if len(sys.argv) > 1:
    import csv, subprocess
    T = list(csv.reader(open("table.csv"))); p = subprocess.Popen([sys.argv[1], "table", "table.csv", "nsnsnnss"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1); assert p.stdout.readline().startswith("READY")
    def ask(q):
        p.stdin.write("Q " + q + "\n"); p.stdin.flush(); h = p.stdout.readline().split(); assert h[0] == "OK", h
        return {int(p.stdout.readline()) for _ in range(int(h[1]))}
    ne = 0; nrew = 0
    for _ in range(150):
        c = rng.choice([4, 5, 2]); hi = {4: 500, 5: 100, 2: 3650}[c]
        a = rng.choice([1, -1, 2, -2, 3, 5, Fraction(1, 2), Fraction(-3, 2), 10]); b = rng.choice([0, 1, -3, 7, Fraction(1, 2), 250]); op = rng.choice(list(CMP))
        k = Fraction(rng.randrange(-5, hi * 10), rng.choice([1, 2, 4, 10]))
        txt = render(c, a, b, rng.randrange(4)); res = solve(txt, op, k); ne += 1
        if res[0] == "declined": continue
        orig = ask(f"({txt}) {op} {decimal(k)}")
        new = set(range(len(T))) if res[0] == "always" else set() if res[0] == "never" else ask(" AND ".join(f"(column({int(col[7:-1])}) {o} {decimal(v)})" for col, o, v in res[1]))
        nrew += 1
        if orig != new: fails += 1; print("ENGINE MISMATCH", txt, op, decimal(k), res, len(orig), len(new))
    print(f"(2) engine: {nrew} rewrites compared with the original expression ({ne - nrew} declined), {fails} failures in total")
    p.stdin.close(); p.wait()
sys.exit(1 if fails else 0)
