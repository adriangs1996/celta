#pragma once
#include <std/span.h>

namespace std {
  /// Defines which keys are interchangeable in a hash table.
  /// Equal keys must have the same hash for a given seed. Both operations
  /// must remain stable while a key is in the table.
  interface Key {
    /// Combines the seed with the parts of the key used by `equal`.
    /// Distinct keys may yield the same hash.
    uint64_t hash(const Self* self, uint64_t seed);

    /// Returns whether both values denote the same key. Equality must
    /// be reflexive, symmetric, and transitive.
    bool equal(const Self* self, const Self* other);
  }

  impl Key for bool;
  impl Key for char;
  impl Key for signed char;
  impl Key for unsigned char;
  impl Key for short;
  impl Key for unsigned short;
  impl Key for int;
  impl Key for unsigned;
  impl Key for long;
  impl Key for unsigned long;
  impl Key for long long;
  impl Key for unsigned long long;

  /// Compares byte contents. The backing bytes must stay alive and
  /// unchanged while the key is stored.
  impl Key for Bytes;

  /// Distributes the input bits across a 64-bit hash. For a composite key,
  /// combine the seed and the fields used for equality before mixing.
  uint64_t hash_mix(uint64_t h);

  /// Hashes the contents of `key` with `seed`, including embedded zeros.
  /// An empty key yields `hash_mix(seed)`. The value depends on the byte order
  /// and may change between versions: do not store it or send it elsewhere.
  uint64_t hash_bytes(Bytes key, uint64_t seed);
}
