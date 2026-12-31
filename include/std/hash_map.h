#pragma once
#include <std/hash.h>
#include <std/memory.h>
#include <std/span.h>

namespace std {
  /// One table slot. The key and value are meaningful only when `used` is true.
  generic<K, V>
  typedef struct {
    K key;
    V value;
    bool used;
  } HashEntry;

  /// Owns table storage and stores keys and values by shallow copy.
  /// Initialize with `{}` or set `seed` at initialization. Keep the seed
  /// stable and use the same allocator throughout. The caller manages
  /// resources referenced by keys and values.
  generic<K, V>
  typedef struct {
    Span<HashEntry<K, V>> slots;
    size_t count;
    uint64_t seed;
  } HashMap;

  generic<K: Key, V>
  impl HashMap<K, V> {
    /// Returns the total number of distinct keys the current table can
    /// hold before growing, including keys already present.
    size_t capacity(const Self* self);

    /// Returns a borrowed value pointer or `nullptr` if the key is absent.
    /// The pointer is valid until the next mutation of the map.
    const V* find(const Self* self, K key);

    /// Returns true if an entry was removed. Removal may move other
    /// entries and leaves capacity unchanged.
    bool remove(Self* self, K key);

    /// Drops all entries and ends all key borrows, retaining the seed
    /// and capacity. Takes time proportional to the number of slots.
    void clear(Self* self);
  }

  generic<K: Key, V>
  impl HashMap<K, V> {
    /// Releases the table through its original allocator and resets the
    /// count to zero. The seed survives. The caller owns any resources
    /// referenced by entries.
    void close(Self* self, Allocator* memory);

    /// Ensures room for `keys` distinct keys in total. Growth moves entries.
    /// An unsupported alignment returns `INVALID_ARGUMENT`, excessive size
    /// returns `TOO_LARGE`, and allocation failure returns `NO_MEMORY`.
    /// All failures leave existing entries and pointers intact.
    Status reserve(Self* self, Allocator* memory, size_t keys);

    /// Inserts a key and value or replaces both for an equal key.
    /// Replacement needs no allocation. For a `Bytes` key, keep the bytes
    /// alive and unchanged until replacement or removal. Failed growth
    /// propagates the error from `reserve` and preserves the map.
    Status put(Self* self, Allocator* memory, K key, V value);
  }
}
