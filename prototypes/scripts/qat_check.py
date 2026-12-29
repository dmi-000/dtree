import re, sys, os
from collections import Counter
words = [w.strip() for w in open('/usr/share/dict/words') if re.fullmatch(r'[a-z]+', w.strip()) and len(w.strip()) <= 40]
def cc(a, b): return all(a[k] >= v for k, v in b.items())          # a contains b
exp = {
 "Q1": lambda w: re.fullmatch(r'l.......v', w), "Q2": lambda w: re.fullmatch(r'..i[sz]e', w), "Q3": lambda w: re.fullmatch(r'x.*a', w),
 "Q4": lambda w: 'xj' in w, "Q5": lambda w: re.fullmatch(r'.j.*k.*', w),
 "Q6": lambda w: sorted(w) == sorted('triangle'),
 "Q7": lambda w: len(w) == 9 and cc(Counter(w), Counter('triangle')),
 "Q8": lambda w: len(w) >= 7 and cc(Counter('rpoyesdif'), Counter(w)),
 "Q9": lambda w: all(c in w for c in 'qxz'),
 "Q10": lambda w: len(w) <= 8 and all(c in w for c in 'aeiou'),
}
bad = 0; checked = 0
for q, f in exp.items():
    want = sorted(w for w in words if f(w))
    for prefix in ("base_", "derived_", "idx_"):
        p = f"qat_out/{prefix}{q}.txt"
        if not os.path.exists(p): continue
        got = sorted(l.strip() for l in open(p) if l.strip()); checked += 1
        ok = got == want
        if not ok: bad += 1; print(f"MISMATCH {prefix}{q}: got {len(got)} wanted {len(want)}; only-got {sorted(set(got)-set(want))[:5]} only-want {sorted(set(want)-set(got))[:5]}")
    print(q, len(want), "answers expected; sample", want[:4])
print(f"{checked} answer sets checked against brute force, {bad} mismatches")
