#!/usr/bin/env python3
"""Set-valued generators (CHARS POSCHARS NGRAMS COMBOS BLANKS), the broadcasting CONCAT, REGEX_REPLACE and REGEX_ALL (regex with captures), against Python (itertools and re) as the independent implementation.
usage: gen_oracle.py DRIVER  (reads expressions, prints: pack HEX... | point HEX | unknown)"""
import itertools, random, re, subprocess, sys
binary = sys.argv[1] if len(sys.argv) > 1 else "./exp_str_bp4"
random.seed(31)
words = [w.strip() for w in open("/usr/share/dict/words") if re.fullmatch(r"[a-z]+", w.strip())]
sample = random.sample(words, 250) + ["a", "ab", "aa", "aabbbc", "bookkeeper", "mississippi", "queue", "rhythm", "banana", "zzz"]
def q(s): return "'" + s.replace("\\", "\\\\").replace("'", "\\'") + "'"          # the engine's string literal escaping
def run(lines):
    out = subprocess.run([binary], input=("\n".join(lines) + "\n").encode(), capture_output=True).stdout.decode().splitlines(); assert len(out) == len(lines), (len(out), len(lines)); return out
def parse(l):
    w = l.split(); dec = lambda h: "" if h == "." else bytes.fromhex(h).decode("latin1")
    return (w[0], [dec(h) for h in w[1:]])
fails = 0; checked = 0
def check(expr, want, got_line):
    global fails, checked; checked += 1
    kind, items = parse(got_line)
    if not want: ok = kind == "unknown"
    elif kind == "pack": ok = items == want
    elif kind == "point": ok = len(want) == 1 and items == want
    else: ok = False
    if not ok:
        fails += 1
        if fails <= 12: print("FAIL:", expr, "->", got_line[:100], " wanted", want[:6])
cases = []
for w in sample:
    cases += [(f"CHARS({q(w)})", list(w)), (f"POSCHARS({q(w)})", [f"{i+1}:{c}" for i, c in enumerate(w)]),
              (f"NGRAMS({q(w)}, 2)", [w[i:i+2] for i in range(len(w) - 1)]), (f"NGRAMS({q(w)}, 3)", [w[i:i+3] for i in range(len(w) - 2)]),
              (f"BLANKS({q(w)})", [w[:i] + "_" + w[i+1:] for i in range(len(w))]),
              (f"COMBOS(UNIQ(SORTCHARS({q(w)})), 2)", ["".join(c) for c in itertools.combinations(sorted(set(w)), 2)]),
              (f"CONCAT('p', NUMERIC_TO_STRING(LENGTH({q(w)})), '|', POSCHARS({q(w)}))", [f"p{len(w)}|{i+1}:{c}" for i, c in enumerate(w)]),
              (f"CONCAT('T', CHARS(UNIQ(SORTCHARS({q(w)}))))", ["T" + c for c in sorted(set(w))])]
    # regex with captures (Python re as the oracle; the engine's ECMAScript $n is Python's \n)
    for pat, fmt, pyfmt in [(r"(.)\1+", "$1", r"\1"), (r"^(.).*(.)$", "$2$1", r"\2\1"), (r"[aeiou]+", "V", "V"), (r"([^aeiou])([aeiou])", "$2$1", r"\2\1"), (r"^(.)(.*)$", "$2$1", r"\2\1")]:
        cases.append((f"REGEX_REPLACE({q(w)}, {q(pat)}, {q(fmt)})", [re.sub(pat, pyfmt, w)]))
    for pat, g in [(r"(.)\1", 1), (r"[aeiou]+", 0), (r"(?=(...))", 1), (r"([^aeiou]+)", 1), (r"(.)(?=.*\1)", 1)]:
        cases.append((f"REGEX_ALL({q(w)}, {q(pat)}, {g})", [m.group(g) for m in re.finditer(pat, w)]))
outs = run([e for e, _ in cases])
for (e, want), o in zip(cases, outs): check(e, want, o)
# edge cases
for e, want in [("CHARS('')", []), ("NGRAMS('ab', 3)", []), ("COMBOS('ab', 3)", []), ("REGEX_REPLACE('abc', '(', 'x')", []), ("REGEX_ALL('abc', '(x)', 1)", []), ("REGEX_ALL('abc', 'b', 2)", [])]:
    check(e, want, run([e])[0])
print(f"{checked} results checked, {fails} failures")
sys.exit(1 if fails else 0)
