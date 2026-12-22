#!/usr/bin/env python3
"""Benchmark the statement-language program on a large table, and measure what prefix
compression could save.

    tools/bench/bench.py N [reps]         timings, memory and file size for N rows
    tools/bench/bench.py audit N          leaf-by-leaf prefix savings after the queries

The C++ program is built here with -O2 (the repo's `make` builds with no optimisation).
To compare with another implementation of the same statement language, set
DTREE_PY_PATH to the directory that contains its `dtree` package; it is run as
`python3 -m dtree`. Set IMPLS=c++O2 (or py, c++O0) to run only some.

Every run starts from a fresh copy of the saved database, so index adaptation in one run
cannot help another.  Timings include process start, loading and printing.

Every run starts from a fresh copy of the database built by the load step, so index
adaptation in one run cannot help another.  Timings include process start, loading the
database and printing results.  Peak memory is from /usr/bin/time -l.
"""
import os, random, re, shutil, statistics, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
AUDIT = len(sys.argv) > 1 and sys.argv[1] == 'audit'
ARGS = sys.argv[2:] if AUDIT else sys.argv[1:]
N = int(ARGS[0]) if len(ARGS) > 0 else 20000
REPS = int(ARGS[1]) if len(ARGS) > 1 else 3
WORK = os.path.join(os.environ.get('DTREE_BENCH_WORK', os.path.join(REPO, 'build', 'bench')), 'work_%d' % N)
BIN = os.path.join(os.path.dirname(WORK), 'bin')

def build():
    """Compile the program (-O2) and the audit into BIN."""
    os.makedirs(BIN, exist_ok=True)
    inc = ['-I/opt/homebrew/include'] if os.path.isdir('/opt/homebrew/include/boost') else []
    for name, src, extra in (('sql_O2', 'test.cpp', ['-DTEST_H="qtl/sql.h"']),
                             ('prefix_audit', os.path.join('tools', 'bench', 'prefix_audit.cpp'), [])):
        out = os.path.join(BIN, name)
        newest = max(os.path.getmtime(os.path.join(REPO, 'qtl', f)) for f in os.listdir(os.path.join(REPO, 'qtl')) if f.endswith('.h'))
        if os.path.exists(out) and os.path.getmtime(out) > newest and os.path.getmtime(out) > os.path.getmtime(os.path.join(REPO, src)):
            continue
        subprocess.run(['c++', '-std=c++20', '-O2', '-w', '-fno-omit-frame-pointer'] + inc + ['-iquote', REPO] + extra + [os.path.join(REPO, src), '-o', out],
                       check=True, cwd=REPO)

IMPLS = {'c++O2': ([os.path.join(BIN, 'sql_O2')], {})}
if os.environ.get('DTREE_PY_PATH'):
    IMPLS['py '] = (['python3', '-m', 'dtree'], {'PYTHONPATH': os.environ['DTREE_PY_PATH'], 'PYTHONDONTWRITEBYTECODE': '1'})
if os.path.exists(os.path.join(REPO, 'sql.test.out')):
    IMPLS['c++O0'] = ([os.path.join(REPO, 'sql.test.out')], {})   # what `make sql.test.out` builds
ONLY = os.environ.get('IMPLS')
if ONLY:
    IMPLS = {k: v for k, v in IMPLS.items() if k.strip() in ONLY.split(',')}

# ---- data -------------------------------------------------------------------------
def make_load(path):
    rnd = random.Random(7)
    ids = list(range(N))
    rnd.shuffle(ids)
    letters = 'abcdefghijklmnopqrstuvwxyz'
    with open(path, 'w') as f:
        for i in ids:
            name = ''.join(rnd.choice(letters) for _ in range(rnd.randint(6, 12)))
            f.write("INSERT INTO t VALUES 'r%07d', 'c%02d', %d, %d.%02d, '%s', %d;\n" % (
                i, rnd.randrange(20), rnd.randrange(1000000), rnd.randrange(1000), rnd.randrange(100), name, rnd.randrange(100)))

# columns: col1 id, col2 category, col3 x (int), col4 y (2 decimals), col5 name, col6 z (0..99)
w = max(1, N // 2000)                      # ~0.05% of rows by id
mid = N // 2
QUERIES = [
    ('x range, 0.05%',            "col3 >= 400000 AND col3 < 400500"),
    ('string = and small int',    "col2 = 'c07' AND col6 < 3"),
    ('2-d box',                   "col3 < 50000 AND col4 > 990"),
    ('OR of two boxes',           "(col3 < 10000 AND col6 = 5) OR (col3 > 990000 AND col6 = 7)"),
    ('NOT and string range',      "NOT (col3 > 5000) AND col2 >= 'c18'"),
    ('id range, 0.05%',           "col1 >= 'r%07d' AND col1 < 'r%07d'" % (mid, mid + w)),
    ('arithmetic',                "col3 + col6 * 1000 < 3000"),
    ('column vs column',          "col3 < col6 * 10"),
    ('regex MATCH prefix',        "col5 MATCH 'zz.*'"),
    ('regex SEARCH',              "col5 SEARCH 'qzx'"),
    ('10% of rows',               "col6 < 10"),
    ('5 conjuncts',               "col2 = 'c03' AND col3 > 200000 AND col3 < 300000 AND col4 < 500 AND col6 >= 40"),
]

# ---- running ----------------------------------------------------------------------
RSS = re.compile(r'(\d+)\s+maximum resident set size')

def run(impl, cwd, script_path, out_path):
    cmd, env = IMPLS[impl]
    full = dict(os.environ); full.update(env)
    with open(script_path) as sin, open(out_path, 'wb') as sout:
        t = time.perf_counter()
        p = subprocess.run(['/usr/bin/time', '-l'] + cmd, cwd=cwd, env=full, stdin=sin, stdout=sout,
                           stderr=subprocess.PIPE, timeout=3600)
        dt = time.perf_counter() - t
    m = RSS.search(p.stderr.decode('latin-1'))
    return dt, (int(m.group(1)) / 1048576 if m else float('nan')), p.returncode

def fresh(impl, base):
    d = os.path.join(WORK, 'run_' + impl.strip())
    shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    shutil.copy(os.path.join(base, 'sql.dat'), d)
    return d

def ids_py(path):
    out = []
    for line in open(path, 'rb'):
        m = re.match(rb"'(r\d+)'$", line.strip())
        if m: out.append(m.group(1).decode())
    return out

def ids_cpp(path):
    out = []
    for line in open(path, 'rb'):
        m = re.match(rb'"(r\d+)"_s,$', line.strip())
        if m: out.append(m.group(1).decode())
    return out

def med(xs): return statistics.median(xs)

def audit():
    build()
    shutil.rmtree(WORK, ignore_errors=True); os.makedirs(WORK)
    make_load(os.path.join(WORK, 'load.sql'))
    with open(os.path.join(WORK, 'queries.sql'), 'w') as f:
        for _ in range(2):
            for _, where in QUERIES: f.write("SELECT col1 FROM t WHERE %s;\n" % where)
    subprocess.run([os.path.join(BIN, 'prefix_audit')], cwd=WORK, check=True, stderr=subprocess.DEVNULL)

def main():
    build()
    shutil.rmtree(WORK, ignore_errors=True); os.makedirs(WORK)
    load = os.path.join(WORK, 'load.sql'); make_load(load)
    empty = os.path.join(WORK, 'empty.sql'); open(empty, 'w').close()
    print('rows: %d   python %s   repetitions: %d' % (N, sys.version.split()[0], REPS))
    base = {}
    print('\n== LOAD  (%d INSERT statements, then save)' % N)
    print('%-7s %9s %9s %12s' % ('impl', 'seconds', 'peak MB', 'file bytes'))
    for impl in IMPLS:
        d = os.path.join(WORK, 'base_' + impl.strip()); os.makedirs(d); base[impl] = d
        dt, rss, rc = run(impl, d, load, os.path.join(WORK, 'load_%s.out' % impl.strip()))
        size = os.path.getsize(os.path.join(d, 'sql.dat'))
        print('%-7s %9.2f %9.0f %12d   %s' % (impl, dt, rss, size, '' if rc == 0 else 'EXIT %d' % rc))

    print('\n== START-UP  (load the saved database, run no statements)')
    startup = {}
    for impl in IMPLS:
        ts, rs = [], []
        for _ in range(REPS):
            dt, rss, rc = run(impl, fresh(impl, base[impl]), empty, os.path.join(WORK, 'x.out'))
            ts.append(dt); rs.append(rss)
        startup[impl] = med(ts)
        print('%-7s %9.2f s   %6.0f MB' % (impl, med(ts), med(rs)))

    print('\n== QUERIES   first = first run of the query in a new process (minus a start-up measured in the same repetition);')
    print('   later = each further run in the same process ((4 runs - 1 run)/3);  MB = peak memory with 4 runs')
    print('%-24s %6s | %s' % ('query', 'rows', ' | '.join('%-26s' % i for i in IMPLS)))
    print('%-24s %6s | %s' % ('', '', ' | '.join('%8s %8s %7s' % ('first s', 'later s', 'MB') for _ in IMPLS)))
    agree_all = True
    totals = {i: [0.0, 0.0] for i in IMPLS}
    for qi, (name, where) in enumerate(QUERIES):
        sel = "SELECT col1 FROM t WHERE %s;\n" % where
        s1 = os.path.join(WORK, 'q%d_1.sql' % qi); open(s1, 'w').write(sel)
        s4 = os.path.join(WORK, 'q%d_4.sql' % qi); open(s4, 'w').write(sel * 4)
        results, cells = {}, []
        for impl in IMPLS:
            t1, t4, m4, firsts, laters = [], [], [], [], []
            for r in range(REPS):
                # start-up is measured again in every repetition, right before the query runs, and
                # subtracted pairwise: a start-up measured once earlier drifts with the machine
                d0, _, _ = run(impl, fresh(impl, base[impl]), empty, os.path.join(WORK, 'x.out'))
                d1, _, rc1 = run(impl, fresh(impl, base[impl]), s1, os.path.join(WORK, 'o1_%s.out' % impl.strip()))
                t1.append(d1)
                d4, m, rc4 = run(impl, fresh(impl, base[impl]), s4, os.path.join(WORK, 'o4_%s.out' % impl.strip()))
                t4.append(d4); m4.append(m)
                firsts.append(d1 - d0); laters.append((d4 - d1) / 3)
            parse = ids_py if impl.startswith('py') else ids_cpp
            results[impl] = sorted(parse(os.path.join(WORK, 'o1_%s.out' % impl.strip())))
            first = med(firsts)
            later = med(laters)
            totals[impl][0] += first; totals[impl][1] += later
            cells.append('%8.2f %8.2f %7.0f' % (first, later, med(m4)))
        ref = results[next(iter(IMPLS))]
        same = all(r == ref for r in results.values())
        agree_all &= same
        print('%-24s %6d | %s%s' % (name, len(ref), ' | '.join(cells), '' if same else '   ANSWERS DIFFER ' + str({k: len(v) for k, v in results.items()})))
        sys.stdout.flush()
    print('%-24s %6s | %s' % ('total (12 queries)', '', ' | '.join('%8.2f %8.2f %7s' % (totals[i][0], totals[i][1], '') for i in IMPLS)))
    if len(IMPLS) > 1:
        print('\nanswers identical across implementations for every query: %s' % agree_all)

    print('\n== DISK after running all 12 queries twice in one process (does the saved file change?)')
    allq = os.path.join(WORK, 'all.sql')
    with open(allq, 'w') as f:
        for _ in range(2):
            for _, where in QUERIES: f.write("SELECT col1 FROM t WHERE %s;\n" % where)
    for impl in IMPLS:
        d = fresh(impl, base[impl])
        before = os.path.getsize(os.path.join(d, 'sql.dat'))
        dt, rss, rc = run(impl, d, allq, os.path.join(WORK, 'x.out'))
        print('%-7s file %d -> %d bytes   %.2f s   %.0f MB' % (impl, before, os.path.getsize(os.path.join(d, 'sql.dat')), dt, rss))

if __name__ == '__main__':
    audit() if AUDIT else main()
