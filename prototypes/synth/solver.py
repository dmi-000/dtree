#!/usr/bin/env python3
"""Rewrite solver: turn a conjunct `lhs op constant` whose lhs is a function of ONE bare column into a predicate on that column, by SOLVING, not sampling.
Solved forms:  (1) affine  a*x + b  op  k  (a, b exact rationals; the operator flips when a < 0; a = 0 is a constant truth value)   -> column op' (k - b)/a
               (2) LEFT(x, n) = 'k'  -> x = k (len(k) < n: the string is shorter than n and equals k),  x >= k AND x < succ(k) (len(k) = n: the prefix range),  never (len(k) > n)
Declined, with a reason (never guessed): two columns, a nonlinear function, a function with no solved form, a bound that is not a terminating decimal (the engine cannot write 1/3 exactly), LEFT with an inequality.
`solve(lhs_text, op, const)` returns ("rewrite", [(col_text, op, const)]) | ("always",) | ("never",) | ("declined", reason).  Strings are compared bytewise: ASCII assumed (checked)."""
import re
from fractions import Fraction
TOK = re.compile(r"\s*(?:(\d+\.?\d*|\.\d+)|([A-Za-z_]\w*)|('(?:[^'\\]|\\.)*')|(.))")
def tokenize(s):
    out = []; pos = 0
    while pos < len(s):
        m = TOK.match(s, pos)
        if not m or m.end() == pos: raise ValueError("cannot tokenize at %d: %r" % (pos, s[pos:pos+10]))
        pos = m.end()
        if m.group(1): out.append(("num", Fraction(m.group(1))))
        elif m.group(2): out.append(("id", m.group(2)))
        elif m.group(3): out.append(("str", m.group(3)[1:-1].replace("\\'", "'").replace("\\\\", "\\")))
        elif m.group(4).strip(): out.append(("p", m.group(4)))
    return out
class P:
    def __init__(self, toks): self.t = toks; self.i = 0
    def peek(self): return self.t[self.i] if self.i < len(self.t) else (None, None)
    def eat(self, v=None):
        k = self.t[self.i]; self.i += 1
        if v is not None and k[1] != v: raise ValueError("expected %s got %s" % (v, k))
        return k
    def expr(self):
        l = self.term()
        while self.peek() in (("p", "+"), ("p", "-")): op = self.eat()[1]; l = ("bin", op, l, self.term())
        return l
    def term(self):
        l = self.unary()
        while self.peek() in (("p", "*"), ("p", "/")): op = self.eat()[1]; l = ("bin", op, l, self.unary())
        return l
    def unary(self):
        if self.peek() == ("p", "-"): self.eat(); return ("neg", self.unary())
        return self.atom()
    def atom(self):
        k, v = self.peek()
        if k == "num": self.eat(); return ("num", v)
        if k == "str": self.eat(); return ("str", v)
        if k == "p" and v == "(": self.eat(); e = self.expr(); self.eat(")"); return e
        if k == "id":
            self.eat()
            if self.peek() == ("p", "("):
                self.eat("("); args = []
                if self.peek() != ("p", ")"):
                    args.append(self.expr())
                    while self.peek() == ("p", ","): self.eat(","); args.append(self.expr())
                self.eat(")")
                if v == "column" and len(args) == 1 and args[0][0] == "num": return ("col", int(args[0][1]))
                return ("call", v.upper(), args)
        raise ValueError("unexpected %s" % ((k, v),))
def parse(s):
    p = P(tokenize(s)); e = p.expr()
    if p.i != len(p.t): raise ValueError("trailing input")
    return e
def affine(e):
    """(col, a, b) with e = a*col + b, col None for a constant; None if not affine in one column (reason in the second item)"""
    k = e[0]
    if k == "num": return (None, Fraction(0), e[1]), None
    if k == "col": return (e[1], Fraction(1), Fraction(0)), None
    if k == "neg":
        r, why = affine(e[1]); return (None if r is None else (r[0], -r[1], -r[2])), why
    if k == "bin":
        l, w1 = affine(e[2]); r, w2 = affine(e[3])
        if l is None or r is None: return None, w1 or w2
        op = e[1]
        if op in "+-":
            if l[0] is not None and r[0] is not None and l[0] != r[0]: return None, "two columns"
            sg = 1 if op == "+" else -1; col = l[0] if l[0] is not None else r[0]
            return (col, l[1] + sg * r[1], l[2] + sg * r[2]), None
        if op == "*":
            if l[0] is not None and r[0] is not None:
                return None, "two columns" if l[0] != r[0] else "nonlinear (column times column)"
            c, o = (l, r) if l[0] is None else (r, l)
            return (o[0], c[2] * o[1], c[2] * o[2]), None
        if op == "/":
            if r[0] is not None: return None, "division by a column"
            if r[2] == 0: return None, "division by zero"
            return (l[0], l[1] / r[2], l[2] / r[2]), None
    return None, "no solved form for " + (e[1] if k == "call" else k)
FLIP = {"=": "=", ">": "<", "<": ">", ">=": "<=", "<=": ">="}
CMP = {"=": lambda a, b: a == b, ">": lambda a, b: a > b, "<": lambda a, b: a < b, ">=": lambda a, b: a >= b, "<=": lambda a, b: a <= b}
def decimal(q):
    """exact decimal text of a Fraction, or None when it does not terminate"""
    d = q.denominator
    for p in (2, 5):
        while d % p == 0: d //= p
    if d != 1: return None
    n, den = q.numerator, q.denominator; k = 0
    while (10 ** k) % den != 0: k += 1
    s = str(abs(n) * (10 ** k // den)).rjust(k + 1, "0")
    txt = s[:-k] + "." + s[-k:] if k else s
    if "." in txt: txt = txt.rstrip("0").rstrip(".")
    return ("-" if q < 0 else "") + txt
def succ(k):
    b = bytearray(k.encode("latin1"))
    while b and b[-1] == 0xff: b.pop()
    if not b: return None
    b[-1] += 1; return b.decode("latin1")
def solve(lhs_text, op, const):
    try: e = parse(lhs_text)
    except ValueError as x: return ("declined", "unparseable: %s" % x)
    if e[0] == "call" and e[1] == "LEFT" and len(e[2]) == 2 and e[2][0][0] == "col" and e[2][1][0] == "num":
        n = e[2][1][1]; c = "column(%d)" % e[2][0][1]
        if n.denominator != 1 or n < 1: return ("declined", "LEFT with a non-positive or fractional length")
        if op != "=" or not isinstance(const, str): return ("declined", "LEFT solved for equality with a string only")
        if not all(ord(ch) < 128 for ch in const): return ("declined", "non-ASCII (bytewise order assumed)")
        if len(const) > n: return ("never",)
        if len(const) < n: return ("rewrite", [(c, "=", const)])
        s = succ(const)
        return ("rewrite", [(c, ">=", const)] + ([(c, "<", s)] if s is not None else []))
    r, why = affine(e)
    if r is None: return ("declined", why)
    col, a, b = r
    if col is None: return ("always",) if CMP[op](b, Fraction(const)) else ("never",)
    if a == 0: return ("always",) if CMP[op](b, Fraction(const)) else ("never",)
    bound = (Fraction(const) - b) / a; txt = decimal(bound)
    if txt is None: return ("declined", "the bound %s is not a terminating decimal" % bound)
    return ("rewrite", [("column(%d)" % col, FLIP[op] if a < 0 else op, Fraction(txt))])
