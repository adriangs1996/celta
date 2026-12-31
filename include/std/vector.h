#pragma once
#include <std/memory.h>
#include <std/span.h>

namespace std {
  /// A growable array that owns its storage. Initialize with `{}` and use
  /// the same allocator for growth and release. A reallocation invalidates
  /// borrowed pointers and spans. The caller manages resources held by elements.
  generic<T>
  typedef struct {
    T* data;
    size_t len;
    size_t capacity;
  } Vector;

  generic<T>
  impl Vector<T> {
    /// Borrows the first `len` elements for reading and writing. Growth
    /// that relocates the array invalidates the span.
    Span<T> span(const Self* self);

    /// Borrows the first `len` elements for reading. Growth that relocates
    /// the array invalidates the view.
    Span<const T> view(const Self* self);

    /// Returns a borrowed pointer to element `index`, or `nullptr` if
    /// `index >= len`. Spare capacity is outside the accessible range.
    T* at(const Self* self, size_t index);

    /// Drops all elements in constant time, retaining the allocation and
    /// leaving the old bytes in place.
    void clear(Self* self);

    /// Appends a copy of `value` without allocating. Returns `FULL` and
    /// leaves the vector unchanged if there is no spare slot.
    Status push_assume_capacity(Self* self, T value);

    /// Copies the last element into `out` and shortens the vector.
    /// An empty vector returns `OUT_OF_RANGE` and leaves `out` unchanged.
    Status pop(Self* self, T* out);

    /// Keeps the first `len` elements and retains capacity. A length
    /// greater than the current length returns `OUT_OF_RANGE` without changes.
    Status truncate(Self* self, size_t len);

    /// Removes the element at `index` and shifts later elements left by one.
    /// An invalid index returns `OUT_OF_RANGE` without changes.
    Status remove(Self* self, size_t index);

    /// Transfers the entire allocation, including spare capacity, to the
    /// caller and empties the vector. The caller releases the returned
    /// chunk through the original allocator. An unallocated vector yields `{}`.
    MemoryChunk take_chunk(Self* self);
  }

  generic<T>
  impl Vector<T> {
    /// Ensures room for at least `count` elements in total without changing
    /// the length. Growth may relocate the array. Returns `TOO_LARGE` for
    /// a byte count above `PTRDIFF_MAX`, `INVALID_ARGUMENT` for alignment
    /// above `alignof(max_align_t)`, or `NO_MEMORY` if allocation or resize
    /// fails. All failures preserve the vector.
    Status reserve(Self* self, Allocator* memory, size_t count);

    /// Appends a copy of `value`, growing the array if needed. The value
    /// may come from the vector itself. A growth failure propagates the
    /// status from `reserve` or `TOO_LARGE` and leaves the vector unchanged.
    Status push(Self* self, Allocator* memory, T value);

    /// Appends a copy of `items`, which may be a slice of this vector
    /// even when growth moves the array. Failure leaves the vector intact.
    Status append(Self* self, Allocator* memory, Span<const T> items);

    /// Increases the length by `count` and lends the new slots through `out`.
    /// Initialize them before reading, or use `truncate` to drop unused slots.
    /// Growth may move the array. Failure preserves both the vector and `out`.
    Status extend(Self* self, Allocator* memory, size_t count, Span<T>* out);

    /// Releases the backing allocation through its original allocator and
    /// empties the vector. The caller releases resources held by elements.
    void close(Self* self, Allocator* memory);
  }
}
