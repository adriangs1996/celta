#pragma once
#include <std/memory.h>
#include <std/task.h>
#include <stdatomic.h>

namespace std {
  /// Runs each call on a thread of its own. Initialize with
  /// `{.memory = &heap, .limit = n}`. Beyond `limit` calls at once, or without
  /// memory or threads, `async` runs in place and `concurrent` returns `FULL`.
  /// Any thread may use it, so `memory` must also accept several threads.
  /// Each running call also keeps a pipe open. Link with the threads library.
  generic<A: Allocator>
  typedef struct {
    A* memory;
    size_t limit;
    /// How many calls have started and are not collected yet.
    _Atomic size_t running;
  } Threads;

  generic<A: Allocator>
  impl Io for Threads<A>;
}
