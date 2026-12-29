#!/usr/bin/env python3
"""A Qat-to-lookups compiler (prototype) with an index ADVISOR.
 - parses a subset of Qat (quinapalus.com/qat.html): . [abc] [a-c] [!abc] @ # * ; jumbles /letters and seq/letters ; length prefixes n: n-: -n: n-m: ;
   misprint prefixes ` and ?` ; ~p  !p  p&q  p|q  (no parentheses, no digits, no > <, no equations: reported as unsupported, with what they would need)
 - plans the query as LOOKUPS in the index families that are built (F first+last, R reversed word, P position+letter, S sorted letters, T letter postings),
   fetches the candidates from the store (qat_serve), verifies each candidate against the Qat pattern, and checks the answer against an INDEPENDENT expected set
 - ADVISOR: when the best plan is poor, it evaluates families that are NOT built (hypothetically: keys computed over the word list, nothing is built) and suggests the
   ones that would cut the work, with the key definition, the rows added per word, and the candidates before and after; and it lists the string operators the keys need.
usage: qat_compile.py SERVER WORDFILE"""
import itertools, re, subprocess, sys
from collections import Counter, defaultdict

SERVER, WORDS = sys.argv[1], sys.argv[2]
words = [w.strip() for w in open(WORDS) if re.fullmatch(r"[a-z]+", w.strip()) and len(w.strip()) <= 40]
N = len(words)
VOW = set("aeiou")
LOOKUP_COST = 50          # work units: one lookup costs as much as 50 candidates (a vertex visit against reading a row, measured on these trees: 30 us against about 0.1 to 9 us)
BIG = 300                 # a plan with more work than this is a candidate for a suggestion

# ------------------------------------------------------------------ parsing
class Unsupported(Exception): pass

def parse_elements(s):
    out = []; i = 0
    while i < len(s):
        c = s[i]
        if c == "[":
            j = s.index("]", i); body = s[i+1:j]; neg = body.startswith("!"); body = body[1:] if neg else body
            letters = set(); k = 0
            while k < len(body):
                if k + 2 < len(body) and body[k+1] == "-": letters |= {chr(x) for x in range(ord(body[k]), ord(body[k+2]) + 1)}; k += 3
                else: letters.add(body[k]); k += 1
            out.append(("cls", frozenset(set("abcdefghijklmnopqrstuvwxyz") - letters if neg else letters))); i = j + 1; continue
        if c == "@": out.append(("cls", frozenset(VOW)))
        elif c == "#": out.append(("cls", frozenset(set("abcdefghijklmnopqrstuvwxyz") - VOW)))
        elif c == ".": out.append(("any",))
        elif c == "*": out.append(("star",))
        elif c in "<>": raise Unsupported("> and < (a dictionary word, or its reverse) need a join of the word table with itself on a concatenated or reversed key")
        elif c.isdigit(): raise Unsupported("digits (the same digit is the same letter) need a shape key family")
        elif c in "()": raise Unsupported("parentheses are not supported in this prototype")
        elif c.isupper(): raise Unsupported("capital letters are variables of the equation solver: a search over joins, not an index")
        elif c.isalpha(): out.append(("lit", c))
        else: raise Unsupported(f"unknown element {c!r}")
        i += 1
    return out

def parse_simple(s):
    jumble = None
    if "/" in s: s, j = s.split("/", 1); jumble = parse_elements(j)
    return {"seq": parse_elements(s), "jumble": jumble, "has_slash": jumble is not None}

def parse_query(q):
    q0 = q; lo, hi = 0, 10**9; mis = None
    m = re.match(r"^(\d*)(-?)(\d*):", q)
    if m and (m.group(1) or m.group(3)):
        a, dash, b = m.groups(); q = q[m.end():]
        if not dash: lo = hi = int(a)
        else: lo = int(a) if a else 0; hi = int(b) if b else 10**9
    if q.startswith("?`"): mis = "opt"; q = q[2:]
    elif q.startswith("`"): mis = "one"; q = q[1:]
    terms_or = []
    for alt in q.split("|"):
        ands = []
        for t in alt.split("&"):
            t = t.strip(); neg = False; rev = False
            while t[:1] in ("!", "~"):
                if t[0] == "!": neg = not neg
                else: rev = not rev
                t = t[1:]
            ands.append({"neg": neg, "rev": rev, **parse_simple(t)})
        terms_or.append(ands)
    return {"len": (lo, hi), "mis": mis, "or": terms_or, "text": q0}

# ------------------------------------------------------------------ verification (does a word match a parsed term / query)
def seq_regex(seq):
    r = ""
    for e in seq:
        if e[0] == "lit": r += re.escape(e[1])
        elif e[0] == "any": r += "."
        elif e[0] == "star": r += ".*"
        else: r += "[" + "".join(sorted(e[1])) + "]"
    return r

def term_ok(t, w):
    if t["rev"]: w = w[::-1]
    ok = True
    if t["seq"] or not t["has_slash"]:
        if not re.fullmatch(seq_regex(t["seq"]), w): ok = False
    if ok and t["jumble"] is not None:
        J = t["jumble"]
        if not t["seq"] or all(e[0] == "star" for e in t["seq"]) and t["seq"]:
            pass
        letters = Counter(e[1] for e in J if e[0] == "lit"); nany = sum(1 for e in J if e[0] == "any"); star = any(e[0] == "star" for e in J)
        if any(e[0] == "cls" for e in J): raise Unsupported("classes inside a jumble are not supported in this prototype")
        if t["seq"]:                                         # seq/letters: the letters of the word are drawn from the jumble
            avail = Counter(e[1] for e in J if e[0] == "lit")
            if nany or star: raise Unsupported("wildcards in the letters after a slash are not supported with a pattern before it")
            ok = all(Counter(w)[c] <= n for c, n in Counter(w).items() for n in [avail[c]])
        else:                                                # /letters: every listed letter is used; each . is one more letter; * allows any number more
            c = Counter(w)
            ok = all(c[l] >= n for l, n in letters.items()) and (len(w) >= len(letters and J and [e for e in J if e[0] != "star"]) if star else len(w) == len([e for e in J if e[0] != "star"]))
    return ok != t["neg"]

def mis_ok(q, w):                                           # a backquote prefix: exactly one (or at most one, with ?`) single-character element does not match
    t = q["or"][0][0]; seq = t["seq"]
    if any(e[0] == "star" for e in seq): raise Unsupported("a misprint prefix with * is not supported in this prototype")
    if len(w) != len(seq): return False
    bad = sum(1 for e, c in zip(seq, w) if not ((e[0] == "lit" and e[1] == c) or e[0] == "any" or (e[0] == "cls" and c in e[1])))
    return bad == 1 if q["mis"] == "one" else bad <= 1

def query_ok(q, w):
    if not (q["len"][0] <= len(w) <= q["len"][1]): return False
    if q["mis"]: return mis_ok(q, w)
    return any(all(term_ok(t, w) for t in ands) for ands in q["or"])

# ------------------------------------------------------------------ families: keys over the word list (built ones are served by the store; the others are evaluated hypothetically)
def sig(w): return "".join(sorted(w))
def vowelset(w): return "".join(sorted(set(w) & VOW))
def cv(w): return "".join("v" if c in VOW else "c" for c in w)
FAM = {}
def family(name, rows_of):                                   # rows_of(word) -> list of keys
    d = defaultdict(int)
    for w in words:
        for k in rows_of(w): d[k] += 1
    FAM[name] = d
family("F", lambda w: ["F" + w[0] + w[-1]])
family("R", lambda w: ["R" + w[::-1]])
family("P", lambda w: ["P" + chr(97 + i) + w[i] for i in range(min(len(w), 12))])
family("S", lambda w: ["S" + sig(w)])
family("T", lambda w: ["T" + c for c in sorted(set(w))])
# not built (hypothetical):
family("Pl", lambda w: ["p%02d" % len(w) + chr(97 + i) + w[i] for i in range(min(len(w), 12))])       # length, position, letter
family("V",  lambda w: ["V" + vowelset(w) + "%02d" % len(w)])                                          # vowels present, length
family("CV", lambda w: ["C" + cv(w)])                                                                  # consonant/vowel mask
family("Q",  lambda w: ["Q" + "".join(p) for p in itertools.combinations(sorted(set(w)), 2)])          # pairs of letters present
family("L",  lambda w: ["L%02d" % len(w) + w[0] + w[-1]])                                              # length, first, last
family("M",  lambda w: ["M" + w[:i] + "_" + w[i+1:] for i in range(len(w))])                           # the word with one position blanked (misprints)
BUILT = {"F", "R", "P", "S", "T"}
OPS = {"Pl": "LENGTH(word), CHARAT(word, i)", "V": "LENGTH(word), VOWELS(word) (the vowels present, sorted)", "CV": "CVMASK(word) (letters to c and v)",
       "Q": "PAIRS(word) (every pair of distinct letters, sorted)", "L": "LENGTH(word), LEFT(word,1), RIGHT(word,1)", "M": "BLANKAT(word, i)"}
ROWS_PER_WORD = {k: sum(d.values()) / N for k, d in FAM.items()}

def count(k, prefix=False):
    f = FAM[k[0] if k[0] in "FRPST" else None] if False else None
    return None

def fam_of(key):                                             # which family a key belongs to
    return {"F": "F", "R": "R", "P": "P", "S": "S", "T": "T", "p": "Pl", "V": "V", "C": "CV", "Q": "Q", "L": "L", "M": "M"}[key[0]]
def n_cands(kind, key):
    d = FAM[fam_of(key)]
    if kind == "E": return d.get(key, 0)
    return sum(v for k, v in d.items() if k.startswith(key))

# ------------------------------------------------------------------ planning: lookups in a set of families
def letters_of(e): return sorted(e[1]) if e[0] == "cls" else [e[1]] if e[0] == "lit" else None

def plans_for_term(t, q, fams):
    """candidate plans (lists of (kind,key)) for ONE positive term, using only the families in `fams`"""
    plans = []
    seq = t["seq"]; J = t["jumble"]; lo, hi = q["len"]
    if t["rev"] and J is None: seq = list(reversed(seq))                         # ~p: the reversed word matches p: p's elements reversed, then the reversed families apply to the word as written
    if t["neg"]: return plans
    star_at = [i for i, e in enumerate(seq) if e[0] == "star"]
    n_fixed = len([e for e in seq if e[0] != "star"])
    if seq:
        # fixed positions from the start (before the first star)
        head = seq[: star_at[0]] if star_at else seq
        tail = seq[star_at[-1] + 1:] if star_at else []
        flen = None if star_at else len(seq)
        # F: first and last letter
        if "F" in fams and head and tail or ("F" in fams and not star_at and len(seq) >= 2):
            fl = letters_of(head[0]) if head else None; ll = letters_of((tail or seq)[-1]) if (tail or seq) else None
            if fl and ll and len(fl) * len(ll) <= 30: plans.append([("E", "F" + a + b) for a in fl for b in ll])
        if "F" in fams and head and not tail and star_at:
            fl = letters_of(head[0]);
            if fl and len(fl) <= 26: plans.append([("P", "F" + a) for a in fl])
        # R: the reversed word starts with the reversed tail
        if "R" in fams and tail and all(e[0] == "lit" for e in tail): plans.append([("P", "R" + "".join(e[1] for e in reversed(tail)))])
        if "R" in fams and not star_at and seq and all(e[0] == "lit" for e in seq[-3:]): plans.append([("P", "R" + "".join(e[1] for e in reversed(seq[-3:])))])
        # P: a letter (or a small class) at a position from the start
        if "P" in fams:
            for i, e in enumerate(head[:12]):
                ls = letters_of(e)
                if ls and len(ls) <= 8: plans.append([("E", "P" + chr(97 + i) + c) for c in ls])
        # Pl: length, position, letter (needs a known length)
        if "Pl" in fams and (flen or lo == hi):
            L = flen or lo
            for i, e in enumerate(head[:12]):
                ls = letters_of(e)
                if ls and len(ls) <= 8: plans.append([("E", "p%02d" % L + chr(97 + i) + c) for c in ls])
        if "L" in fams and (flen or lo == hi):
            L = flen or lo; fl = letters_of(head[0]) if head else None; ll = letters_of((tail or seq)[-1]) if (tail or seq) else None
            if fl and ll and len(fl) * len(ll) <= 30: plans.append([("E", "L%02d" % L + a + b) for a in fl for b in ll])
        # CV: the consonant/vowel mask is fully determined
        if "CV" in fams and not star_at and seq and all(e[0] == "cls" and (e[1] <= VOW or not (e[1] & VOW)) or (e[0] == "lit") for e in seq):
            plans.append([("E", "C" + "".join("v" if (e[0] == "lit" and e[1] in VOW) or (e[0] == "cls" and e[1] <= VOW) else "c" for e in seq))])
        # T: required letters (rarest posting)
        if "T" in fams:
            req = {e[1] for e in seq if e[0] == "lit"}
            if req: plans.append([("E", "T" + min(req, key=lambda c: FAM["T"].get("T" + c, 0)))])
        if "Q" in fams:
            req = sorted({e[1] for e in seq if e[0] == "lit"})
            if len(req) >= 2:
                best = min(itertools.combinations(req, 2), key=lambda p: FAM["Q"].get("Q" + "".join(p), 0)); plans.append([("E", "Q" + "".join(best))])
    if "V" in fams:                                                                     # the vowels the word must contain (letters of the sequence, or of a /jumble)
        req = {e[1] for e in seq if e[0] == "lit"} | ({e[1] for e in J if e[0] == "lit"} if J is not None and not seq else set())
        vr = req & VOW
        if len(vr) >= 3:
            lens = [L for L in range(max(lo, 1), min(hi, 40) + 1)] if (hi - lo) <= 12 and hi < 99 else None
            sets = [set(x) | vr for r in range(0, 6 - len(vr)) for x in itertools.combinations(sorted(VOW - vr), r)]
            plans.append([("E", "V" + "".join(sorted(v)) + "%02d" % L) for v in sets for L in lens] if lens else [("P", "V" + "".join(sorted(v))) for v in sets])
    if J is not None:
        letters = Counter(e[1] for e in J if e[0] == "lit"); nany = sum(1 for e in J if e[0] == "any"); star = any(e[0] == "star" for e in J)
        if not seq:                                                               # /letters : all used
            if "S" in fams and not star and nany <= 2:
                base = "".join(sorted(letters.elements()))
                if nany == 0: plans.append([("E", "S" + base)])
                else: plans.append([("E", "S" + "".join(sorted(base + "".join(add)))) for add in sorted(set(itertools.combinations_with_replacement("abcdefghijklmnopqrstuvwxyz", nany)))])
            if "T" in fams and letters: plans.append([("E", "T" + min(letters, key=lambda c: FAM["T"].get("T" + c, 0)))])
            if "Q" in fams and len(letters) >= 2:
                best = min(itertools.combinations(sorted(letters), 2), key=lambda p: FAM["Q"].get("Q" + "".join(p), 0)); plans.append([("E", "Q" + "".join(best))])
        else:                                                                       # seq/letters : sub-anagram, letters drawn from the jumble
            avail = Counter(e[1] for e in J if e[0] == "lit")
            # F / R / P plans of the seq part already added above; S by enumerating sub-multisets when few
            if "S" in fams and all(e[0] == "star" for e in seq):
                lens = range(max(lo, 1), min(hi, sum(avail.values())) + 1)
                subs = set()
                for L in lens:
                    for comb in itertools.combinations(sorted(avail.elements()), L): subs.add("".join(comb))
                    if len(subs) > 3000: subs = None; break
                if subs is not None: plans.append([("E", "S" + s) for s in sorted(subs)])
    if lo == hi and False: pass
    return plans

def work(plan): return LOOKUP_COST * len(plan) + sum(n_cands(k, key) for k, key in plan)

def plan_query(q, fams):
    """returns (kind, lookups, work): the cheapest plan using only `fams`; kind 'scan' when none"""
    # misprint: the blanked-word family M
    if q["mis"]:
        t = q["or"][0][0]; seq = t["seq"]
        if any(e[0] == "star" for e in seq): raise Unsupported("a misprint prefix with * is not supported in this prototype")
        n = len(seq)
        if "M" in fams and q["mis"] == "one" and all(e[0] == "lit" for e in seq):
            keys = [("E", "M" + "".join(x[1] for x in seq[:i]) + "_" + "".join(x[1] for x in seq[i+1:])) for i in range(n)]
            return ("lookups", keys, work(keys))
        # a sound plan with one letter allowed to be wrong: at least one of any TWO positions is right, so the union of the lookups of two positions holds every answer
        opts = []
        for i, e in enumerate(seq):
            ls = letters_of(e)
            if not ls or len(ls) > 8: continue
            if "Pl" in fams: opts.append((i, [("E", "p%02d" % n + chr(97 + i) + c) for c in ls]))
            if "P" in fams and i < 12: opts.append((i, [("E", "P" + chr(97 + i) + c) for c in ls]))
        best = None
        for (i, pi), (j, pj) in itertools.combinations(opts, 2):
            if i != j and (best is None or work(pi + pj) < work(best)): best = pi + pj
        return ("scan", [("P", "F")], N) if best is None else ("lookups", best, work(best))
    best = None; chosen = []
    ors = []
    for ands in q["or"]:
        cand = None
        for t in ands:
            if t["neg"]: continue
            for p in plans_for_term(t, q, fams):
                if cand is None or work(p) < work(cand): cand = p
        if cand is None: return ("scan", [("P", "F")], N)                     # a term nobody can serve: all words
        ors.append(cand)
    lookups = [l for p in ors for l in p]
    return ("lookups", lookups, sum(work(p) for p in ors))

# ------------------------------------------------------------------ talking to the store
class Store:
    def __init__(self):
        self.p = subprocess.Popen([SERVER, WORDS], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        ready = self.p.stdout.readline(); assert ready.startswith("READY"), ready
    def lookup(self, kind, key):
        self.p.stdin.write(f"{kind} {key}\n"); self.p.stdin.flush()
        hdr = self.p.stdout.readline().split(); n = int(hdr[1]); ms = float(hdr[2])
        return [self.p.stdout.readline().strip() for _ in range(n)], ms

# ------------------------------------------------------------------ the test queries: (qat text, independent expected-answer function or None, note)
def rx(r): return lambda w: re.fullmatch(r, w) is not None
def ham(pattern, opt=False):
    def f(w):
        if len(w) != len(pattern): return False
        bad = sum(1 for a, b in zip(pattern, w) if a != "." and a != b)
        return bad <= 1 if opt else bad == 1
    return f
def cnt_sub(avail): return lambda w: all(Counter(w)[c] <= n for c, n in Counter(w).items() for n in [Counter(avail)[c]])
QUERIES = [
  ("l.......v", rx(r"l.......v")), ("..i[sz]e", rx(r"..i[sz]e")), ("[l-p].[m-r].[w-z]", rx(r"[l-p].[m-r].[w-z]")), ("....i[!stz]e", rx(r"....i[^stz]e")),
  ("#@#@#@#@#@#@#@", rx(r"(?:[^aeiou][aeiou]){7}")), ("*a*e*i*o*u*", rx(r".*a.*e.*i.*o.*u.*")), ("*@@@@@*", rx(r".*[aeiou]{5}.*")),
  ("x*a", rx(r"x.*a")), ("-6:x*a", lambda w: len(w) <= 6 and re.fullmatch(r"x.*a", w) is not None), ("7-9:x*a", lambda w: 7 <= len(w) <= 9 and re.fullmatch(r"x.*a", w) is not None),
  ("10-:x*a", lambda w: len(w) >= 10 and re.fullmatch(r"x.*a", w) is not None), ("*xj*", lambda w: "xj" in w), ("*j.|*j", rx(r".*j.|.*j")),
  ("/triangle", lambda w: sorted(w) == sorted("triangle")), ("/triangle.", lambda w: len(w) == 9 and all(Counter(w)[c] >= 1 for c in "triangle")),
  ("7-:*/rpoyesdif", lambda w: len(w) >= 7 and cnt_sub("rpoyesdif")(w)), ("10:q*s/squarepeginaroundhole", lambda w: len(w) == 10 and re.fullmatch(r"q.*s", w) is not None and cnt_sub("squarepeginaroundhole")(w)),
  ("/qxz*", lambda w: all(c in w for c in "qxz")), ("-8:/aeiou*", lambda w: len(w) <= 8 and all(c in w for c in "aeiou")), (".j*k*", rx(r".j.*k.*")),
  ("`bonge", ham("bonge")), ("?`str.g.ly", ham("str.g.ly", True)), ("kn*&!*s", lambda w: re.fullmatch(r"kn.*", w) is not None and not re.fullmatch(r".*s", w)),
  ("~*gni", lambda w: re.fullmatch(r".*gni", w[::-1]) is not None), ("~*ed", lambda w: re.fullmatch(r".*ed", w[::-1]) is not None),
  ("kn*&<", None), ("AA", None), ("1.1.", None), ("ace>", None),
]
# ~*ing: the reversed word matches *ing, i.e. the word starts with gni

def main():
    store = Store()
    built_hist = Counter(); suggestions = defaultdict(lambda: {"queries": [], "saved": 0, "after": []})
    bad = 0; supported = 0; total_work = 0
    print(f"{N} words; families built: " + ", ".join(f"{k} ({ROWS_PER_WORD[k]:.1f} rows/word)" for k in sorted(BUILT)))
    for text, expect in QUERIES:
        try:
            q = parse_query(text)
            kind, lookups, w0 = plan_query(q, BUILT)
            # fetch and verify
            cands = set(); ms = 0.0
            for k, key in lookups:
                got, t = store.lookup(k, key); cands.update(got); ms += t
            answers = sorted(w for w in cands if query_ok(q, w)) if kind == "lookups" else sorted(w for w in words if query_ok(q, w))
        except Unsupported as e:
            print(f"{text:30s} UNSUPPORTED: {e}"); continue
        supported += 1
        ok = "no expected function" if expect is None else ("answers correct" if answers == sorted(w for w in words if expect(w)) else "WRONG ANSWERS")
        if ok == "WRONG ANSWERS": bad += 1
        desc = f"{len(lookups)} lookup(s) {lookups[0][0]}:{lookups[0][1]!r}..." if kind == "lookups" else "scan of all words"
        print(f"{text:30s} {desc:44s} candidates {len(cands) if kind=='lookups' else N:7d} work {w0:7d} answers {len(answers):5d} {ms:7.2f} ms  [{ok}]")
        total_work += w0
        # ADVISOR
        if w0 > BIG:
            best = None
            for fam in sorted(set(FAM) - BUILT):
                k2, l2, w2 = plan_query(q, BUILT | {fam})
                if k2 == "lookups" and w2 * 4 <= w0 and any(fam_of(key) == fam for _, key in l2) and (best is None or w2 < best[2]): best = (fam, l2, w2)
            if best:
                fam, l2, w2 = best
                after = sum(n_cands(k, key) for k, key in l2)
                print(f"      SUGGEST family {fam}: rows added {ROWS_PER_WORD[fam]:.1f}/word (+{int(ROWS_PER_WORD[fam]*N):,} rows); lookups {len(l2)}, candidates {len(cands) if kind=='lookups' else N} -> {after}; work {w0} -> {w2}; needs operators: {OPS[fam]}")
                suggestions[fam]["queries"].append(text); suggestions[fam]["saved"] += w0 - w2
            else:
                print(f"      (no unbuilt family would cut the work by 4x)")
    print(f"\n{supported} supported queries, {bad} wrong answers; total work {total_work}")
    print("\nADVISOR SUMMARY (families to build, by work saved over the queries above):")
    for fam, s in sorted(suggestions.items(), key=lambda kv: -kv[1]["saved"]):
        print(f"  {fam:3s} saves {s['saved']:8d} work units over {len(s['queries'])} queries; costs {ROWS_PER_WORD[fam]:.1f} rows/word ({int(ROWS_PER_WORD[fam]*N):,} rows); needs {OPS[fam]}; serves {s['queries']}")
    sys.exit(1 if bad else 0)
main()
