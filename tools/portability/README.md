# macOS and the mapped store (questrel/dtree branch `blockport2`, 9cb6d81)

Checked on 2026-12-25 on an Apple Silicon Mac (16 KB pages), Apple clang 21, libc++, by building the three programs in `mapped/`
from a scratch checkout of `blockport2` (read-only fetch; nothing was pushed to questrel/dtree).

## What failed, and the fix

`mapped/mapped_test` died at once: the child that builds the file was killed by signal 10 (SIGBUS). `qtl/dtree_tx.h` maps every block
read-only and private, and a handler journals a 64 KB granule on the first write to it, then makes it writable. The handler is
installed for SIGSEGV only. **On macOS a write to a read-only mapping raises SIGBUS**, and its `si_code` is not `SEGV_ACCERR`
(seen: 1), so nothing caught it. `blockport2_macos_sigbus.patch` installs the same handler for SIGBUS on `__APPLE__`, accepts
any SIGBUS there (the address test against the regions keeps it to the store's own blocks), and restores the earlier
actions for both signals. Apply it with `git apply` in a checkout of `blockport2`.

## Results with the patch

- `mapped_test /tmp/x.map 20000` (builds in one process, checks in another): PASS, 0 wrong, file unchanged by the queries.
- `tx_test unit` 4 seeds x 400 rounds: 0 wrong (about 1,100 commits, 520 rollbacks, 285 rounds with leaf splits, reopenings, a second process reading).
- `tx_test kill` 2 seeds x 150 rounds (SIGKILL at a random moment): 0 wrong. `tx_test power` 2 seeds x 150 rounds (simulated power loss): 0 wrong.
- `filter_test 400 1`: 16,000 queries, 0 wrong.

## Not done, and expected trouble

- Without the patch `tx_test` and `mapped_test` cannot run on macOS at all.
- `shared_memory_allocator.h` close() still uses plain `fsync`; the power-loss durability of `F_FULLFSYNC` was written but cannot be tested without a real power cut.
- The saved block addresses are mapped with a hint only (`MAP_FIXED_NOREPLACE` is 0 on macOS), so a reader whose address space already uses that range is refused, not corrected. It worked here.
- A file made on Linux (4 KB minimum block) is not mappable on a 16 KB-page Mac, because `mmap` offsets must be page-aligned. Not tested.
- Intel Macs were not tried.
