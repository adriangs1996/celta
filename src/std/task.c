#include <std/task.h>
#include <stdckdint.h>

namespace std {
  generic<R, I: Io>
  impl Future<R, I> {
    R await(Self* self) {
      if (self.task) {
        self.io.finish(self.task, &self.result);
        self.task = nullptr;
      }

      return self.result;
    }

    R cancel(Self* self) {
      if (self.task) {
        self.io.stop(self.task);
      }

      return self.await();
    }
  }

  generic<R, I: Io>
  Future<R, I> async(I* io, const Call* call) {
    Future<R, I> job = {.io = io, .task = io.start(call)};

    if (!job.task) {
      call.run(call.args.data, &job.result);
    }

    return job;
  }

  generic<R, I: Io>
  Status concurrent(I* io, Future<R, I>* job, const Call* call) {
    *job = (Future<R, I>){.io = io, .task = io.start(call)};
    return job.task ? OK : FULL;
  }

  generic<R>
  R blocking(Io* io, const Call* call) {
    R result;

    io.offload(call, &result);
    return result;
  }

  uint64_t after(uint64_t ns) {
    System clock = {};
    uint64_t now;
    if (clock.monotonic_ns(&now) != OK || ckd_add(&now, now, ns)) {
      return UINT64_MAX;
    }

    return now;
  }

  Status sleep(Io* io, uint64_t ns) {
    return io.wait(&(Event){.handle = -1, .deadline = after(ns)});
  }

  Status readable(Io* io, const Pollable* source) {
    int handle = source.handle();

    return handle < 0 ? OK : io.wait(&(Event){handle, false, UINT64_MAX});
  }

  Status writable(Io* io, const Pollable* sink) {
    int handle = sink.handle();

    return handle < 0 ? OK : io.wait(&(Event){handle, true, UINT64_MAX});
  }

  generic<S: Pollable, I: Io>
  Stream<S, I> stream(I* io, S* source) {
    return (Stream<S, I>){.source = source, .io = io};
  }

  enum {
    TURNS = 64,
  };

  // Ceder también es la ocasión de ver una cancelación.
  generic<S: Pollable, I: Io>
  static Status take_turn(Stream<S, I>* stream) {
    bool yields = ++stream.turns % TURNS == 0 || stream.source.handle() < 0;

    return yields ? sleep(stream.io, 0) : OK;
  }

  generic<S: Reader & Pollable, I: Io>
  impl Reader for Stream<S, I> {
    IOResult read(Self* self, Buffer dst) {
      Status status = take_turn(self);

      while (status == OK) {
        if (self.source.handle() < 0) {
          return self.io.blocking(self.source.read, dst);
        }

        IOResult result = self.source.read(dst);
        if (result.status != WOULD_BLOCK) {
          return result;
        }

        status = readable(self.io, self.source);
      }

      return (IOResult){0, status};
    }
  }

  generic<S: Writer & Pollable, I: Io>
  impl Writer for Stream<S, I> {
    IOResult write(Self* self, Bytes src) {
      Status status = take_turn(self);

      while (status == OK) {
        if (self.source.handle() < 0) {
          return self.io.blocking(self.source.write, src);
        }

        IOResult result = self.source.write(src);
        if (result.status != WOULD_BLOCK) {
          return result;
        }

        status = writable(self.io, self.source);
      }

      return (IOResult){0, status};
    }
  }

  generic<I: Io>
  impl Io for Deadline<I> {
    Task* start(Self* self, const Call* call) {
      return self.io.start(call);
    }

    void finish(Self* self, Task* task, void* result) {
      self.io.finish(task, result);
    }

    void stop(Self* self, Task* task) {
      self.io.stop(task);
    }

    Status wait(Self* self, const Event* event) {
      if (self.at >= event.deadline) {
        return self.io.wait(event);
      }

      Status status = self.io.wait(&(Event){event.handle, event.write, self.at});
      bool late = event.handle < 0 || after(0) >= self.at;

      return status == OK && late ? TIMED_OUT : status;
    }

    void offload(Self* self, const Call* call, void* result) {
      self.io.offload(call, result);
    }
  }
}
