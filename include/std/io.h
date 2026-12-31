#pragma once
#include <std/span.h>

namespace std {
  /// The number of bytes transferred by one read or write and its status.
  /// For a nonempty request, `OK` means at least one byte moved. Every other
  /// status means zero bytes moved. An empty request always returns `{0, OK}`.
  typedef struct [[nodiscard]] {
    size_t count;
    Status status;
  } IOResult;

  /// A byte source that may return fewer bytes than requested.
  /// A short read can be followed by more data. Only `EOF_REACHED` signals
  /// the end of the input.
  interface Reader {
    /// Fills a prefix of `dst` and returns its length in bytes.
    /// An empty buffer succeeds without probing the source. After making
    /// progress, the reader reports any pending condition on a later call.
    /// `WOULD_BLOCK` means the caller can retry when input is ready.
    IOResult read(Self* self, Buffer dst);
  }

  /// A byte sink that may accept only part of a request.
  /// A buffered writer copies the bytes it accepts before returning.
  /// The caller can reuse those bytes immediately.
  interface Writer {
    /// Accepts a prefix of `src` and returns its length in bytes.
    /// An empty request succeeds without touching the sink. After making
    /// progress, the writer defers any pending condition to a later call.
    /// `WOULD_BLOCK` means the caller can retry when the sink is writable.
    IOResult write(Self* self, Bytes src);
  }

  /// A source or sink that the system can wait for.
  interface Pollable {
    /// Returns the system handle to wait on, or -1 if waiting has no
    /// meaning. The system always reports a disk file as ready.
    int handle(const Self* self);
  }

  /// Provides separate time sources for measuring intervals and recording
  /// calendar timestamps. Each reading is valid only on `OK`.
  interface Clock {
    /// Stores nanoseconds from a fixed, unspecified origin in `ns`.
    /// The difference between two readings on the same clock measures elapsed time.
    Status monotonic_ns(Self* self, uint64_t* ns);

    /// Stores milliseconds since the Unix epoch in `ms`.
    /// Clock adjustments can move this time backwards.
    Status wall_ms(Self* self, int64_t* ms);
  }

  /// A source of random bytes supplied by the caller's context.
  interface Random {
    /// Returns `OK` once all of `dst` contains random bytes.
    /// A failed call may have written a prefix. Discard the entire buffer.
    Status fill(Self* self, Buffer dst);
  }

  /// Uses the operating system for time and random bytes. Initialize with `{}`.
  /// On `IO_ERROR`, `error` holds the system error code until the next failure.
  /// Clock readings that exceed the output range return `TOO_LARGE`.
  typedef struct {
    int error;
  } System;

  impl Clock for System;

  impl Random for System;

  /// Removes the transferred prefix from a nonempty `pending` view.
  /// A zero count with `OK`, an excessive count, or any progress with a
  /// failure status returns `IO_ERROR`. A valid failure propagates its status.
  /// Only success changes the view.
  generic<T>
  Status advance_io(Span<T>* pending, IOResult result);

  /// Reads until `pending` is full or the reader stops making progress.
  /// Each read shrinks the view to the unfilled suffix. An empty view
  /// returns `OK` without another read. After `WOULD_BLOCK`, keep the buffer
  /// alive and retry with that suffix when input is ready. An inconsistent
  /// count or status returns `IO_ERROR` without advancing past that read.
  Status read_all(Reader* reader, Buffer* pending);

  /// Writes until the writer accepts every byte or stops making progress.
  /// Each write shrinks `pending` to the unaccepted suffix. After `WOULD_BLOCK`,
  /// keep those bytes alive and retry with that suffix when writable.
  /// An inconsistent result returns `IO_ERROR` without counting that write.
  /// `OK` leaves an empty view. A buffered writer may still need flushing.
  Status write_all(Writer* writer, Bytes* pending);
}
