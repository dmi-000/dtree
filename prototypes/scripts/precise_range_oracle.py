#!/usr/bin/env python3
"""Range arguments of EXP, LN, SQRT (results are ranges; the functions never decrease). For random ranges [a, b] inside each domain:
  - the answer is exactly [low end of f(a), high end of f(b)], each end taken from the POINT answer (an enclosure itself);
  - it holds the true value (Python's decimal module, digits+80) at both ends and at 30 sampled points inside;
  - the domain rules: LN over a range that reaches 0 is unbounded below, over a range wholly below 0 is unknown, over [.., 0] is the infinity;
    SQRT over a range that reaches below 0 starts at 0; EXP past +-14000 is cut there; a range with one unbounded end keeps it.
usage: precise_range_oracle.py BINARY"""
import random, subprocess, sys
from decimal import Decimal, getcontext
binary = sys.argv[1] if len(sys.argv) > 1 else "./exp_prec"
random.seed(11)
def run(lines):
    out = subprocess.run([binary], input="\n".join(lines) + "\n", capture_output=True, text=True).stdout.splitlines()
    assert len(out) == len(lines), (len(out), len(lines)); return out
def parse(line):
    w = line.split()
    if w[0] == "range": return ("range", w[1], w[2])
    if w[0] == "point": return ("point", w[1], w[1])
    return (w[0], None, None)
def D(s): return Decimal(s) if s not in ("inf", "-inf") else (Decimal("Infinity") if s == "inf" else Decimal("-Infinity"))
fails = 0; checked = 0
def fail(m):
    global fails; fails += 1
    if fails <= 12: print("FAIL:", m)
def q(x): return Decimal(x).quantize(Decimal(1).scaleb(-random.randint(0, 8)))
def true_f(fn, x):
    return {"EXP": lambda: x.exp(), "LN": lambda: x.ln(), "SQRT": lambda: x.sqrt()}[fn]()
# ---- random ranges inside the domain
cases = []
for fn in ("EXP", "LN", "SQRT"):
    for _ in range(80):
        d = random.choice([5, 15, 40, 100])
        if fn == "EXP": a = q(random.uniform(-80, 60)); b = a + q(random.uniform(0.001, 30))
        else: a = q(random.uniform(0.0005, 1000)); b = a + q(random.uniform(0.001, 5000))
        if a >= b: b = a + 1
        cases.append((fn, a, b, d))
lines = []
for fn, a, b, d in cases: lines += [f"{fn}({a} <= x::x <= {b}, {d})", f"{fn}({a}, {d})", f"{fn}({b}, {d})"]
outs = run(lines)
for i, (fn, a, b, d) in enumerate(cases):
    r, pa, pb = parse(outs[3*i]), parse(outs[3*i+1]), parse(outs[3*i+2]); checked += 1
    if r[0] == "point" and pa[1] == pb[2]: continue
    want_lo, want_hi = pa[1], pb[2]
    if r[0] != "range" or D(r[1]) != D(want_lo) or D(r[2]) != D(want_hi):
        fail(f"{fn}([{a},{b}],{d}) = {r}, wanted [{want_lo}, {want_hi}]"); continue
    getcontext().prec = d + 80
    xs = [a, b] + [a + (b - a) * Decimal(random.random()) for _ in range(30)]
    for x in xs:
        t = true_f(fn, x)
        if not (D(r[1]) <= t <= D(r[2])): fail(f"{fn}([{a},{b}],{d}) = [{r[1]}, {r[2]}] misses f({x}) = {t}"); break
# ---- domain rules and unbounded ends
dom = [
 ("LN(0 <= x::x <= 5, 20)", ("range", "-inf", None)), ("LN(-3 <= x::x <= 5, 20)", ("range", "-inf", None)), ("LN(-3 <= x::x <= -1, 20)", ("unknown", None, None)),
 ("LN(-3 <= x::x <= 0, 20)", ("inf", None, None)), ("LN(1 < x::x, 10)", ("range", "0", "inf")), ("LN(x::x > 0)", ("universal", None, None)),
 ("SQRT(-4 <= x::x <= 9, 20)", ("range", "0", "3")), ("SQRT(-9 <= x::x <= -1)", ("unknown", None, None)), ("SQRT(4 <= x::x <= 9)", ("range", "2", "3")),
 ("SQRT(x::x > 16)", ("range", "4", "inf")), ("EXP(-20000 <= x::x <= 0, 10)", ("range", None, "1")), ("EXP(20000 <= x::x <= 30000)", ("unknown", None, None)),
 ("EXP(x::x < 0, 10)", ("range", None, "1")), ("EXP(-30000 <= x::x <= -20000)", ("unknown", None, None)),
]
outs = run([e for e, _ in dom])
for (e, want), o in zip(dom, outs):
    got = parse(o); checked += 1
    ok = got[0] == want[0] and (want[1] is None or got[1] == want[1]) and (want[2] is None or got[2] == want[2])
    if not ok: fail(f"{e}: got {o!r}, wanted {want}")
print(f"{checked} range results checked, {fails} failures")
sys.exit(1 if fails else 0)
