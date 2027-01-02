# AGENTS.md - Agent Coding Guidelines for dtree

## Overview

dtree is a C++20 query template library providing fast DAG-based string searching. The codebase uses standard library coroutines (`<coroutine>`), Boost (spirit::X3, multiprecision, stacktrace), and self-testing headers.

---

## Build Commands

### Standard Build

```bash
make all                              # Build the test targets
make check                            # The incremental gate: only the units a change touches, on clang++ and g++ (tools/gates/run.py; TEST_SUITE_DESIGN.md 8.5)
make -B check-all                     # Build and run every test in tests-manifest, units in parallel (CHECK_JOBS, default 6; 1 = one at a time): the complete run for QA and before a push. Over half an hour one at a time, `sql` alone about 5 min of CPU. Per push: the gate on both compilers, the full run on ONE compiler (alternate), see TEST_SUITE_DESIGN.md 8.5
make soak                             # Randomized store-against-model run (about 4 min), ends with `make counters`; see CODEBASE_GUIDE.md
make harden                           # Store test + the soak at full size (pinned and explore profiles) + the counters benchmarks, all under ASan/UBSan and the library's checks (about 45 min on a loaded machine; clang++ or g++ by the library's own hardening)
make counters                         # The engine's traversal counters against the recorded baseline, exactly (about 1 min); `COUNTERS_FLAGS=...` adds compiler flags
make out.test.out                     # Build single test
```

### Run a Single Test

```bash
make string.test.out && ./string.test.out
make container.test.out && ./container.test.out
make number.test.out && ./number.test.out
make interval.test.out && ./interval.test.out
make expr.test.out && ./expr.test.out
make sql.test.out && ./sql.test.out
make store.test.out && ./store.test.out
make block.test.out && ./block.test.out
```

### Sanitizer Builds

```bash
make out.asan.test.out        # AddressSanitizer
make out.ubsan.test.out       # UndefinedBehaviorSanitizer  
make out.san.test.out         # All sanitizers combined
```

### Fuzzing

```bash
make expr.fuzz.out            # Build with fuzzer
```

### Cleanup

```bash
make clean                    # Remove build artifacts
make cleanlog                 # Remove *.log files
```

### Compiler Info

```bash
make info                     # Show CXX and CXXFLAGS
```

---

## Code Style Guidelines

### General Conventions

- **C++20** with `<coroutine>` — no external cppcoro dependency
- **Headers use `#pragma once`** — not include guards
- **Namespace**: `qtl::` for library code
- **No separate linting** — compile with sanitizers to catch issues

### Naming Conventions

- **Types/Classes**: PascalCase (e.g., `basic_ostream`, `lex::scalar`)
- **Functions**: snake_case (e.g., `strip_default_std`, `eval`)
- **Constants/Macros**: UPPER_SNAKE_CASE
- **Member variables**: suffix with underscore or `this_t` (e.g., `this_t` in rstr)

### File Organization

- **Headers in `qtl/` directory** — each header is self-contained
- **Self-testing headers** — test code inside `#if __INCLUDE_LEVEL__ + !defined __INCLUDE_LEVEL__ < 1+defined TEST_H`
- **test.cpp** is a driver that includes `TEST_H` — do not move test code out of headers

### Imports and Dependencies

```cpp
#include <string>
#include <vector>
#include <map>
#include <unordered_map>
#include <optional>
#include <regex>
#include <coroutine>  // C++20 coroutines

#include <boost/io/ios_state.hpp>
#include <boost/stacktrace.hpp>
#include <boost/tti/has_member_function.hpp>
```

- Boost (spirit::X3, multiprecision, stacktrace, TI)
- Standard library only for runtime — no external coroutine library

### Formatting

- **Indentation**: 2 spaces
- **Line width**: ~132 characters (see `fmtflags::width`)
- **Braces**: K&R style
- **Trailing newlines**: Required

### Error Handling

- Use `optional<T>` for nullable values
- Use exceptions sparingly — prefer explicit error returns
- `TRACE(x)` / `NOTRACE(x)` for debug output (NOTRACE silences individual traces)
- Exit with status codes for test failures

### Types and Templates

- Use `std::vector<T>`, `std::optional<T>`, `std::variant<Ts...>`
- Template parameters: `typename B`, `typename S`, etc.
- Avoid explicit type aliases where clear from context

### Expression System (tree.h / expr.h / operators.h)

- **OP_TABLE** (operators.h): X-macro defining all operators
- Adding a new operator: add one `X(...)` line to OP_TABLE; its last column is the range capability (`opaque` unless store.h §45 covers it)
- **Note**: OP_TABLE and parser are loosely coupled — adding to OP_TABLE does NOT automatically add parse rules
- `tree<C>` inherits from C: `tree<C>` IS a C plus vector of branches
- Use `lazyvec<A,V,P>` for lazy iteration

### Coroutines

- Use `recursive_generator<T>` from `std20_recursive_generator.hpp`
- Prefer `co_yield nested_gen` idiom for nested generator composition
- Watch for lifetime issues — see `store::lval::begin()` in store.h (single-construction fix)

### Interval / Kleen Logic

- Intervals use projective real line (RP¹) — ∞ is single point
- Boundary uses ±ε displacement (`ma` field: `infi` = -1, `supre` = +1)
- Kleen: `T` (true), `F` (false), `U` (unknown/maybe)
- Implicit conversion between `interval` and `kleen`

### Column Elision (store.h)

- Disabled by `#define NOELIDECOLUMN`, which now lives at the top of **path.h** (it must come before the four operators are compiled; until 2026-12-20 it was defined in store.h after path.h was included, which left them ON — see store.h §49)
- Operators: `row + path` (expand), `row % path` (compress)
- When re-enabling, test carefully against dedup and lattice-sharing

### Testing

- Each header contains its own `main()` and tests
- Build via `make <name>.test.out` — compiles header as top-level TU
- **Run tests**: `./string.test.out` (execute the binary after building)
- Tests that read from stdin are interactive/fuzz-driven (expr.test.out, store.test.out)
- Use sanitizers during development: `make *.san.test.out`
- Tests exit with status code 0 on success, non-zero on failure

---

## Key Files and Their Roles

| File | Role |
|------|------|
| `qtl/store.h` | Core: `store`, `lattice` (the map), `lval`, `route`, coroutine search, splitting, `erase_rows` |
| `qtl/block.h` | `block`: a leaf's rows as encoded bytes; `row_cursor`; `block_summary` |
| `qtl/lattice.h`, `qtl/row.h`, `qtl/path.h` | `vertex`, `splits`; `row`, `sample`; `path`, `requirements` |
| `qtl/expr.h` | Expression parsing and building |
| `qtl/tree.h` | tree<C>, operation<V>, lazyvec, op enum |
| `qtl/operators.h` | OP_TABLE X-macro defining all operators |
| `qtl/sql.h` | SQL parser and executor |
| `qtl/interval.h` | interval<T>, boundary types, kleen logic |
| `qtl/out.h` | Output formatting, operator<< for all types |
| `tools/bench/`, `tools/soak/` | Benchmarks (numbers in `tools/bench/BASELINE.md`) and the randomized soak |
| `qtl/std20_recursive_generator.hpp` | C++20 coroutine generator |

---

## Critical Gotchas

1. **`lex::scalar::operator double()` breaks default `<=>`** — explicit `row::operator<` required for sets (store.h line 294)
2. **`store::lval::begin()` lifetime trap** — must use single-construction form to avoid dangling reference (store.h line 3002)
3. **Interactive tests** — expr.test.out and store.test.out block on stdin; use EOF or external fuzz driver
4. **Multiple lattice paths** — deduplication required; `dedup_search` exists for this
5. **Do not modify the store while a query is reading it.** A query borrows a leaf's block (no copy); an insert or delete moves the bytes, and the search throws `std::runtime_error` rather than read stale memory. Collect the results first (SQL `DELETE` does).
6. **Reading must write nothing.** Const members of `block` only read; keep it so (a mapped-file reader maps privately and a write there is a page to journal). Test: store.h §57.
7. **`lex::string(std::string_view)` only views the bytes.** A scalar read out of a block points into the block's buffer; copy it (`row_cursor::own`/`expand`) before it outlives the block. Converting a `lex::string` to `std::string` *decodes*; `lex::string::_string(s)` gives the encoded bytes.
8. **The empty value is `''` and also the projective infinity.** Keep them apart (`interval::infinity()` carries a flag); `col > ''` and equality lookups must keep string order. Do not give the empty value special ordering in `<` or `==`. See DESIGN_NOTES §42. A STORED projective infinity is just the empty value: it sorts lowest (below the negative overflow code), so use the signed overflow codes for bounds and identities (DESIGN_NOTES §49).
9. **Sets of boundaries need a strict weak ordering** — use `boundary_order`, not `basic_boundary::operator<` (a pole is below everything and everything below it). `make harden` catches this.
10. **Time with CPU time and paired A/B runs**: the machine is often busy (wall-clock was off by 2x). Profile before optimising: the big costs were `std::regex` in number parsing and in the string iterator, not the leaves.
11. **macOS**: set `ASAN_OPTIONS=detect_leaks=0`; in zsh an unquoted variable is not word-split; `/usr/bin/sample` (not a Python `sample`) profiles.

---

## Documentation

- `CODEBASE_GUIDE.md` — detailed architecture and design (start with "Leaves are blocks")
- `DESIGN_NOTES.md` §42 — what the engine does now and why; `tools/bench/BASELINE.md` — measurements
- `SANITIZER_FUZZ_DEBUG_GUIDE.md` — debugging and fuzzing instructions
- `CONCEPTS.md` — high-level architectural overview
