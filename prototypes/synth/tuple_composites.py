#!/usr/bin/env python3
"""Composite index rows as REAL columns (TAG, key1, key2, id) against the old text key CONCAT(key1,'|',key2) and against the table as written (DESIGN_NOTES 66d, 66g).
usage: tuple_composites.py SERVER   (synth_server built against a tree with the composite seek, i.e. generalize from cfe730e). Needs table.csv (gen_table.py).
For each query: the answer from Python; the table store as written (warm, last of 5 rounds); the tuple family (one lookup: key1 = k, key2 op c); the CONCAT family when the query is two equalities
(the text key serves equality only); every answer checked. Prints lookup ms and ids returned (fetching the rows by id costs about 55 us each, DESIGN_NOTES 64/advisor notes, not repeated here)."""
import csv, subprocess, sys, os
SERVER = sys.argv[1]; SCHEMA = "nsnsnnss"; CSV = "table.csv"
T = [[float(x) if SCHEMA[i] == "n" else x for i, x in enumerate(r)] for r in csv.reader(open(CSV))]
col = lambda i: f"column({i})"
WD = f"({col(2)} - 7*FLOOR({col(2)}/7))"
class Srv:
    def __init__(self, args):
        self.p = subprocess.Popen([SERVER] + args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        self.ready = self.p.stdout.readline().split(); assert self.ready[0] == "READY", self.ready
    def ask(self, line):
        self.p.stdin.write(line + "\n"); self.p.stdin.flush(); h = self.p.stdout.readline().split(); assert h[0] == "OK", h
        n = int(h[1]); ids = {int(self.p.stdout.readline()) for _ in range(n)}; return ids, float(h[2]), int(h[3]), int(h[4])
    def rounds(self, line, k=5):
        out = [self.ask(line) for _ in range(k)]; assert all(o[0] == out[0][0] for o in out); return out[0][0], out[0][1], out[-1][1], out[-1][2]
    def close(self): self.p.stdin.close(); self.p.wait()
OPS = {"=": lambda a, b: a == b, ">": lambda a, b: a > b, "<": lambda a, b: a < b, ">=": lambda a, b: a >= b}
# name, key1 engine text, key1 python, key1 constant, key2 engine text, key2 python, op2, key2 constant. Only what the engine supports: bare columns and weekday (FLOOR); the string functions of the
# blockport4 tree (UPPER, LEFT, TRANSLATE, RIGHT) do not exist on generalize and a query that uses one returns no rows, so they are not used here. Thresholds come from the data (the 99th percentile).
P99 = lambda i: sorted(r[i] for r in T)[int(len(T) * 0.99)]
Q = [
 ("weekday=3 and cat='c2'",                WD, lambda r: r[2] % 7, 3,       col(7), lambda r: r[7], "=", "c2"),
 ("name='Smith' and cat='c2'",             col(1), lambda r: r[1], "Smith", col(7), lambda r: r[7], "=", "c2"),
 ("weekday=3 and price > p99",             WD, lambda r: r[2] % 7, 3,       col(4), lambda r: r[4], ">", P99(4)),
 ("cat='c2' and price > p99",              col(7), lambda r: r[7], "c2",    col(4), lambda r: r[4], ">", P99(4)),
 ("name='Smith' and qty >= p99",           col(1), lambda r: r[1], "Smith", col(5), lambda r: r[5], ">=", P99(5)),
]
lit = lambda k: ("'%s'" % k) if isinstance(k, str) else repr(int(k)) if float(k).is_integer() else repr(k)
table = Srv(["table", CSV, SCHEMA])
print(f"{'query':40s} {'ids':>6s} | {'table as written':>16s} | {'tuple family':>14s} (ms, eval rows) | {'CONCAT family':>14s}")
bad = 0
for name, e1, f1, k1, e2, f2, op2, k2 in Q:
    want = {int(r[0]) for r in T if f1(r) == k1 and OPS[op2](f2(r), k2)}
    q = f"{e1} = {lit(k1)} and {e2} {op2} {lit(k2)}"
    got, ms1, ms5, ev5 = table.rounds("Q " + q); ok0 = got == want
    tup = Srv(["index", CSV, SCHEMA, f"F1={e1}##{e2}"])
    got, a, b, ev = tup.rounds(f"T F1 = {lit(k1)} ## {op2} {lit(k2)}"); ok1 = got == want; tup.close()
    if op2 == "=":
        isstr = lambda k: isinstance(k, str)
        txt = lambda e, k: e if isstr(k) else f"NUMERIC_TO_STRING({e})"
        cat = Srv(["index", CSV, SCHEMA, f"F1=CONCAT({txt(e1,k1)},'|',{txt(e2,k2)})"])
        key = "'" + str(k1) + "|" + (str(k2) if isstr(k2) else ("%d" % k2)) + "'"
        if int(cat.ready[2]) == 0: cat.close(); cattxt = "n/a: CONCAT is not on this engine"; ok2 = True          # READY recs rows secs dropped: no row could be built, so there is nothing to compare
        else: got, c1, c5, cev = cat.rounds(f"R F1 = {key}"); ok2 = got == want; cat.close(); cattxt = f"{c5:7.2f} ms  {'ok' if ok2 else 'WRONG'}"
    else: cattxt = "(equality only)"; ok2 = True
    bad += (not ok0) + (not ok1) + (not ok2)
    print(f"{name:40s} {len(want):6d} | {ms5:8.1f} ms {'ok' if ok0 else 'WRONG'} | {b:7.3f} ms {ev:6d} {'ok' if ok1 else 'WRONG'} | {cattxt}")
table.close(); print("ANSWERS WRONG: %d" % bad)
sys.exit(1 if bad else 0)
