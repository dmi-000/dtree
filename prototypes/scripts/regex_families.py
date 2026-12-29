#!/usr/bin/env python3
"""Families defined with regex substitution WITH CAPTURES, built by the engine over all words, compared with Python:
  G  first and last letter by REGEX_REPLACE with groups          == the F family's keys
  U  distinct letters by a regex generator REGEX_ALL              == the T family's keys
  H  overlapping trigrams by REGEX_ALL with a lookahead capture   == Python trigrams (counted once per word: the store lists an identical row once)
  Z  runs of equal letters squeezed by a BACKREFERENCE            == Python re.sub
  X  first letter moved to the end (groups reordered)             == Python slicing"""
import re, subprocess, sys
from collections import Counter
server = sys.argv[1]; wordfile = "/usr/share/dict/words"
words = [w.strip() for w in open(wordfile) if re.fullmatch(r"[a-z]+", w.strip()) and len(w.strip()) <= 40]
defs = {
 "G": "CONCAT(REGEX_REPLACE(column(0),'^(.).*','$1'),REGEX_REPLACE(column(0),'^.*(.)$','$1'))",
 "U": "*REGEX_ALL(UNIQ(SORTCHARS(column(0))),'.',0)",
 "H": "*REGEX_ALL(column(0),'(?=(...))',1)",
 "Z": "REGEX_REPLACE(column(0),'(.)\\\\1+','$1')",
 "X": "REGEX_REPLACE(column(0),'^(.)(.*)$','$2$1')",
}
want = {
 "G": Counter(w[0] + w[-1] for w in words),
 "U": Counter(c for w in words for c in sorted(set(w))),
 "H": Counter(g for w in words for g in {w[i:i+3] for i in range(len(w) - 2)}),      # distinct per word: identical rows are stored once
 "Z": Counter(re.sub(r"(.)\1+", r"\1", w) for w in words),
 "X": Counter(w[1:] + w[0] for w in words),
}
p = subprocess.Popen([server, wordfile] + [f"{t}={e}" for t, e in defs.items()], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
ready = p.stdout.readline().split(); print("rows built:", ready[2], "in", ready[3], "s")
bad = 0
for tag in defs:
    p.stdin.write(f"C {tag}\n"); p.stdin.flush(); n = int(p.stdout.readline().split()[1]); got = {}
    for _ in range(n):
        k, c = p.stdout.readline().rstrip("\n").rsplit(" ", 1); got[k[1:]] = int(c)
    ok = got == dict(want[tag]); bad += not ok
    print(f"  {tag}: {len(got):,} keys, {sum(got.values()):,} rows, equal to Python: {ok}")
    if not ok:
        diff = [(k, got.get(k), want[tag].get(k)) for k in set(got) | set(want[tag]) if got.get(k) != want[tag].get(k)][:5]; print("     first differences (key, engine, python):", diff)
p.stdin.close(); p.wait(); sys.exit(1 if bad else 0)
