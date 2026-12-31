#ifndef CELTA_STD_SPAN_H
#define CELTA_STD_SPAN_H

#include <std/status.h>
#include <stddef.h>
#include <stdint.h>

namespace std {
  /// Borrows `len` contiguous elements of type `T`. The backing storage must
  /// remain valid for the lifetime of the span and any slices derived from it.
  generic<T>
  typedef struct {
    T* data;
    size_t len;
  } Span;

  generic<T>
  impl Span<T> {
    /// Returns a pointer to element `index`, or `nullptr` if the index is
    /// outside the span or the byte offset exceeds `PTRDIFF_MAX`.
    T* at(const Self* self, size_t index);

    /// Borrows `count` elements starting at `start`. The output may be
    /// the original span. An empty slice at the end keeps the end pointer.
    /// An invalid range or excessive byte offset returns `OUT_OF_RANGE`
    /// and leaves `out` unchanged.
    Status slice(const Self* self, size_t start, size_t count, Self* out);

    /// Borrows the same elements through a read-only view without copying.
    Span<const T> view(const Self* self);
  }

  /// A read-only byte span. Embedded zeros count toward its length.
  /// The literal b"A\0B" borrows three bytes with static storage duration.
  typedef Span<const uint8_t> Bytes;

  /// A writable byte span. Its length is the number of available bytes.
  typedef Span<uint8_t> Buffer;
}

#endif
