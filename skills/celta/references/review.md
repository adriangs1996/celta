# Reviewing a change

Check the affected contracts against the SDK used by the build.

- **Boundary.** Check shared headers with their actual consumers and compile flags.
  Use a C ABI between independent binaries.
- **Lifetime.** Trace the original allocator through resize, transfer and free.
  Look for views used after relocation, reset or scope exit, mutable byte keys,
  map results used after mutation and resources discarded by clearing containers.
- **Failure.** Check limits before size arithmetic, pointer movement and reads.
  Verify which outputs must survive rejection. [Check a failed slice and an
  empty final slice](review.c). Reproduce allocation failures with
  the test allocators when the client accepts an allocator.
- **Progress.** Check that partial I/O consumes each prefix once, waiting retains
  the suffix, and every future ends in `await` or `cancel` on every path. On a
  `std::Loop`, look for calls that block the thread outside `io.blocking`.
- **Migration.** Compare zero-size, error, alignment and ownership contracts.
  Check the callers that depend on them.
