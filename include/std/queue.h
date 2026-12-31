#pragma once
#include <std/io.h>
#include <stdatomic.h>

namespace std {
  /// A ring buffer for one producer and one consumer. The queue requires
  /// 64-byte alignment and borrows its slots for the lifetime of both ends.
  /// Copying an element leaves any pointers inside it borrowed.
  generic<T>
  typedef struct {
    alignas(64) _Atomic uint32_t written;
    alignas(64) _Atomic uint32_t read;
    alignas(64) Span<T> slots;
  } Queue;

  generic<T>
  impl Queue<T> {
    /// Starts an empty queue over caller-owned slots. A null base or a
    /// length that is zero or not a power of two returns `INVALID_ARGUMENT`.
    /// More than 2^31 slots or `PTRDIFF_MAX` bytes returns `TOO_LARGE`
    /// for an otherwise valid size. Failure leaves the queue unchanged.
    Status init(Self* self, Span<T> slots);

    /// Publishes a copy of `value` from the producer. Returns false without
    /// writing when the ring is full. The input must be separate from the ring.
    bool push(Self* self, T value);

    /// Copies the oldest element into `out` from the consumer and releases
    /// its slot. The output must be outside the ring. An empty queue
    /// returns false and leaves `out` unchanged.
    bool pop(Self* self, T* out);
  }

  /// Owns a nonblocking pipe. The consumer polls `reader` for readiness.
  /// Notifications may coalesce, so the queue determines how much work
  /// is pending. Operations return zero or a system error code.
  typedef struct {
    int reader, writer;
  } Wakeup;

  impl Wakeup {
    /// Opens a nonblocking pipe with close-on-exec on both ends.
    /// Returns zero on success or a system error with `self` unchanged.
    [[nodiscard]] int init(Self* self);

    /// Signals the consumer after publishing work. A full pipe already
    /// holds a notification and counts as success. An error leaves the
    /// published item in the queue, so retry only the notification.
    [[nodiscard]] int notify(const Self* self);

    /// Consumes all available notifications. Recheck the queue before
    /// waiting on `reader` to avoid missing work published during the drain.
    /// Returns `EPIPE` at end of input.
    [[nodiscard]] int drain(const Self* self);

    /// Closes both ends after the producer and consumer have stopped.
    /// Consumes both descriptors even when returning an error.
    [[nodiscard]] int close(Self* self);
  }

  /// Returns `reader`.
  impl Pollable for Wakeup;
}
