#include <std/hash.h>
#include <std/hash_map.h>
#include <std/text.h>
#include <std/vector.h>
#include <string.h>

#define INTEGER_KEY                                 \
  uint64_t hash(const Self* self, uint64_t seed) {  \
    return hash_mix(seed ^ (uint64_t)*self);        \
  }                                                 \
  bool equal(const Self* self, const Self* other) { \
    return *self == *other;                         \
  }

// Un archivo reúne las colecciones para que sus cuerpos se integren sin LTO.
namespace std {
  uint64_t hash_mix(uint64_t h) {
    h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ull;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebull;
    return h ^ (h >> 31);
  }

  // The folded multiply of wyhash (public domain). The upper half brings the high
  // bits down: an odd factor alone would leave bit 63 where it is, and two flips cancel.
  static uint64_t fold(uint64_t a, uint64_t b) {
    auto product = (unsigned _BitInt(128))a * b;

    return (uint64_t)product ^ (uint64_t)(product >> 64);
  }

  static uint64_t word_at(Bytes key, size_t index) {
    uint64_t word;

    memcpy(&word, key.at(index), sizeof word);
    return word;
  }

  uint64_t hash_bytes(Bytes key, uint64_t seed) {
    constexpr uint64_t A = 0x9e3779b97f4a7c15, B = 0xe7037ed1a0b428db;

    if (!key.len) {
      return hash_mix(seed);
    }

    uint64_t h = seed * B, last = 0;
    size_t i = 0;

    for (; key.len - i > 16; i += 16) {
      h = fold(h ^ word_at(key, i), A) + fold(h ^ word_at(key, i + 8), B);
    }

    if (key.len - i > 8) {
      h = fold(h ^ word_at(key, i), A);
    }

    if (key.len >= 8) {
      last = word_at(key, key.len - 8); // It may repeat bytes already read.
    } else {
      for (; i < key.len; ++i) {
        last = last << 8 | *key.at(i);
      }
    }

    return fold(fold(h ^ last, A) ^ key.len, B);
  }

  generic<T>
  impl Span<T> {
    T* at(const Self* self, size_t index) {
      if (index >= self.len || index > PTRDIFF_MAX / sizeof(T)) {
        return nullptr;
      }
#pragma clang unsafe_buffer_usage begin
      return &self.data[index];
#pragma clang unsafe_buffer_usage end
    }

    Status slice(const Self* self, size_t start, size_t count, Self* out) {
      if (start > self.len || count > self.len - start ||
          start > PTRDIFF_MAX / sizeof(T)) {
        return OUT_OF_RANGE;
      }
#pragma clang unsafe_buffer_usage begin
      out.data = start ? self.data + start : self.data;
#pragma clang unsafe_buffer_usage end
      out.len = count;
      return OK;
    }

    Span<const T> view(const Self* self) {
      return (Span<const T>){self.data, self.len};
    }
  }

  generic<T>
  Status alloc_span(Allocator* memory, size_t count, Span<T>* out) {
    if (count > PTRDIFF_MAX / sizeof(T)) {
      return TOO_LARGE;
    }

    if (!count) {
      *out = (Span<T>){};
      return OK;
    }

    MemoryChunk chunk = memory.alloc(count * sizeof(T), alignof(T));
    if (!chunk.data) {
      return NO_MEMORY;
    }

    *out = (Span<T>){chunk.data, count};
    return OK;
  }

  generic<T>
  void free_span(Allocator* memory, Span<T>* items) {
    if (items.data) {
      MemoryChunk chunk = {items.data, items.len * sizeof(T), alignof(T)};

      memory.free(&chunk);
    }

    *items = (Span<T>){};
  }

  generic<T>
  impl Vector<T> {
    Span<T> span(const Self* self) {
      return (Span<T>){self.data, self.len};
    }

    Span<const T> view(const Self* self) {
      return (Span<const T>){self.data, self.len};
    }

    T* at(const Self* self, size_t index) {
      Span<T> items = self.span();

      return items.at(index);
    }

    void clear(Self* self) {
      self.len = 0;
    }

    Status push_assume_capacity(Self* self, T value) {
      if (self.len == self.capacity) {
        return FULL;
      }

      Span<T> slots = {self.data, self.capacity};

      *slots.at(self.len) = value;
      ++self.len;
      return OK;
    }

    Status pop(Self* self, T* out) {
      if (!self.len) {
        return OUT_OF_RANGE;
      }

      *out = *self.at(self.len - 1);
      --self.len;
      return OK;
    }

    Status truncate(Self* self, size_t len) {
      if (len > self.len) {
        return OUT_OF_RANGE;
      }

      self.len = len;
      return OK;
    }

    Status remove(Self* self, size_t index) {
      T* slot = self.at(index);
      if (!slot) {
        return OUT_OF_RANGE;
      }

      Span<T> items = self.span();
      Span<T> rest = {};
      Status status = items.slice(index + 1, self.len - index - 1, &rest);

      if (rest.len) {
        memmove(slot, rest.data, rest.len * sizeof(T));
      }

      --self.len;
      return status;
    }

    MemoryChunk take_chunk(Self* self) {
      MemoryChunk chunk = {};

      if (self.data) {
        chunk = (MemoryChunk){self.data, self.capacity * sizeof(T), alignof(T)};
      }

      *self = (Self){};
      return chunk;
    }
  }

  generic<T>
  impl Vector<T> {
    Status reserve(Self* self, Allocator* memory, size_t count) {
      if (count <= self.capacity) {
        return OK;
      }

      if (count > PTRDIFF_MAX / sizeof(T)) {
        return TOO_LARGE;
      }

      if (alignof(T) > alignof(max_align_t)) {
        return INVALID_ARGUMENT;
      }

      MemoryChunk chunk = {self.data, self.capacity * sizeof(T), alignof(T)};

      if (self.data) {
        if (!memory.resize(&chunk, count * sizeof(T))) {
          return NO_MEMORY;
        }
      } else {
        chunk = memory.alloc(count * sizeof(T), alignof(T));
        if (!chunk.data) {
          return NO_MEMORY;
        }
      }

      self.data = chunk.data;
      self.capacity = count;
      return OK;
    }

    // Crece al doble para que añadir de uno en uno cueste lo mismo por elemento.
    Status grow(Self* self, Allocator* memory, size_t extra) {
      size_t limit = PTRDIFF_MAX / sizeof(T);
      if (extra > limit - self.len) {
        return TOO_LARGE;
      }

      size_t needed = self.len + extra;
      if (needed <= self.capacity) {
        return OK;
      }

      size_t n = self.capacity ? self.capacity * 2 : 4;
      if (n > limit) {
        n = limit;
      }

      return self.reserve(memory, n < needed ? needed : n);
    }

    Status push(Self* self, Allocator* memory, T value) {
      if (self.len == self.capacity) {
        Status status = self.grow(memory, 1);
        if (status != OK) {
          return status;
        }
      }

      return self.push_assume_capacity(value);
    }

    Status extend(Self* self, Allocator* memory, size_t count, Span<T>* out) {
      Status status = self.grow(memory, count);
      if (status != OK) {
        return status;
      }

      Span<T> slots = {self.data, self.capacity};

      status = slots.slice(self.len, count, out);
      if (status == OK) {
        self.len += count;
      }

      return status;
    }

    Status append(Self* self, Allocator* memory, Span<const T> items) {
      if (!items.len) {
        return OK;
      }

      // items puede salir de este vector y crecer lo movería.
      uintptr_t offset = (uintptr_t)items.data - (uintptr_t)self.data;
      bool own = offset < self.len * sizeof(T);
      Span<T> slots;
      Status status = self.extend(memory, items.len, &slots);
      if (status != OK) {
        return status;
      }

      if (own) {
        items.data = self.at(offset / sizeof(T));
      }

      memcpy(slots.data, items.data, items.len * sizeof(T));
      return OK;
    }

    void close(Self* self, Allocator* memory) {
      MemoryChunk chunk = self.take_chunk();

      memory.free(&chunk);
    }
  }

  // clang-format off
  impl Key for bool { INTEGER_KEY }
  impl Key for char { INTEGER_KEY }
  impl Key for signed char { INTEGER_KEY }
  impl Key for unsigned char { INTEGER_KEY }
  impl Key for short { INTEGER_KEY }
  impl Key for unsigned short { INTEGER_KEY }
  impl Key for int { INTEGER_KEY }
  impl Key for unsigned { INTEGER_KEY }
  impl Key for long { INTEGER_KEY }
  impl Key for unsigned long { INTEGER_KEY }
  impl Key for long long { INTEGER_KEY }
  impl Key for unsigned long long { INTEGER_KEY }
  // clang-format on

  impl Key for Bytes {
    uint64_t hash(const Self* self, uint64_t seed) {
      return hash_bytes(*self, seed);
    }

    bool equal(const Self* self, const Self* other) {
      return text_equal(*self, *other);
    }
  }

  generic<K: Key, V>
  impl HashMap<K, V> {
    size_t capacity(const Self* self) {
      return self.slots.len - self.slots.len / 4;
    }

    size_t locate(const Self* self, const K* key) {
      if (!self.slots.len) {
        return 0;
      }

      size_t mask = self.slots.len - 1;
      size_t i = (size_t)key.hash(self.seed) & mask;

      for (;;) {
        HashEntry<K, V>* slot = self.slots.at(i);
        if (!slot.used || slot.key.equal(key)) {
          return i;
        }

        i = (i + 1) & mask;
      }
    }

    const V* find(const Self* self, K key) {
      if (!self.count) {
        return nullptr;
      }

      HashEntry<K, V>* slot = self.slots.at(self.locate(&key));

      return slot.used ? &slot.value : nullptr;
    }

    bool remove(Self* self, K key) {
      if (!self.count) {
        return false;
      }

      size_t i = self.locate(&key);
      HashEntry<K, V>* slot = self.slots.at(i);
      if (!slot.used) {
        return false;
      }

      slot.used = false;
      --self.count;
      // Reinsertar hasta el primer hueco conserva las cadenas de sondeo.
      for (;;) {
        i = (i + 1) & (self.slots.len - 1);
        slot = self.slots.at(i);
        if (!slot.used) {
          break;
        }

        HashEntry<K, V> old = *slot;

        slot.used = false;
        *self.slots.at(self.locate(&old.key)) = old;
      }

      return true;
    }

    void clear(Self* self) {
      if (self.slots.len) {
        memset(self.slots.data, 0, self.slots.len * sizeof(HashEntry<K, V>));
      }

      self.count = 0;
    }
  }

  generic<K: Key, V>
  impl HashMap<K, V> {
    void close(Self* self, Allocator* memory) {
      free_span(memory, &self.slots);
      self.count = 0;
    }

    Status reserve(Self* self, Allocator* memory, size_t keys) {
      if (keys <= self.capacity()) {
        return OK;
      }

      if (alignof(HashEntry<K, V>) > alignof(max_align_t)) {
        return INVALID_ARGUMENT;
      }

      size_t n = self.slots.len ? self.slots.len : 8;
      size_t limit = PTRDIFF_MAX / sizeof(HashEntry<K, V>);

      while (keys > n - n / 4) {
        if (n > limit / 2) {
          return TOO_LARGE;
        }

        n *= 2;
      }

      Self next = *self;
      Status status = alloc_span(memory, n, &next.slots);
      if (status != OK) {
        return status;
      }

      memset(next.slots.data, 0, n * sizeof(HashEntry<K, V>));
      for (size_t i = 0; i < self.slots.len; ++i) {
        HashEntry<K, V>* old = self.slots.at(i);
        if (old.used) {
          *next.slots.at(next.locate(&old.key)) = *old;
        }
      }

      self.close(memory);
      *self = next;
      return OK;
    }

    Status put(Self* self, Allocator* memory, K key, V value) {
      size_t i = 0;

      if (self.slots.len) {
        i = self.locate(&key);
        HashEntry<K, V>* existing = self.slots.at(i);
        if (existing.used) {
          existing.key = key;
          existing.value = value;
          return OK;
        }
      }

      if (self.count == self.capacity()) {
        Status status = self.reserve(memory, self.count + 1);
        if (status != OK) {
          return status;
        }

        i = self.locate(&key);
      }

      HashEntry<K, V>* slot = self.slots.at(i);

      slot.key = key;
      slot.value = value;
      slot.used = true;
      ++self.count;
      return OK;
    }
  }
}
