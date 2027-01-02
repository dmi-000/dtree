# dtree Makefile - C++20 with std::coroutine
# All 8 tests build successfully!

CXX := $(shell which clang++ 2>/dev/null || which g++ 2>/dev/null || echo clang++)
CXXSTD ?= -std=c++20
CXXFLAGS := $(CXXSTD) -fno-omit-frame-pointer

# Boost include (if needed). Not detected by operating system: the Homebrew location is used if it is there.
# BOOST_INC is for the rules below that do not use CXXFLAGS; override it (make BOOST_INC=-I/path) if Boost is elsewhere.
ifneq ($(wildcard /opt/homebrew/include/boost/version.hpp),)
  # -isystem, not -I: Boost's own deprecation warnings (Spirit X3 instantiating std::basic_string<unsigned char> under libc++) are not ours to fix
  CXXFLAGS += -isystem /opt/homebrew/include
  BOOST_INC ?= -isystem /opt/homebrew/include
endif
BOOST_INC ?=

# LLVM include (if needed)
ifneq ($(wildcard /opt/homebrew/opt/llvm/include/c++/v1),)
  CXXFLAGS += -isystem/opt/homebrew/opt/llvm/include/c++/v1
endif

ERROR_LEVEL := -1
FXX := $(CXX)
FUZZ := afl-fuzz
FENV := AFL_NO_ARITH=1 AFL_EXIT_WHEN_DONE=1 AFL_HANG_TMOUT=100
FDIR := fuzz
SPLIT := perl -pe 'BEGIN{$$a="aa"}open STDOUT,">$$ARGV[0]".$$a++;END{}' -

# Recipes pipe into tee, which would otherwise hide a compiler or test failure.
# bash for pipefail / PIPESTATUS (no .SHELLFLAGS in GNU Make 3.81).
SHELL := /bin/bash
# $(COMPILE) removes the old binary first, so a failed build cannot leave a
# stale one behind to be tested.
COMPILE = set -o pipefail; rm -f $@;

.SECONDARY:
.SUFFIXES:

all: out.test.out string.test.out container.test.out number.test.out interval.test.out expr.test.out sql.test.out store.test.out

# Build all 8 targets and replay a shuffled fuzz corpus through each,
# logging the run. Corpus files are seeded/generated under $(FDIR)/%.in/
# (see the $(FDIR)/%.in/aa rule below); store's corpus includes the
# checked-in fuzz/store.in/cut seed.
# store.test.log is NOT here (2026-12-30): store's main runs every section and then calls exit(0) (qtl/store.h, after section 60), so the stdin fuzz loop below it is never reached and replaying
# a corpus through store.test.out only ran the sections a second time (the old store.test.log has 36 PASSED lines and none from the fuzz loop): about half of `make -B check`. DESIGN_NOTES 69.
tests: out.test.log string.test.log container.test.log number.test.log interval.test.log expr.test.log sql.test.log

# check: manifest-driven smoke test. tests-manifest lists "<name> <exit-code>"
# pairs, one per line; each name must have a %.test.out rule (built via the
# generic pattern rule below, or a dedicated rule such as re_interval's).
# check depends on every listed binary as a normal make prerequisite, so
# deleting one causes it to be rebuilt; a manifest entry with no matching
# rule makes `make check` fail loudly at prerequisite-resolution time
# ("No rule to make target ..."), before any recipe runs.
MANIFEST ?= tests-manifest
CHECK_JOBS ?= 6
CHECK_NAMES := $(shell cut -d' ' -f1 $(MANIFEST))

# check (owner's decision, 2027-01-01; TEST_SUITE_DESIGN.md 8.5 and 9): the INCREMENTAL gate. tools/gates/plan.py picks the units a change needs (every unit that executed a line the change touches, the
# floor, and every unit that has no coverage data; with no coverage baseline, or a change it cannot place, all of them), and tools/gates/run.py builds each with clang++ AND g++ (when g++-13 is installed) and
# runs it on one of them, alternating from day to day; a unit that failed last time runs on both until it passes. The complete run (every test in tests-manifest, built and run as before) is
# `make -B check-all`: the QA run that finds the gaps the selection cannot, and the full run before a push to a shared branch if you choose to keep one. Refresh the baseline after a push:
# python3 tools/coverage/coverage.py build, then run, then export (TEST_SUITE_DESIGN.md 8.5). The gate needs the corpora the stdin units replay: they are made here first.
GATE_CORPUS_NAMES := out string container number interval expr sql
check:
	@for n in $(GATE_CORPUS_NAMES); do [ -e $(FDIR)/$$n.in/aa ] || $(MAKE) $(FDIR)/$$n.in/aa || exit 1; done
	CXX="$(CXX)" python3 tools/gates/run.py

# check-all = check-units + check-corpora (owner, 2027-01-02: the complete run had grown to over half an hour, sql alone about 5 minutes of CPU, and ran one unit at a time). Each part now runs its units
# CHECK_JOBS at a time (default 6 of this machine's 12 cores; CHECK_JOBS=1 is the old one-at-a-time run). The results print in the manifest's order whatever order the units finish in.
# check-units: every unit of the manifest on empty input, its exit code against the manifest's (each job prints one "name code" line, collected in a shell variable: no temporary files).
# check-corpora: the stdin-driven units replayed on their fuzz corpora (the `tests` target, %.test.log).
check-units: $(addsuffix .test.out,$(CHECK_NAMES))
	@res=$$(grep -v '^[[:space:]]*$$' $(MANIFEST) | xargs -P $(CHECK_JOBS) -L1 sh -c './$$0.test.out < /dev/null > /dev/null 2>&1; echo "$$0 $$?"'); \
	fail=0; \
	while read -r name code; do \
	  [ -z "$$name" ] && continue; \
	  actual=$$(printf '%s\n' "$$res" | awk -v n="$$name" '$$1==n{print $$2}'); \
	  if [ "$$actual" != "$$code" ]; then \
	    echo "check: FAIL $$name expected exit $$code got $$actual" >&2; \
	    fail=1; \
	  else \
	    echo "check: OK $$name (exit $$code)"; \
	  fi; \
	done < $(MANIFEST); \
	if [ $$fail -ne 0 ]; then echo "check: FAILED"; exit 1; fi

check-corpora: $(addsuffix .test.out,$(CHECK_NAMES))
	$(MAKE) -j$(CHECK_JOBS) $(addprefix -o ,$(addsuffix .test.out,$(CHECK_NAMES))) tests

check-all: check-units check-corpora
	@echo "check: PASSED"

%.test.log: %.test.out $(FDIR)/%.in/aa
	perl -MList::Util=shuffle -e 'print shuffle <>' $(FDIR)/$(*F).in/* | tee $(*F).test.in | DTREE_NO_SELFTEST=1 ./$(*F).test.out 2>&1 | tee $@.part; \
	got=$${PIPESTATUS[2]}; want=$$(awk -v n=$(*F) '$$1==n{print $$2}' tests-manifest); \
	if [ $$got != $${want:-0} ]; then echo "$(*F): exit $$got, expected $${want:-0} (output in $@.part)" >&2; rm -f $@; exit 1; fi; \
	mv $@.part $@

# Auto-deps: compiler-generated header dependencies replace hand-maintained
# per-target prerequisite lists (which drifted / were dropped). Each recipe
# below writes a target-specific .d file (-MF $@.d, -MT $@ so the recorded
# target name matches the actual make target rather than the shared
# test.cpp), and -include $(wildcard *.d) at the bottom feeds them back in.
%.test.out: qtl/%.h qtl/out.h qtl/string.h
	mkdir -p compiles
	$(COMPILE) $(CXX) $(CXXFLAGS) -MMD -MP -MF $@.d -MT $@ -o $@ -g3 -DTEST_H='"'$<'"' test.cpp 2>&1 | tee ./$(*F).make.log

# Sanitizer builds
%.asan.test.out: qtl/%.h qtl/out.h qtl/string.h
	$(COMPILE) $(CXX) $(CXXFLAGS) -MMD -MP -MF $@.d -MT $@ -fsanitize=address -o $@ -g3 -DTEST_H='"'$<'"' test.cpp 2>&1 | tee ./$(*F).asan.make.log

%.ubsan.test.out: qtl/%.h qtl/out.h qtl/string.h
	$(COMPILE) $(CXX) $(CXXFLAGS) -MMD -MP -MF $@.d -MT $@ -fsanitize=undefined -o $@ -g3 -DTEST_H='"'$<'"' test.cpp 2>&1 | tee ./$(*F).ubsan.make.log

%.san.test.out: qtl/%.h qtl/out.h qtl/string.h
	$(COMPILE) $(CXX) $(CXXFLAGS) -MMD -MP -MF $@.d -MT $@ -fsanitize=address,undefined -o $@ -g3 -DTEST_H='"'$<'"' test.cpp 2>&1 | tee ./$(*F).san.make.log

# Fuzzing builds (uses CXX with -fsanitize=fuzzer if available, otherwise regular build)
%.fuzz.out: qtl/%.h qtl/out.h qtl/string.h
	mkdir -p $(FDIR)
	@$(COMPILE) if command -v afl-clang++ >/dev/null 2>&1; then \
		afl-clang++ $(CXXFLAGS) -MMD -MP -MF $@.d -MT $@ -o $@ -DTEST_H='"'$<'"' test.cpp 2>&1 | tee ./$(*F).fuzz.make.log; \
	else \
		$(CXX) $(CXXFLAGS) -MMD -MP -MF $@.d -MT $@ -fsanitize=fuzzer-no-link -o $@ -DTEST_H='"'$<'"' test.cpp 2>&1 | tee ./$(*F).fuzz.make.log || \
		$(CXX) $(CXXFLAGS) -MMD -MP -MF $@.d -MT $@ -o $@ -DTEST_H='"'$<'"' test.cpp 2>&1 | tee ./$(*F).fuzz.make.log; \
	fi

# Corpus seed: run the test binary's own "fuzz" argv mode (store.h emits a
# small alphabet; other headers without that branch just hit cin EOF
# immediately since stdin is /dev/null here) and split its output into
# per-line corpus files. fuzz/store.in/cut (restored from upstream) is a
# hand-picked seed that sits alongside these generated files.
$(FDIR)/%.in/aa: %.test.out
	mkdir -p $(FDIR)/$(*F).in/ && DTREE_NO_SELFTEST=1 ./$(*F).test.out fuzz < /dev/null | $(SPLIT) $(FDIR)/$(*F).in/

%.out: %.cpp
	$(CXX) $(CXXFLAGS) -MMD -MP -MF $@.d -MT $@ -o $@ -g3 $<

# re_interval (Phase2 A3): standalone self-contained test, not a qtl/%.h
# top-level-TU test -- compiles re_and/re_interval_test.cpp directly.
re_interval.test.out: re_and/re_interval_test.cpp re_and/re_interval.h
	$(CXX) $(CXXFLAGS) -MMD -MP -MF $@.d -MT $@ -o $@ -g3 $<

cleanlog:
	rm -f *.{test,error}.log

clean: cleanlog
	rm -f *.out *.d
	rm -rf compiles $(FDIR)

info:
	@echo "CXX: $(CXX)"
	@echo "CXXFLAGS: $(CXXFLAGS)"
	@echo ""
	@echo "All 8 tests should build successfully!"

help:
	@echo "Targets:"
	@echo "  all              - Build all 8 tests"
	@echo "  tests            - Build all 8 tests and replay a fuzz corpus through each (%.test.log)"
	@echo "  *.test.out       - Build specific test"
	@echo "  *.test.log       - Replay a shuffled fuzz corpus through a test binary"
	@echo "  *.asan.test.out  - Build with AddressSanitizer"
	@echo "  *.ubsan.test.out - Build with UBSan"
	@echo "  *.san.test.out   - Build with all sanitizers"
	@echo "  *.fuzz.out       - Build for fuzzing (needs afl-fuzz or libFuzzer)"
	@echo "  clean            - Remove build artifacts"
	@echo ""
	@echo "CXXSTD defaults to -std=c++20; override e.g. 'make CXXSTD=-std=c++17'"
	@echo "for the old C++17 toolchain path (see TOOLCHAIN_ISSUES.md)."

# soak: a randomized store-against-model run (tools/soak/soak.cpp). Not part of check, which stays quick.
#   make soak [SOAK_SEEDS=20] [SOAK_ROUNDS=100]
SOAK_SEEDS ?= 20
SOAK_ROUNDS ?= 100
build/soak: tools/soak/soak.cpp $(wildcard qtl/*.h)
	mkdir -p build
	$(CXX) -std=c++20 -O1 -g -w $(BOOST_INC) -iquote . -o $@ $<
# A release build (NDEBUG): string.h once did its decoding inside assert(), so every comparison was wrong when asserts were compiled out (DESIGN_NOTES 66b). Nothing else built with NDEBUG.
build/soak_release: tools/soak/soak.cpp $(wildcard qtl/*.h)
	mkdir -p build
	$(CXX) -std=c++20 -O2 -DNDEBUG -w $(BOOST_INC) -iquote . -o $@ $<
soak: build/soak build/soak_release
	# the PINNED profile: the same inputs every run (20 seeds, 100 rounds; the digest of the inputs is compared with tools/soak/digests.txt), so results, counters and the control seed below can be compared
	python3 tools/soak/digest_check.py build/soak plain
	python3 tools/soak/digest_check.py build/soak mixed
	# the EXPLORE profile (--explore): other inputs, bulk loads, the optimization switches drawn per query (stream B of TEST_SUITE_DESIGN.md); the answers must still equal the model's. More seeds: make soak SOAK_SEEDS=200
	set -o pipefail; build/soak --explore 1 $(SOAK_SEEDS) $(SOAK_ROUNDS) 2>&1 | grep -a '^SOAK\|^soak\|^    '
	set -o pipefail; build/soak --explore --mixed 1 $(SOAK_SEEDS) $(SOAK_ROUNDS) 2>&1 | grep -a '^SOAK\|^soak\|^    '
	# a seed that has caught the failure the guard of range arithmetic prevents (DESIGN_NOTES section 65; most seeds do not: about one in 150), run with the guard on, then OFF as a control that must fail
	set -o pipefail; build/soak_release 1 3 50 2>&1 | grep -a '^SOAK\|^soak: [0-9]'
	set -o pipefail; build/soak --mixed 144 1 100 2>&1 | grep -a '^SOAK\|^soak: [0-9]\|^    '
	python3 tools/soak/guard_control.py build/soak 144
	python3 tools/soak/seek_control.py $(CXX)
	# the counters close the soak (owner, 2027-01-02): one command for the behaviour checks, about a minute more
	$(MAKE) counters

# counters: the engine's traversal counters on the seeded mixed benchmark, compared EXACTLY with tools/bench/counters.baseline.json (TEST_SUITE_DESIGN.md 8.3; a difference is a change in what the engine does, not noise)
counters:
	python3 tools/bench/counters.py

# harden: the store test and a short soak under AddressSanitizer + UBSan with the standard library's
# checking on (bad iterators, out-of-range access, and a comparator that is not a strict weak ordering).
# The checking is chosen by the standard library the compiler uses (probed with a preprocessor run), not by the
# operating system: libc++ gets its hardened mode, libstdc++ gets _GLIBCXX_DEBUG. Override with HARDEN_DEFS=.
# a literal # inside $(shell) must reach the shell: GNU make 4.3 keeps the backslash of '\#', so spell it through a variable
H := \#
STDLIB_MACROS := $(shell echo '$(H)include <cstddef>' | $(CXX) -x c++ -std=c++20 -dM -E - 2>/dev/null)
ifneq ($(findstring _LIBCPP_VERSION,$(STDLIB_MACROS)),)
  HARDEN_DEFS ?= -D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_DEBUG
else ifneq ($(findstring __GLIBCXX__,$(STDLIB_MACROS)),)
  HARDEN_DEFS ?= -D_GLIBCXX_DEBUG -D_GLIBCXX_ASSERTIONS
else ifeq ($(origin HARDEN_DEFS),undefined)
  $(warning harden: neither libc++ nor libstdc++ was recognized from '$(CXX)', so 'make harden' runs the sanitizers without the library's checks; pass HARDEN_DEFS=)
endif
HARDEN_DEFS ?=
HARDEN_FLAGS = -std=c++20 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined $(HARDEN_DEFS) $(BOOST_INC) -iquote .
build/store_hard: qtl/store.h test.cpp $(wildcard qtl/*.h)
	mkdir -p build
	$(CXX) $(HARDEN_FLAGS) -DTEST_H='"qtl/store.h"' -o $@ test.cpp
build/soak_hard: tools/soak/soak.cpp $(wildcard qtl/*.h)
	mkdir -p build
	$(CXX) $(HARDEN_FLAGS) -o $@ tools/soak/soak.cpp
harden: build/store_hard build/soak_hard
	ASAN_OPTIONS=detect_leaks=0:handle_abort=1 build/store_hard < /dev/null > build/store_hard.out 2>&1; test $$? -eq 0 && echo "harden: store test OK" || { tail -5 build/store_hard.out; exit 1; }
	# the soak at the size of `make soak` (owner, 2027-01-02: "can soak be hardened?"; it was 10 seeds of 60 rounds, a third of the pinned profile): the PINNED profiles (the digest of the inputs is checked, so the inputs are the
	# same as the plain soak's) and the EXPLORE profiles, under the sanitizers and the library's checks. The control seeds (guard_control.py, seek_control.py) test the tests, not memory safety, and stay in `make soak`.
	ASAN_OPTIONS=detect_leaks=0:handle_abort=1 python3 tools/soak/digest_check.py build/soak_hard plain
	ASAN_OPTIONS=detect_leaks=0:handle_abort=1 python3 tools/soak/digest_check.py build/soak_hard mixed
	set -o pipefail; ASAN_OPTIONS=detect_leaks=0:handle_abort=1 build/soak_hard --explore 1 $(SOAK_SEEDS) $(SOAK_ROUNDS) 2>&1 | grep -a '^SOAK\|^soak\|ERROR: Addr\|^    '
	set -o pipefail; ASAN_OPTIONS=detect_leaks=0:handle_abort=1 build/soak_hard --explore --mixed 1 $(SOAK_SEEDS) $(SOAK_ROUNDS) 2>&1 | grep -a '^SOAK\|^soak\|ERROR: Addr\|^    '
	# the counters benchmarks, which nothing else sanitizes, built with the same flags: the counts must equal the recorded baseline exactly (a difference is undefined behaviour changing a result)
	COUNTERS_FLAGS="$(HARDEN_FLAGS)" ASAN_OPTIONS=detect_leaks=0:handle_abort=1 python3 tools/bench/counters.py

-include $(wildcard *.d)

.PHONY: all tests check check-all check-units check-corpora clean cleanlog info help soak harden
