#!/usr/bin/env python3
"""How often does a real query come back? (2027-01-01; DESIGN_NOTES 73d.) Reads a Wikidata SPARQL log (TSV, gzip ok: anonymizedQuery, timestamp, ...: https://iccl.inf.tu-dresden.de/web/Wikidata_SPARQL_Logs/en)
and reports, in log order: the queries; the DISTINCT query texts; the share of queries whose exact text was asked before; the same for the TEMPLATE (the text with entity ids Qn / Pn, numbers and quoted strings
replaced by placeholders: the query's shape); and, for the repeats, how many queries lie between two asks (median and quartiles), because a split made for a query helps only if it comes back before the lattice is reshaped.
usage: querylog_repeats.py FILE.tsv[.gz]   (standard library only)"""
import gzip, re, sys, urllib.parse, statistics
def opener(p): return gzip.open(p, "rt", errors="replace") if p.endswith(".gz") else open(p, errors="replace")
def template(q):
    q = re.sub(r'"(?:[^"\\]|\\.)*"(?:@[A-Za-z-]+|\^\^\S+)?', '"S"', q)
    q = re.sub(r'\b[QPL]\d+\b', 'X', q)
    q = re.sub(r'(?<![\w?])-?\d+(?:\.\d+)?', 'N', q)
    return re.sub(r'\s+', ' ', q).strip()
def main(path):
    seen_q, seen_t = {}, {}; n = rq = rt = 0; gaps_q, gaps_t = [], []
    with opener(path) as f:
        next(f, None)                                                          # the header
        for line in f:
            q = urllib.parse.unquote_plus(line.split("\t", 1)[0]); n += 1
            t = template(q)
            if q in seen_q: rq += 1; gaps_q.append(n - seen_q[q])
            if t in seen_t: rt += 1; gaps_t.append(n - seen_t[t])
            seen_q[q] = n; seen_t[t] = n
    def qs(g): return "none" if not g else "median %d, quartiles %d and %d" % (statistics.median(g), statistics.quantiles(g, n=4)[0] if len(g) > 1 else g[0], statistics.quantiles(g, n=4)[2] if len(g) > 1 else g[0])
    print("%s: %d queries, %d distinct texts, %d distinct templates" % (path.split("/")[-1], n, len(seen_q), len(seen_t)))
    print("  asked before (exact text):  %.1f%% of queries; queries between two asks: %s" % (100.0 * rq / n, qs(gaps_q)))
    print("  asked before (same shape):  %.1f%% of queries; queries between two asks: %s" % (100.0 * rt / n, qs(gaps_t)))
main(sys.argv[1])
