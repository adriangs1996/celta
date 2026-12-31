#include "request.h"
#include <std/memory.h>
#include <stdlib.h>
#include <string.h>

namespace std {
  void memory_erase(void* data, size_t bytes) {
    volatile unsigned char* p = data;

    for (size_t i = 0; i < bytes; ++i) {
      p[i] = 0;
    }
  }

  impl Allocator for Heap {
    MemoryChunk alloc(Self* self, size_t size, size_t alignment) {
      if (!self || !valid_request(size, alignment)) {
        return (MemoryChunk){0};
      }

      // Dejar espacio al menos para un objeto de la alineación solicitada.
      void* data = malloc(size < alignment ? alignment : size);

      return data ? (MemoryChunk){data, size, alignment} : (MemoryChunk){0};
    }

    bool resize(Self* self, MemoryChunk* chunk, size_t size) {
      if (!self || !chunk || !chunk.data || !chunk.size ||
          !valid_request(size, chunk.alignment)) {
        return false;
      }

      size_t bytes = size < chunk.alignment ? chunk.alignment : size;
      void* data = realloc(chunk.data, bytes);
      if (!data) {
        return false;
      }

      chunk.data = data;
      chunk.size = size;
      return true;
    }

    void free(Self* self, MemoryChunk* chunk) {
      if (!self || !chunk || !chunk.data) {
        return;
      }

      free(chunk.data);
      *chunk = (MemoryChunk){0};
    }
  }

  impl Allocator for Arena {
    MemoryChunk alloc(Self* self, size_t size, size_t alignment) {
      if (!self || !self.data || !valid_request(size, alignment)) {
        return (MemoryChunk){0};
      }

      // Alinear la dirección real, incluso si el búfer empieza en un byte impar.
      unsigned char* next = self.data + self.used;
      size_t misalignment = (uintptr_t)next & (alignment - 1);
      size_t padding = misalignment ? alignment - misalignment : 0;
      size_t available = self.capacity - self.used;
      if (padding > available || size > available - padding) {
        return (MemoryChunk){0};
      }

      self.used += padding + size;
      return (MemoryChunk){next + padding, size, alignment};
    }

    bool resize(Self* self, MemoryChunk* chunk, size_t size) {
      if (!self || !self.data || !chunk || !chunk.data || !chunk.size ||
          chunk.size > self.used || !valid_request(size, chunk.alignment)) {
        return false;
      }

      size_t start = self.used - chunk.size;
      if (chunk.data == self.data + start) {
        if (size > self.capacity - start) {
          return false;
        }

        self.used = start + size;
      } else if (size > chunk.size) {
        MemoryChunk next = self.alloc(size, chunk.alignment);
        if (!next.data) {
          return false;
        }

        memcpy(next.data, chunk.data, chunk.size);
        chunk.data = next.data;
      }

      chunk.size = size;
      return true;
    }

    void free(Self* self, MemoryChunk* chunk) {
      // El dueño recupera el espacio en conjunto mediante reset.
      if (self && chunk && chunk.data) {
        *chunk = (MemoryChunk){0};
      }
    }
  }

  impl Arena {
    void init(Self* self, void* data, size_t size) {
      *self = !data || size > PTRDIFF_MAX ? (Self){} : (Self){.data = data, .capacity = size};
    }

    void reset(Self* self) {
      self.used = 0;
    }
  }

#if defined(__APPLE__) || defined(__linux__)
  impl Allocator for MovingArena {
    MemoryChunk alloc(Self* self, size_t size, size_t alignment) {
      return self.arena.alloc(size, alignment);
    }

    bool resize(Self* self, MemoryChunk* chunk, size_t size) {
      if (self.arena.resize(chunk, size)) {
        return true;
      }

      if (!chunk || !chunk.data || !size || chunk.size > self.arena.used) {
        return false;
      }

      if (size > chunk.size) {
        MemoryChunk next = self.arena.alloc(size, chunk.alignment);
        if (!next.data) {
          return false;
        }

        memcpy(next.data, chunk.data, chunk.size);
        chunk.data = next.data;
      }

      chunk.size = size;
      return true;
    }

    void free(Self* self, MemoryChunk* chunk) {
      self.arena.free(chunk);
    }
  }
#endif
}
