#pragma once
#include <std/memory.h>
#include <std/task.h>

namespace std {
  /// The tasks, stacks and helper threads of a loop.
  typedef struct LoopState LoopState;

  /// Runs every call on the thread that owns the loop, each with a stack of its
  /// own. A call gives way to the others when it waits. Initialize with
  /// `{.memory = &heap}` and end with `close`. The loop and its tasks belong
  /// to one thread. Only `io.blocking` uses others, up to four. Needs AArch64
  /// or x86-64. Link with the threads library.
  generic<A: Allocator>
  typedef struct {
    A* memory;
    /// Bytes for each stack, rounded up to whole pages. Zero means 256 KiB.
    /// Going past the end stops the program.
    size_t stack_size;
    [[celta::internal]] LoopState* state;
  } Loop;

  generic<A: Allocator>
  impl Io for Loop<A>;

  generic<A: Allocator>
  impl Loop<A> {
    /// Frees the stacks and joins the helper threads. Collect every task first.
    /// The loop can be used again.
    void close(Self* self);
  }
}
