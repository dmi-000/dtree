#!/usr/bin/env python3
"""The optional dialect argument of REGEX_REPLACE / REGEX_ALL, against the system sed (BRE, ERE) and Python (ECMAScript) as independent implementations.
Patterns are chosen without alternation, so leftmost-longest (sed) and leftmost-first (the engine, as JavaScript) give the same match."""
import random, re, subprocess, sys
binary = sys.argv[1] if len(sys.argv) > 1 else "./exp_str_bp4"
random.seed(5)
words = [w.strip() for w in open("/usr/share/dict/words") if re.fullmatch(r"[a-z]+", w.strip())]
sample = random.sample(words, 300) + ["a+b", "aa", "abab", "mississippi", "queue"]
def q(s): return "'" + s.replace("\\", "\\\\").replace("'", "\\'") + "'"
def engine(expr_fmt):
    lines = [expr_fmt % q(w) for w in sample]
    out = subprocess.run([binary], input=("\n".join(lines) + "\n").encode(), capture_output=True).stdout.decode().splitlines()
    res = []
    for l in out:
        k, *h = l.split()
        res.append(None if k == "unknown" else bytes.fromhex(h[0]).decode("latin1") if h and h[0] != "." else "")
    return res
def sed(flag, script):
    return subprocess.run(["sed"] + ([flag] if flag else []) + ["-e", script], input="\n".join(sample).encode(), capture_output=True).stdout.decode().split("\n")[:len(sample)]
fails = 0
def compare(name, got, want):
    global fails; bad = [(w, g, x) for w, g, x in zip(sample, got, want) if g != x]; fails += len(bad)
    print(f"{name:60s} {len(sample) - len(bad)}/{len(sample)} equal" + (f"   first difference {bad[0]}" if bad else ""))
# (name, engine expression with %s for the word, sed flag, sed script, python function)
tests = [
 ("extended  (.)\\1 -> X",      "REGEX_REPLACE(%s, '(.)\\\\1', 'X', 'extended')",         "-E", r"s/(.)\1/X/g"),
 ("extended  [aeiou]+ -> V",   "REGEX_REPLACE(%s, '[aeiou]+', 'V', 'extended')",         "-E", r"s/[aeiou]+/V/g"),
 ("extended  (.)(.) -> $2$1",  "REGEX_REPLACE(%s, '(.)(.)', '$2$1', 'extended')",        "-E", r"s/(.)(.)/\2\1/g"),
 ("basic     \\(.\\)\\1 -> X", "REGEX_REPLACE(%s, '\\\\(.\\\\)\\\\1', 'X', 'basic')",    "",   r"s/\(.\)\1/X/g"),
 ("basic     [aeiou]\\{2,\\} -> V", "REGEX_REPLACE(%s, '[aeiou]\\\\{2,\\\\}', 'V', 'basic')", "", r"s/[aeiou]\{2,\}/V/g"),
 ("basic     a+ is a LITERAL plus", "REGEX_REPLACE(%s, 'a+', 'X', 'basic')",                "",   r"s/a+/X/g"),
 ("egrep     (a|e)s -> Y",     "REGEX_REPLACE(%s, '(a|e)s', 'Y', 'egrep')",              "-E", r"s/(a|e)s/Y/g"),
]
for name, expr, flag, script in tests:
    compare(name, engine(expr), sed(flag, script))
# the default dialect against Python re (ECMAScript patterns), and the same pattern in two dialects giving different answers
def py(pat, fmt): return [re.sub(pat, fmt, w) for w in sample]
compare("default   a+ -> X (a run of a's)", engine("REGEX_REPLACE(%s, 'a+', 'X')"), py(r"a+", "X"))
compare("ecmascript (named) a+ -> X", engine("REGEX_REPLACE(%s, 'a+', 'X', 'ecmascript')"), py(r"a+", "X"))
compare("default   lookahead (.)(?=.*\\1) -> [1]", engine("REGEX_REPLACE(%s, '(.)(?=.*\\\\1)', '[$1]')"), py(r"(.)(?=.*\1)", r"[\1]"))
unk = engine("REGEX_REPLACE(%s, 'a', 'b', 'klingon')"); print(f"{'unknown dialect':60s} all unknown: {all(x is None for x in unk)}"); fails += not all(x is None for x in unk)
print(f"{fails} differences")
sys.exit(1 if fails else 0)
