#!/usr/bin/env python3
"""Deterministic synthetic table (seed 7), 100,000 rows -> table.csv. Columns (type): 0 id n, 1 name s, 2 day n, 3 code s, 4 price n, 5 qty n, 6 zip s, 7 cat s.
name: Zipf-skewed surnames in mixed case ('Smith' 70%, 'SMITH' 10%, 'smith' 20%); day: 0..3649; code 'AB-1234-X' (last letter skewed: X 5%); zip: 100 three-digit clusters + 2 digits."""
import random
rng = random.Random(7)
N = 100000
words = sorted({w.strip().lower() for w in open("/usr/share/dict/words") if w.strip().isalpha() and 3 <= len(w.strip()) <= 9})
rng.shuffle(words)
names = ["smith", "jones", "brown", "taylor", "wilson"] + [w for w in words if w not in ("smith", "jones", "brown", "taylor", "wilson")][:2995]
weights = [1.0 / (i + 1) for i in range(len(names))]
prefixes = sorted(rng.sample(range(100, 1000), 99) + [941])
def case(n):
    r = rng.random(); return n.capitalize() if r < 0.7 else n.upper() if r < 0.8 else n
with open("table.csv", "w") as f:
    for i in range(N):
        name = case(rng.choices(names, weights)[0])
        code = rng.choice("ABCDEFGHIJKLMNOPQRSTUVWXYZ") + rng.choice("ABCDEFGHIJKLMNOPQRSTUVWXYZ") + "-%04d-" % rng.randrange(10000) + rng.choices("XYZW", [5, 25, 35, 35])[0]
        zip_ = "%03d%02d" % (rng.choice(prefixes), rng.randrange(100))
        f.write(",".join(map(str, [i, name, rng.randrange(3650), code, rng.randrange(1, 501), rng.randrange(1, 101), zip_, "c%d" % rng.randrange(8)])) + "\n")
