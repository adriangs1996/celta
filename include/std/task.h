#pragma once
#include <std/io.h>

namespace std {
  /// A function call that can run later. The compiler builds it from
  /// `io.async(fn, args...)` and the other operations that take a function.
  /// Copy `args` before the call that supplied it returns.
  typedef struct {
    void (*run)(const void* args, void* result);
    Bytes args;
    size_t result_size;
    /// The alignment that both `args` and the result need.
    size_t alignment;
  } Call;

  /// A running call. Each executor defines its own.
  typedef struct Task Task;

  /// What a task waits for. With `handle` at -1 it only waits for the time.
  typedef struct {
    int handle;
    bool write;
    /// Nanoseconds of the clock that `after` reads. `UINT64_MAX` never expires.
    uint64_t deadline;
  } Event;

  /// Runs calls and waits. Programs use `io.async`, `io.concurrent` and
  /// `io.blocking`. Only an executor or a wrapper touches these operations.
  interface Io {
    /// Copies the arguments of `call` and starts it. Returns null if
    /// it cannot, without having run anything.
    Task* start(Self* self, const Call* call);

    /// Waits for `task`, copies its result and frees it.
    void finish(Self* self, Task* task, void* result);

    /// Asks `task` to stop. From then on its waits return `CANCELLED`.
    void stop(Self* self, Task* task);

    /// Returns `OK` when the handle is ready, or at the deadline without
    /// a handle. A handle that is not ready at the deadline gives `TIMED_OUT`.
    /// Once the current task has been asked to stop, returns `CANCELLED`.
    /// `IO_ERROR` means the system cannot watch that many handles.
    Status wait(Self* self, const Event* event);

    /// Runs a call that may block the thread and returns when it ends.
    /// Other tasks keep running. A request to stop does not interrupt it.
    void offload(Self* self, const Call* call, void* result);
  }

  /// The result of a call that may still be running. Collect it with `await`
  /// or `cancel` before the arguments it borrowed go away.
  generic<R, I: Io>
  typedef struct {
    [[celta::internal]] I* io;
    [[celta::internal]] Task* task;
    [[celta::internal]] R result;
  } Future;

  generic<R, I: Io>
  impl Future<R, I> {
    /// Waits for the call and returns its result. Repeating it returns
    /// the same result.
    R await(Self* self);

    /// Asks the call to stop, waits for it and returns its result. The call
    /// may have ended before noticing. Does nothing after `await`.
    R cancel(Self* self);
  }

  /// `io.async(fn, args...)` starts `fn`. If the executor cannot take it,
  /// runs it before returning. Never fails.
  generic<R, I: Io>
  [[nodiscard]] Future<R, I> async(I* io, const Call* call);

  /// `io.concurrent(&job, fn, args...)` starts `fn` or returns `FULL` without
  /// running it. Use it for calls that wait for each other.
  generic<R, I: Io>
  [[nodiscard]] Status concurrent(I* io, Future<R, I>* job, const Call* call);

  /// `io.blocking(fn, args...)` runs a call that may block the thread, such
  /// as a disk read or a long computation, while other tasks keep running.
  generic<R>
  R blocking(Io* io, const Call* call);

  /// The time `ns` nanoseconds from now, for `Event.deadline`. A sum that
  /// does not fit, or a clock that fails, gives `UINT64_MAX`.
  uint64_t after(uint64_t ns);

  /// Lets other tasks run for `ns` nanoseconds. Returns `CANCELLED` early
  /// if the current task is asked to stop. Zero only yields.
  Status sleep(Io* io, uint64_t ns);

  /// Runs every call in place, on the caller's thread. Initialize with `{}`.
  typedef struct {
    unsigned char reserved;
  } Direct;

  impl Io for Direct;

  /// Waits until `source` has something to read or has ended. Returns `OK`
  /// at once without a handle.
  Status readable(Io* io, const Pollable* source);

  /// Waits until `sink` accepts data. Returns `OK` at once without a handle.
  Status writable(Io* io, const Pollable* sink);

  /// Borrows a source or sink and waits for it through `io` instead of returning
  /// `WOULD_BLOCK`. Without a handle, each operation goes through `io.blocking`.
  /// Yields now and then, so data that never stops cannot hold the thread.
  generic<S: Pollable, I: Io>
  typedef struct {
    S* source;
    I* io;
    [[celta::internal]] unsigned turns;
  } Stream;

  generic<S: Pollable, I: Io>
  Stream<S, I> stream(I* io, S* source);

  /// Also reports what ended a wait, such as `CANCELLED` or `TIMED_OUT`.
  generic<S: Reader & Pollable, I: Io>
  impl Reader for Stream<S, I>;

  /// Also reports what ended a wait, such as `CANCELLED` or `TIMED_OUT`.
  generic<S: Writer & Pollable, I: Io>
  impl Writer for Stream<S, I>;

  /// Borrows another `Io` and ends its waits with `TIMED_OUT` from `at` on.
  /// Initialize with `{.io = &io, .at = std::after(ns)}`. A call that is
  /// already in `blocking` runs to its end.
  generic<I: Io>
  typedef struct {
    I* io;
    uint64_t at;
  } Deadline;

  generic<I: Io>
  impl Io for Deadline<I>;
}
