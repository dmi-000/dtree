#!/usr/bin/env python3
"""Control for tools/gates/cache.py: does it skip exactly when it may, and never when it must not? usage, from the repository root:  tools/gates/cache_control.py
Builds a small fake project in a temporary directory: tests X and Y, X depending on qtl/a.h and qtl/b.h, Y on qtl/b.h only, a corpus for X, a makefile; each test has a
dependency file as make -MMD writes it (a system header included, which must be ignored). Then, one change at a time, it checks the verdict of both tests:
  after recording both as passed: both SKIP;  a touch (modification time only): both SKIP;  an edit of a.h: X RUN, Y SKIP;  an edit of b.h: both RUN;
  an edit of a corpus file of X: X RUN, Y SKIP;  an edit of the makefile: both RUN;  an edit of tests-manifest for X alone: X RUN, Y SKIP;  a test with no dependency file: RUN;
  a randomized test (soak): always RUN and refuses to be recorded;  forgetting a stamp: RUN.
Exit 0 when every expectation holds, 1 otherwise (each failure printed)."""
import os, subprocess, sys, tempfile, time

CACHE = os.path.join(os.getcwd(), "tools/gates/cache.py")
bad = 0


def w(root, rel, text):
    p = os.path.join(root, rel); os.makedirs(os.path.dirname(p) or root, exist_ok=True); open(p, "w").write(text)


def status(root):
    r = subprocess.run([sys.executable, CACHE, "--root", root, "status"], capture_output=True, text=True)
    return {l.split()[1]: l.split()[0] for l in r.stdout.splitlines() if l.startswith(("RUN", "SKIP"))}


def cache(root, *a, must_succeed=True):
    r = subprocess.run([sys.executable, CACHE, "--root", root] + list(a), capture_output=True, text=True)
    if must_succeed and r.returncode != 0:
        global bad; bad += 1; print("FAIL cache.py %s exited %d: %s" % (" ".join(a), r.returncode, (r.stderr or r.stdout).strip()[:200]))
    return r


def expect(what, got, want):
    global bad
    if got != want: bad += 1; print("FAIL %-52s got %s, wanted %s" % (what, got, want))
    else: print("ok   %-52s %s" % (what, got))


with tempfile.TemporaryDirectory() as root:
    w(root, "qtl/a.h", "// a\n"); w(root, "qtl/b.h", "// b\n"); w(root, "test.cpp", "// driver\n"); w(root, "makefile", "CXXFLAGS=-O0\n")
    w(root, "tests-manifest", "X 0\nY 0\nZ 0\nsoak 0\n"); w(root, "fuzz/X.in/aa", "1\n")
    w(root, "X.test.out.d", "X.test.out: /Applications/SDK/SDKSettings.json test.cpp qtl/a.h \\\n qtl/b.h\n/Applications/SDK/SDKSettings.json:\nqtl/a.h:\nqtl/b.h:\n")
    w(root, "Y.test.out.d", "Y.test.out: /Applications/SDK/SDKSettings.json test.cpp qtl/b.h\n/Applications/SDK/SDKSettings.json:\nqtl/b.h:\n")      # Z has none
    expect("nothing recorded: every test RUNs", status(root), {"X": "RUN", "Y": "RUN", "Z": "RUN", "soak": "RUN"})
    cache(root, "record", "X", "Y")
    expect("recorded X and Y; Z has no dependency file, soak is random", status(root), {"X": "SKIP", "Y": "SKIP", "Z": "RUN", "soak": "RUN"})
    expect("recording a randomized test is refused", cache(root, "record", "soak", must_succeed=False).returncode != 0, True)
    expect("recording a test with unknown dependencies is refused", cache(root, "record", "Z", must_succeed=False).returncode != 0, True)
    os.utime(os.path.join(root, "qtl/a.h"), (time.time() + 99, time.time() + 99))
    expect("a touch (time only) changes nothing", (status(root)["X"], status(root)["Y"]), ("SKIP", "SKIP"))
    w(root, "qtl/a.h", "// a edited\n")
    expect("edit of a.h: X RUN, Y SKIP", (status(root)["X"], status(root)["Y"]), ("RUN", "SKIP"))
    cache(root, "record", "X")
    w(root, "qtl/b.h", "// b edited\n")
    expect("edit of b.h: both RUN", (status(root)["X"], status(root)["Y"]), ("RUN", "RUN"))
    cache(root, "record", "X", "Y")
    w(root, "fuzz/X.in/aa", "2\n")
    expect("edit of a corpus file of X: X RUN, Y SKIP", (status(root)["X"], status(root)["Y"]), ("RUN", "SKIP"))
    cache(root, "record", "X")
    w(root, "fuzz/X.in/ab", "3\n")
    expect("a NEW corpus file of X: X RUN", status(root)["X"], "RUN")
    cache(root, "record", "X")
    w(root, "makefile", "CXXFLAGS=-O2\n")
    expect("edit of the makefile (flags): both RUN", (status(root)["X"], status(root)["Y"]), ("RUN", "RUN"))
    cache(root, "record", "X", "Y")
    w(root, "tests-manifest", "X 1\nY 0\nZ 0\nsoak 0\n")
    expect("X's expected exit code changed: X RUN, Y SKIP", (status(root)["X"], status(root)["Y"]), ("RUN", "SKIP"))
    cache(root, "record", "X")
    cache(root, "forget", "Y")
    expect("forgotten stamp: Y RUN, X SKIP", (status(root)["X"], status(root)["Y"]), ("SKIP", "RUN"))
print("\n%s" % ("every expectation holds" if not bad else "%d expectation(s) FAILED" % bad)); sys.exit(1 if bad else 0)
