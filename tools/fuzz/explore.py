#!/usr/bin/env python3
"""Stream B exploration for the stdin-driven tests (TEST_SUITE_DESIGN.md 8.2): many random inputs, never part of the gate.

usage, from the repository root:   tools/fuzz/explore.py NAME [--seed S] [--runs N] [--bin PATH] [--keep DIR] [--timeout SECONDS]
  NAME   string number interval expr container sql out   (the tests that read their input from stdin)

What it does: builds NAME.san.test.out (AddressSanitizer + UBSan) if it is not there, then runs it N times (default 300), each time with a freshly
generated stdin of at most 900 bytes (the tests stop reading after about 1000). An input is generated from
  - the test's own dictionary (`NAME.test.out dict`) and its generated corpus (fuzz/NAME.in/*): a line is mutated (byte flipped, inserted, deleted,
    a slice repeated), or several tokens are strung together with random separators, or bytes are drawn at random;
  - the RNG is seeded from --seed and the run number, so run k of seed S is the same input every time (a finding is replayed with the same
    seed and --runs k+1, or from its saved .in file).
A run is a FINDING when the exit status is not the one tests-manifest expects for NAME, when it dies on a signal, or when it exceeds --timeout (default 120 s: every run first repeats the test's fixed startup checks, 3.6 s for number and 11 s under the sanitizers, then reads at most about 1000 bytes of the input, so a run is slow and explores little; see TEST_SUITE_DESIGN.md 8.2). Each
finding's stdin is saved under --keep (default tools/fuzz/findings/NAME/, git-ignored) named by a hash of the input, and findings are grouped by
a signature (exit status and the first sanitizer frame in qtl/), so a hundred inputs for one bug print as one line.
Exit status: 0 no finding, 1 findings (after printing them), 2 could not run.
This finds crashes and sanitizer reports, not wrong answers: the stdin-driven tests have no oracle but their own assertions. It is the cheap way to
try different inputs (owner, 2026-12-30: different inputs test different things; the pinned corpus keeps the gate's inputs identical)."""
import hashlib, os, random, re, subprocess, sys

ROOT = os.getcwd()
CASES = ("string", "number", "interval", "expr", "container", "sql", "out")


def expected_status(name):
    for line in open(os.path.join(ROOT, "tests-manifest")):
        f = line.split()
        if len(f) >= 2 and f[0] == name:
            return int(f[1])
    return 0


def tokens(binary, name):
    """Dictionary lines (quotes stripped as AFL dictionaries are) and corpus lines, as bytes."""
    out = []
    try:
        r = subprocess.run([binary, "dict"], stdin=subprocess.DEVNULL, capture_output=True, timeout=10)
        for l in r.stdout.split(b"\n"):
            if len(l) >= 2 and l[:1] == b'"' and l[-1:] == b'"': l = l[1:-1]
            out.append(l)
    except subprocess.TimeoutExpired:
        pass                           # sql's `dict` waits for input; its corpus lines are used instead
    d = os.path.join(ROOT, "fuzz", name + ".in")
    if os.path.isdir(d):
        for f in sorted(os.listdir(d)):
            out.extend(open(os.path.join(d, f), "rb").read().split(b"\n"))
    out = [t for t in out if t]
    return out or [b"0", b"1", b"a", b"(", b")", b"-", b"+"]


SEPARATORS = (b" ", b"", b",", b"\t", b" ", b"(", b")", b"-", b"+", b".", b"e")


def mutate(rng, line):
    b = bytearray(line)
    for _ in range(rng.randint(1, 4)):
        k = rng.randrange(5)
        if not b: b.append(rng.randrange(256)); continue
        i = rng.randrange(len(b))
        if k == 0: b[i] ^= 1 << rng.randrange(8)
        elif k == 1: b.insert(i, rng.randrange(256))
        elif k == 2: del b[i]
        elif k == 3: j = min(len(b), i + rng.randint(1, 8)); b[i:i] = b[i:j]
        else: b[i] = rng.choice(b"0123456789.+-eE()[]<>=,;'\" _*/%")
    return bytes(b)


def make_input(rng, toks):
    lines = []
    for _ in range(rng.randint(1, 8)):
        k = rng.randrange(4)
        if k == 0: lines.append(mutate(rng, rng.choice(toks)))
        elif k == 1: lines.append(b"".join(rng.choice(toks) + rng.choice(SEPARATORS) for _ in range(rng.randint(1, 6))))
        elif k == 2: lines.append(bytes(rng.randrange(256) for _ in range(rng.randint(1, 24))).replace(b"\n", b" "))
        else: lines.append(rng.choice(toks))
    return (b"\n".join(lines) + b"\n")[:900]


FRAME = re.compile(rb"#\d+ 0x[0-9a-f]+ in (\S+) .*?(qtl/\w+\.h:\d+)")
ERR = re.compile(rb"(ERROR: AddressSanitizer: [\w-]+|runtime error: [^\n]{0,80})")


def signature(status, err):
    m = ERR.search(err); f = FRAME.search(err)
    return "%s | %s | %s" % (status, m.group(1).decode(errors="replace") if m else "-", ("%s %s" % (f.group(1).decode(errors="replace"), f.group(2).decode())) if f else "-")


def main():
    a = sys.argv[1:]
    if not a or a[0] not in CASES: sys.exit(__doc__)
    name = a[0]; seed = 1; runs = 300; binary = os.path.join(ROOT, name + ".san.test.out"); keep = os.path.join(ROOT, "tools/fuzz/findings", name); limit = 120
    i = 1
    while i < len(a):
        if a[i] == "--seed": seed = int(a[i + 1]); i += 2
        elif a[i] == "--runs": runs = int(a[i + 1]); i += 2
        elif a[i] == "--bin": binary = a[i + 1]; i += 2
        elif a[i] == "--keep": keep = a[i + 1]; i += 2
        elif a[i] == "--timeout": limit = int(a[i + 1]); i += 2
        else: sys.exit(__doc__)
    if not os.path.exists(binary):
        if subprocess.run(["make", os.path.basename(binary)], cwd=ROOT).returncode != 0 or not os.path.exists(binary):
            print("explore: could not build", binary); sys.exit(2)
    want = expected_status(name)
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:handle_abort=1", UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
    toks = tokens(binary, name)
    groups = {}
    for k in range(runs):
        rng = random.Random("%d/%d" % (seed, k))
        data = make_input(rng, toks)
        try:
            r = subprocess.run([binary], input=data, capture_output=True, timeout=limit, env=env, cwd=ROOT)
            status = r.returncode; err = r.stderr
        except subprocess.TimeoutExpired:
            status = "timeout"; err = b""
        if status == want: continue
        sig = signature(status, err)
        h = hashlib.sha1(data).hexdigest()[:12]
        os.makedirs(keep, exist_ok=True); open(os.path.join(keep, h + ".in"), "wb").write(data)
        groups.setdefault(sig, []).append((k, h))
    print("explore %s: seed %d, %d runs of %s, expected exit %d, %d distinct finding(s) in %d input(s)" % (name, seed, runs, os.path.basename(binary), want, len(groups), sum(len(v) for v in groups.values())))
    for sig, v in sorted(groups.items(), key=lambda kv: -len(kv[1])):
        print("  %3d x  %s   first: run %d, saved %s/%s.in" % (len(v), sig, v[0][0], os.path.relpath(keep, ROOT), v[0][1]))
    sys.exit(1 if groups else 0)


if __name__ == "__main__":
    main()
