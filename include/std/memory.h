#pragma once
#include <std/span.h>

namespace std {
  /// Describes one allocation in bytes, with the requested size and alignment.
  /// `{}` is empty. Copies alias the same storage. Only one descriptor may
  /// release it, and other copies become stale after a resize or release.
  typedef struct {
    void* data;
    size_t size;
    size_t alignment;
  } MemoryChunk;

  /// Uses the C heap. Initialize with `{}`. Newly allocated bytes and the
  /// extra space after growth may contain arbitrary data.
  typedef struct {
    unsigned char reserved;
  } Heap;

  /// Allocates sequentially from a borrowed buffer. The last block can grow
  /// in place. Growing an earlier block may move it. Individual frees leave
  /// the cursor in place. The caller retains the buffer and keeps the arena
  /// at a stable address while allocations are live.
  typedef struct {
    unsigned char* data;
    size_t capacity;
    size_t used;
  } Arena;

  /// Manages byte allocations through their original context. The caller
  /// keeps the context alive and passes the current descriptor to `resize`
  /// and `free`, stored outside the allocation it describes.
  interface Allocator {
    /// Returns storage for `size` bytes or `{}` on failure.
    /// Size must be in `1..PTRDIFF_MAX`. Alignment must be a power of two.
    /// All allocators support alignments through `alignof(max_align_t)`.
    /// The caller initializes the bytes unless the allocator guarantees zeros.
    MemoryChunk alloc(Self* self, size_t size, size_t alignment);

    /// Resizes a live allocation, keeping its alignment and the first
    /// `min(old_size, size)` bytes. On success, rebuild pointers from the
    /// updated descriptor. An empty chunk or zero size fails. Any failure
    /// returns false and preserves the descriptor and its contents.
    bool resize(Self* self, MemoryChunk* chunk, size_t size);

    /// Ends the allocation and clears `chunk`. An empty chunk is harmless.
    /// All pointers into the released allocation become invalid, even if
    /// the allocator defers reclaiming the space.
    void free(Self* self, MemoryChunk* chunk);
  }

  /// Allocates space for `count` elements. The caller initializes them
  /// and releases the complete span with `free_span`. Zero elements yield
  /// an empty span and `OK` without allocating. An excessive byte count
  /// returns `TOO_LARGE`. Allocation failure returns `NO_MEMORY`. Both
  /// failures leave `out` unchanged.
  generic<T>
  Status alloc_span(Allocator* memory, size_t count, Span<T>* out);

  /// Releases the entire span returned by `alloc_span` through the same
  /// allocator and clears `items`. The original length determines the
  /// allocation size. Passing a slice violates this requirement.
  generic<T>
  void free_span(Allocator* memory, Span<T>* items);

  /// Overwrites `size` writable bytes with zeros using volatile stores.
  /// `data` may be null for a zero-length range. Other copies survive.
  void memory_erase(void* data, size_t size);

  impl Allocator for Heap;

  impl Allocator for Arena;

  impl Arena {
    /// Borrows `size` bytes of writable storage suitable for the objects
    /// to be allocated. A null buffer or size above `PTRDIFF_MAX` leaves
    /// an empty arena.
    void init(Self* self, void* data, size_t size);

    /// Reclaims all space and invalidates every allocation and view.
    /// The backing buffer stays with its owner and retains the old bytes.
    void reset(Self* self);
  }

#if defined(__APPLE__) || defined(__linux__)

  /// Owns a virtual address range on macOS and Linux. Start with `{}`.
  /// Allocations and newly exposed bytes are zeroed. Alignments up to 4096
  /// are supported. Only the last block can resize, always in place.
  ///
  /// Only live allocation bytes may be accessed. Moving the descriptor
  /// requires ending all borrows of it and all marks, then clearing the
  /// original. Keep it outside the mapping for `reset`, `erase`, and `close`.
  typedef struct {
    unsigned char* base;
    size_t reserved;
    size_t committed;
    size_t used;
    size_t high_water;
    size_t commit_step;
  } VirtualArena;

  /// A single-use position in one virtual arena. A mark expires when its
  /// scope ends, even if later allocations reuse the same offset.
  typedef struct {
    const VirtualArena* owner;
    size_t used;
  } ArenaMark;

  impl Allocator for VirtualArena;

  impl VirtualArena {
    /// Reserves at least `reserve` bytes, rounded up to whole pages.
    /// Pages become accessible as allocations grow. A zero request or a
    /// live arena returns `INVALID_ARGUMENT`. Rounding overflow returns
    /// `TOO_LARGE`, a failed mapping returns `NO_MEMORY`, and a page size
    /// query failure returns `MEMORY_ERROR`. Failure preserves the descriptor.
    Status init(Self* self, size_t reserve);

    /// Saves the current cursor. Rewind marks once each in reverse order.
    /// Allocations that predate a mark must keep their size until rewind.
    ArenaMark mark(const Self* self);

    /// Reclaims all allocations since `mark`, invalidating their views
    /// and nested marks. A foreign mark or one beyond the cursor returns
    /// `INVALID_ARGUMENT` without changing the arena. Expired marks can
    /// escape detection after the arena reuses an offset.
    Status rewind(Self* self, ArenaMark mark);

    /// Invalidates every allocation, view, and mark, keeping committed
    /// pages for reuse. The descriptor must be outside the mapping.
    void reset(Self* self);

    /// Zeroes all bytes up to the cursor, including padding, then resets
    /// the arena. Previously reclaimed ranges beyond the cursor are excluded.
    /// The descriptor must be outside the mapping.
    void erase(Self* self);

    /// Unmaps the region and clears its descriptor, which must reside
    /// outside the region. End all borrows first. An unopened arena returns
    /// `INVALID_ARGUMENT`. A failed unmap returns `MEMORY_ERROR` and leaves
    /// the descriptor intact.
    Status close(Self* self);
  }

  /// Borrows a virtual arena and moves blocks that cannot grow in place.
  /// Old storage occupies space until the arena reclaims it. Rewinding
  /// past a move invalidates the new block, even for an older collection.
  typedef struct {
    VirtualArena* arena;
  } MovingArena;

  impl Allocator for MovingArena;
#endif
}
