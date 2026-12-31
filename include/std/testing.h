#pragma once
#include <std/memory.h>
#include <std/task.h>

namespace std {
  /// Opaque bookkeeping retained by a tracking allocator until reset.
  typedef struct TrackingRecord TrackingRecord;

  /// Test allocator that wraps any other, tracks live blocks and quarantines
  /// retired ones. Initialize with `{.backing = &heap}` and keep a single
  /// owner. Memory use grows with the total bytes allocated between resets.
  generic<A: Allocator>
  typedef struct {
    A* backing;
    TrackingRecord* records;
    size_t live_count;
    size_t live_bytes;
    size_t errors;
  } Tracking;

  /// Test allocator that wraps any other and rejects one allocation or resize
  /// by request index. Frees always reach `backing` and do not count as attempts.
  generic<A: Allocator>
  typedef struct {
    A* backing;
    size_t fail_at;
    size_t attempts;
  } Failing;

  generic<A: Allocator>
  impl Allocator for Tracking<A>;

  generic<A: Allocator>
  impl Allocator for Failing<A>;

  generic<A: Allocator>
  impl Tracking<A> {
    /// Returns `MEMORY_ERROR` for live allocations, recorded misuse, damaged
    /// guards, or changes to the retired byte pattern. Run before `reset`.
    /// Reads of retired memory can go undetected without instrumentation.
    Status check(const Self* self);

    /// Frees all tracked storage, including leaked and quarantined blocks,
    /// and clears the counters. Keeps `backing`. All outstanding pointers become invalid.
    void reset(Self* self);
  }

  generic<A: Allocator>
  impl Failing<A> {
    /// Borrows `backing` and restarts the attempt count at zero. Request
    /// `fail_at` fails once. With `SIZE_MAX`, all requests pass through
    /// and `attempts` counts them. Keep `backing` alive throughout.
    void init(Self* self, A* backing, size_t fail_at);
  }

  /// Test `Io` that wraps any other and answers `CANCELLED` from one wait on,
  /// by index. Shows what a function does when it is stopped at each point.
  generic<I: Io>
  typedef struct {
    I* backing;
    size_t stop_at;
    size_t waits;
  } Interrupting;

  generic<I: Io>
  impl Io for Interrupting<I>;

  generic<I: Io>
  impl Interrupting<I> {
    /// Borrows `backing` and restarts the count at zero. With `SIZE_MAX`,
    /// every wait passes through and `waits` counts them.
    void init(Self* self, I* backing, size_t stop_at);
  }
}
