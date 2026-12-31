#!/usr/bin/env python3
"""Results cache, coarse version (TEST_SUITE_DESIGN.md 4.2): skip a test when nothing it depends on changed since it last PASSED. A DRY RUN: it prints, it changes no gate.
usage, from the repository root (or --root DIR):
  tools/gates/cache.py status                 per manifest test: RUN or SKIP, and why
  tools/gates/cache.py record NAME [NAME...]  call AFTER the named tests passed: store their current fingerprints
  tools/gates/cache.py forget [NAME...]       drop stamps (all if none named)
A test's fingerprint is the sha1 of the CONTENTS (never the modification times: a checkout or a touch changes those and nothing else) of
  - every project file the compiler listed for its binary (NAME.test.out.d, written by make -MMD; system headers are not listed),
  - test.cpp, the makefile (compiler flags live there), the test's line of tests-manifest, the files of its corpus fuzz/NAME.in/,
  - and the compiler's version line.
If NAME.test.out.d does not exist the dependencies are UNKNOWN and the test is always RUN. The stamps (tools/gates/stamps.json, git-ignored) keep the hash of
every file, so a RUN says which file changed.
What this cannot see, stated: files a test reads at run time that are not in that list (none known for the manifest tests; the soak is NOT a manifest test and is never
skipped by this tool), environment variables, and randomness: a test whose inputs change from run to run must not be skipped on a stamp, because 'passed before' is then no
evidence about today's inputs (RANDOM below lists them; they are always RUN). Everything else rests on the control, tools/gates/cache_control.py."""
import hashlib, json, os, subprocess, sys

RANDOM = {"soak", "soak_mixed", "soak_mixed_144"}         # never skipped on a stamp: different inputs mean a pass says nothing about the next run
root = os.getcwd()


def sha(path):
    try: return hashlib.sha1(open(path, "rb").read()).hexdigest()
    except OSError: return None


def manifest():
    return [l.split() for l in open(os.path.join(root, "tests-manifest")) if l.strip()]


def deps(name):
    """Project files named in NAME.test.out.d, or None when that file is missing (dependencies unknown)."""
    d = os.path.join(root, name + ".test.out.d")
    if not os.path.exists(d): return None
    toks = open(d).read().replace("\\\n", " ").split()
    out, first = [], True
    for t in toks:
        if t.endswith(":") and not first: break                    # a later rule (the -MP phony targets): the real list ended
        if t.endswith(":"): first = False; continue
        if not t.startswith("/"): out.append(t)                    # an absolute path is a system header or the SDK: not ours
    return sorted(set(out))


def fingerprint(name, code):
    ds = deps(name)
    if ds is None: return None
    files = {f: sha(os.path.join(root, f)) for f in ds + ["test.cpp", "makefile"]}
    files["tests-manifest:" + name] = hashlib.sha1(("%s %s" % (name, code)).encode()).hexdigest()
    cd = os.path.join(root, "fuzz", name + ".in")
    if os.path.isdir(cd):
        for f in sorted(os.listdir(cd)): files["fuzz/%s.in/%s" % (name, f)] = sha(os.path.join(cd, f))
    cxx = os.environ.get("CXX", "clang++")
    try: files["compiler"] = hashlib.sha1(subprocess.run([cxx, "--version"], capture_output=True, text=True).stdout.splitlines()[0].encode()).hexdigest()
    except Exception: files["compiler"] = "unknown"
    return files


def stamps_path(): return os.path.join(root, "tools/gates/stamps.json")
def load(): return json.load(open(stamps_path())) if os.path.exists(stamps_path()) else {}
def save(st):
    os.makedirs(os.path.dirname(stamps_path()), exist_ok=True)
    json.dump(st, open(stamps_path(), "w"), indent=1, sort_keys=True)


def verdict(name, code, st):
    if name in RANDOM: return "RUN", "randomized: a pass does not cover the next inputs"
    fp = fingerprint(name, code)
    if fp is None: return "RUN", "dependencies unknown (no %s.test.out.d: build it once)" % name
    old = st.get(name)
    if old is None: return "RUN", "no stamp (never recorded as passed)"
    diff = sorted(f for f in set(fp) | set(old) if fp.get(f) != old.get(f))
    if diff: return "RUN", "changed: " + ", ".join(diff[:4]) + (" ..." if len(diff) > 4 else "")
    return "SKIP", "nothing it depends on changed since it passed (%d files hashed)" % len(fp)


def main():
    global root
    a = sys.argv[1:]
    if "--root" in a: i = a.index("--root"); root = os.path.abspath(a[i + 1]); a = a[:i] + a[i + 2:]
    if not a: sys.exit(__doc__)
    cmd, names = a[0], a[1:]
    st = load()
    if cmd == "status":
        run = 0
        for name, code in manifest():
            v, why = verdict(name, code, st); run += v == "RUN"
            print("%-5s %-14s %s" % (v, name, why))
        print("\n%d of %d would run" % (run, len(manifest())))
    elif cmd == "record":
        codes = dict(manifest())
        for n in names:
            if n not in codes: sys.exit("record: %s is not in tests-manifest" % n)
            if n in RANDOM: sys.exit("record: %s is randomized and is never stamped" % n)
            fp = fingerprint(n, codes[n])
            if fp is None: sys.exit("record: no %s.test.out.d: the dependencies of %s are unknown" % (n, n))
            st[n] = fp
        save(st); print("recorded", ", ".join(names))
    elif cmd == "forget":
        for n in (names or list(st)): st.pop(n, None)
        save(st); print("forgot", ", ".join(names) or "all")
    else: sys.exit(__doc__)


if __name__ == "__main__":
    main()
