#!/usr/bin/env python3
"""LEFT(s,n) and SUBSTR(s,i,n) on points and over RANGES, against Python bytes slicing (an independent implementation).
Points: equal to the slice. Ranges [a,b] of byte order (strings of arbitrary bytes 1..255, quotes and backslashes included):
  - the answer holds LEFT/SUBSTR of every sampled string s with a <= s <= b;
  - LEFT of a range is exactly [LEFT(a), LEFT(b)];
  - SUBSTR over a range with a common prefix of k bytes: a constant when the substring lies inside the prefix, [rest of prefix + LEFT(suffix_a), rest of prefix + LEFT(suffix_b)]
    when it starts at or inside the prefix, and the universal range when it starts beyond it.
usage: string_oracle.py BINARY   (reads one expression per line as raw bytes; see exp_str.cpp)"""
import random, subprocess, sys
binary = sys.argv[1] if len(sys.argv) > 1 else "./exp_str"
random.seed(23)
ALPHA = [c for c in range(1, 256) if c not in (10,)]
SMALL = [0x61, 0x62, 0x63, 0x7a, 0x27, 0x5c, 0x20, 0xff, 0x01, 0x80]          # a, b, c, z, quote, backslash, space, 0xff, 0x01, 0x80
def lit(b):
    out = b"'"
    for c in b:
        if c in (0x27, 0x5c): out += b"\\"
        out += bytes([c])
    return out + b"'"
def run(lines):
    data = b"\n".join(lines) + b"\n"
    out = subprocess.run([binary], input=data, capture_output=True).stdout.decode().splitlines()
    assert len(out) == len(lines), (len(out), len(lines)); return out
def parse(line):
    w = line.split()
    def h(x): return None if x == "-" else (b"" if x == "." else bytes.fromhex(x))
    if w[0] == "point": return ("point", h(w[1]), h(w[1]))
    if w[0] == "range": return ("range", h(w[1]), h(w[2]))
    return (w[0], None, None)
def rs(n=6, alpha=SMALL): return bytes(random.choice(alpha) for _ in range(random.randint(0, n)))
fails = 0; checked = 0
def fail(m):
    global fails; fails += 1
    if fails <= 12: print("FAIL:", m)
def sub(s, i, n): return s[i-1:i-1+n]
# ---- points
cases = []
for _ in range(400):
    s = rs(10, ALPHA if random.random() < 0.4 else SMALL); i = random.randint(1, 8); n = random.randint(0, 8)
    cases.append(("LEFT", s, None, n)); cases.append(("SUBSTR", s, i, n))
lines = []
for f, s, i, n in cases:
    lines.append((b"LEFT(" + lit(s) + b", %d)" % n) if f == "LEFT" else (b"SUBSTR(" + lit(s) + b", %d, %d)" % (i, n)))
outs = run(lines)
for (f, s, i, n), o in zip(cases, outs):
    got = parse(o); checked += 1
    want = s[:n] if f == "LEFT" else sub(s, i, n)
    if s == b"": want = b""
    if got[0] != "point" or got[1] != want: fail(f"point {f}({s!r},{i},{n}) = {o}, wanted {want!r}")
# ---- ranges
cases = []
for _ in range(600):
    p = rs(4); ta, tb = sorted([rs(5), rs(5)]); a, b = p + ta, p + tb
    if a == b: b = b + bytes([random.choice(SMALL)])
    if a > b: a, b = b, a
    if a == b or a == b"" : continue
    k = 0
    while k < len(a) and k < len(b) and a[k] == b[k]: k += 1
    cases.append((a, b, k, random.randint(1, 7), random.randint(0, 7)))
lines = []
for a, b, k, i, n in cases:
    rng = lit(a) + b" <= x::x <= " + lit(b)
    lines += [b"LEFT(" + rng + b", %d)" % n, b"SUBSTR(" + rng + b", %d, %d)" % (i, n)]
outs = run(lines)
for idx, (a, b, k, i, n) in enumerate(cases):
    for which, o in (("LEFT", outs[2*idx]), ("SUBSTR", outs[2*idx+1])):
        got = parse(o); checked += 1
        # samples between a and b
        samples = [a, b]; tries = 0
        while len(samples) < 40 and tries < 4000:
            tries += 1
            s = a[:random.randint(0, len(a))] + rs(4) if random.random() < 0.5 else b[:random.randint(0, len(b))] + rs(4)
            if a <= s <= b: samples.append(s)
        truth = [s[:n] if which == "LEFT" else sub(s, i, n) for s in samples]
        if got[0] in ("universal", "unknown"):
            if which == "LEFT": fail(f"LEFT[{a!r},{b!r}],{n}) answered {got[0]}")
            elif i - 1 <= k and not (i - 1 + n <= k): fail(f"SUBSTR({a!r}..{b!r},{i},{n}) answered {got[0]} but starts inside the common prefix {k}")
            continue
        lo, hi = got[1], got[2]
        if lo is None: lo = b""                                  # an empty low end is the engine's unbounded end: the same strings
        for t in truth:
            if (lo is not None and t < lo) or (hi is not None and t > hi): fail(f"{which}({a!r}..{b!r},{i},{n}) = [{lo!r},{hi!r}] misses {t!r} (from a string between them)"); break
        if which == "LEFT" and (lo != a[:n] or hi != b[:n]): fail(f"LEFT({a!r}..{b!r},{n}) = [{lo!r},{hi!r}], wanted [{a[:n]!r},{b[:n]!r}]")
        if which == "SUBSTR":
            s0 = i - 1
            if s0 + n <= k:
                if got[0] != "point" or lo != a[s0:s0+n]: fail(f"SUBSTR({a!r}..{b!r},{i},{n}) = {o}, wanted the constant {a[s0:s0+n]!r}")
            elif s0 <= k:
                head = a[s0:k]; m = n - (k - s0)
                if lo != head + a[k:k+m] or hi != head + b[k:k+m]: fail(f"SUBSTR({a!r}..{b!r},{i},{n}) = [{lo!r},{hi!r}], wanted [{head + a[k:k+m]!r},{head + b[k:k+m]!r}]")
            else: fail(f"SUBSTR({a!r}..{b!r},{i},{n}) starts beyond the prefix {k} and answered {o}")
print(f"{checked} results checked, {fails} failures")
sys.exit(1 if fails else 0)
