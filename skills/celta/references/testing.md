# Testing allocation failures

Include `<std/testing.h>` and link `CELTA::testing` only in test targets. `install.sh`
provides both. If the target is missing, the SDK was built with `CELTA_BUILD_TESTING=OFF`.

```cmake
include(CTest)
add_executable(core_test tests/core.c)
target_link_libraries(core_test PRIVATE core CELTA::testing)
add_test(NAME core COMMAND core_test)
```

Keep the consumer
generic over `std::Allocator` so both the production context and the tests run
the same operation. [Run a failure sweep and retry](testing.c).

1. Choose public inputs covering empty, ordinary, growth, size limit and partial
   progress. Establish the expected data and cleanup with the real context.
2. For each input start a fresh `std::Tracking<std::Heap> tracker = {.backing = &heap}` per
   iteration. Both contexts wrap any allocator, so replace `std::Heap` with the one
   under test. Initialize `std::Failing<std::Tracking<std::Heap>>` with
   `init(&tracker, i)`. It fails one
   zero-based allocation or resize. `SIZE_MAX` disables injection.
3. Check what the caller observes on failure, including preserved data and output
   parameters. Where the operation permits retry, prove it succeeds. Release
   successful outputs through the original context on every path.
4. Check `tracker.check() == std::OK` **before** `tracker.reset()`. Reset also
   reclaims leaks. Stop when `i >= failing.attempts`, even if the operation could
   recover from an earlier failure. Avoid assertions on internal allocation counts,
   growth factors or addresses unless guaranteed by the contract.

For code that takes `std::Io`, sweep cancellation the same way. Start
`std::Interrupting<std::Direct>` with `init(&direct, i)`, which cancels wait `i` and all
later ones, and stop when `i >= interrupting.waits`.

Tracking only observes calls routed through it. Exercise real arena limits, stale
views and release paths separately with ASan and UBSan. Use branch coverage to
find missing inputs. Keep instrumentation outside production.
