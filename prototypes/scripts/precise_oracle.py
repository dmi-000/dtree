#!/usr/bin/env python3
"""Checks PI, EXP, LN, SQRT with a digits argument (results are ranges) against independent oracles:
  - Python's decimal module (its own arbitrary-precision exp, ln, sqrt) at digits+80 digits,
  - pi by Machin's formula in big integers (a different algorithm from Boost's constant).
Checks: the range holds the true value; its width is at most 2 units in the last place (1 typically); a single value only when exact;
a finer precision gives a range inside the coarser one (refinement); the unknown and infinity cases.
usage: precise_oracle.py BINARY   (BINARY reads one expression per line and prints: range LO HI | point V | inf | unknown)"""
import random, subprocess, sys
from decimal import Decimal, getcontext
binary = sys.argv[1] if len(sys.argv) > 1 else "./exp_prec"
random.seed(7)
DIGITS = [5, 15, 30, 60, 120, 250]

def run(lines):
    out = subprocess.run([binary], input="\n".join(lines) + "\n", capture_output=True, text=True).stdout.splitlines()
    assert len(out) == len(lines), (len(out), len(lines))
    return out

def parse(line):
    w = line.split()
    if w[0] == "range": return ("range", Decimal(w[1]), Decimal(w[2]))
    if w[0] == "point": return ("point", Decimal(w[1]), Decimal(w[1]))
    return (w[0], None, None)

def machin_pi(digits):
    scale = 10 ** (digits + 20)
    def arctan_inv(x):
        total = term = scale // x; x2 = x * x; n = 1; sign = 1
        while term:
            term //= x2; n += 2; sign = -sign; total += sign * (term // n)
        return total
    return Decimal(16 * arctan_inv(5) - 4 * arctan_inv(239)) / Decimal(scale)

def xs_for(fn, n):
    out = []
    for _ in range(n):
        k = random.random()
        if fn == "EXP": x = Decimal(random.uniform(-60, 60)).quantize(Decimal(1).scaleb(-random.randint(0, 12)))
        elif fn == "LN": x = (Decimal(random.uniform(0.0001, 10 ** random.randint(0, 9))) ).quantize(Decimal(1).scaleb(-random.randint(0, 12)))
        else: x = (Decimal(random.uniform(0.0001, 10 ** random.randint(0, 9)))).quantize(Decimal(1).scaleb(-random.randint(0, 12)))
        if x == 0 or (fn == "LN" and x <= 0): x = Decimal(2)
        out.append(x)
    return out

fails = 0
def fail(msg):
    global fails; fails += 1
    if fails <= 15: print("FAIL:", msg)

checked = 0; widths = {}
# --- PI
getcontext().prec = 1100
P = machin_pi(1000)
for d in [1, 5, 15, 50, 120, 300]:
    kind, lo, hi = parse(run([f"PI({d})"])[0]); checked += 1
    if kind != "range" or not (lo <= P <= hi): fail(f"PI({d}) does not hold pi: {lo} {hi}")
    else: widths.setdefault("PI", []).append(float((hi - lo) / Decimal(10) ** (P.adjusted() - d + 1)))
# --- EXP, LN, SQRT
for fn, n in (("EXP", 120), ("LN", 120), ("SQRT", 120)):
    xs = xs_for(fn, n)
    lines = [f"{fn}({x}, {d})" for x in xs for d in DIGITS]
    outs = run(lines)
    for i, x in enumerate(xs):
        prev = None
        for j, d in enumerate(DIGITS):
            kind, lo, hi = parse(outs[i * len(DIGITS) + j]); checked += 1
            getcontext().prec = d + 80
            true = {"EXP": lambda: x.exp(), "LN": lambda: x.ln(), "SQRT": lambda: x.sqrt()}[fn]()
            if kind == "unknown": fail(f"{fn}({x},{d}) unknown"); continue
            if not (lo <= true <= hi): fail(f"{fn}({x},{d}) range [{lo}, {hi}] does not hold the true value {true}"); continue
            ulp = Decimal(10) ** (true.adjusted() - d + 1) if true != 0 else Decimal(1)
            w = (hi - lo) / ulp; widths.setdefault(fn, []).append(float(w))
            if w > 2: fail(f"{fn}({x},{d}) is {w} ulps wide")
            if prev and not (prev[0] <= lo and hi <= prev[1]): fail(f"{fn}({x}): precision {d} is not inside precision {DIGITS[j-1]}")
            prev = (lo, hi)
# --- exact and special cases
for expr, want in [("EXP(0)", ("point", 1)), ("LN(1)", ("point", 0)), ("SQRT(4)", ("point", 2)), ("SQRT(0.25)", ("point", Decimal("0.5"))),
                   ("SQRT(144, 50)", ("point", 12)), ("LN(0)", ("inf", None)), ("LN(-1)", ("unknown", None)), ("SQRT(-4)", ("unknown", None)),
                   ("EXP(20000)", ("unknown", None)), ("PI(301)", ("unknown", None)), ("EXP(1,0)", ("unknown", None)), ("EXP(1,2.5)", ("unknown", None))]:
    kind, lo, hi = parse(run([expr])[0]); checked += 1
    if kind != want[0] or (want[1] is not None and lo != want[1]): fail(f"{expr}: got {kind} {lo}, wanted {want}")
print(f"{checked} results checked, {fails} failures")
for k, v in widths.items(): print(f"  {k}: width in units of the last place: median {sorted(v)[len(v)//2]:.2f}, max {max(v):.2f}, {len(v)} values")
sys.exit(1 if fails else 0)
