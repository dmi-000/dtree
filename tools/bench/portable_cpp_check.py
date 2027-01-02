#!/usr/bin/env python3
"""Does what stringify_portable() prints compile as C++ with the same meaning? (DESIGN_NOTES 77.) Builds tools/bench/portable_gen.cpp, takes N random expressions as text, writes them into a C++ file as
initializers (with `using namespace qtl::literals; using namespace lex::literals`), compiles it with each compiler given, runs it, and requires every compiled expression to print as exactly its text.
usage, from the repository root: tools/bench/portable_cpp_check.py [N] [SEED] [CXX ...]       exit 0: every line round-tripped through the compiler; 1: some did not (the first few are shown)."""
import os, subprocess, sys, tempfile
n = sys.argv[1] if len(sys.argv) > 1 else "300"; seed = sys.argv[2] if len(sys.argv) > 2 else "1"; cxxs = sys.argv[3:] or ["clang++"]
inc = ["-isystem", "/opt/homebrew/include"] if os.path.isdir("/opt/homebrew/include") else []
flags = ["-std=c++20", "-O0", "-w"] + inc + ["-iquote", "."]
with tempfile.TemporaryDirectory() as d:
    subprocess.run([cxxs[0]] + flags + ["tools/bench/portable_gen.cpp", "-o", d + "/gen"], check=True)
    lines = subprocess.run([d + "/gen", n, seed], capture_output=True, text=True, check=True).stdout.splitlines()
    body = ",\n".join("  %s" % l for l in lines)
    src = '#include "qtl/store.h"\n#include "qtl/expr.h"\n#include <iostream>\nusing namespace qtl::literals; using namespace lex::literals;\nint main(){\n  std::vector<qtl::expr> es{\n%s\n  };\n  for( auto &e : es ){ std::cout << e.stringify_portable() << "\\n"; }\n}\n' % body
    open(d + "/check.cpp", "w").write(src)
    bad = 0
    for cxx in cxxs:
        r = subprocess.run([cxx] + flags + [d + "/check.cpp", "-o", d + "/check"], capture_output=True, text=True)
        if r.returncode != 0:
            print("%s: the generated C++ does not compile:\n%s" % (cxx, "\n".join(r.stderr.splitlines()[:12]))); bad += 1; continue
        out = subprocess.run([d + "/check"], capture_output=True, text=True).stdout.splitlines()
        diff = [(a, b) for a, b in zip(lines, out) if a != b]
        if len(out) != len(lines) or diff:
            bad += 1; print("%s: %d of %d expressions print differently after compiling:" % (cxx, len(diff), len(lines)))
            for a, b in diff[:4]: print("  wrote    " + a + "\n  compiled " + b)
        else: print("%s: %d expressions compile as C++ and print as written" % (cxx, len(lines)))
sys.exit(1 if bad else 0)
