#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif

#include "request.h"
#include <std/memory.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#if __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
#endif

namespace std {
  static void reclaim(VirtualArena* arena, size_t used) {
#if __has_feature(address_sanitizer)
    ASAN_POISON_MEMORY_REGION(arena.base + used, arena.used - used);
#endif
    arena.used = used;
  }

  // El tamaño validado no supera PTRDIFF_MAX y deja margen para el relleno.
  static size_t padded(size_t size) {
    return (size + 7) & ~(size_t)7;
  }

  static bool publish(VirtualArena* arena, size_t start, size_t old_size, size_t size) {
    size_t bytes = padded(size);
    if (bytes > arena.reserved - start) {
      return false;
    }

    size_t end = start + bytes;
    if (end > arena.committed) {
      size_t step = arena.commit_step;
      size_t limit = end + (step - end % step) % step;
      if (limit > arena.reserved) {
        limit = arena.reserved;
      }

      if (mprotect(arena.base + arena.committed, limit - arena.committed, PROT_READ | PROT_WRITE) != 0) {
        return false;
      }

      arena.committed = limit;
    }

    // El mapeo anónimo ya contiene ceros más allá del máximo utilizado.
    size_t clear_from = start + old_size;
    size_t clear_to = start + size;
#if __has_feature(address_sanitizer)
    if (size < old_size) {
      ASAN_POISON_MEMORY_REGION(arena.base + clear_to, arena.used - clear_to);
    } else {
      ASAN_UNPOISON_MEMORY_REGION(arena.base + clear_from, size - old_size);
    }
#endif
    if (clear_to > arena.high_water) {
      clear_to = arena.high_water;
    }

    if (clear_from < clear_to) {
      memset(arena.base + clear_from, 0, clear_to - clear_from);
    }

    if (arena.high_water < end) {
      arena.high_water = end;
    }

    arena.used = end;
    return true;
  }

  impl VirtualArena {
    Status init(Self* self, size_t reserve) {
      if (!self || self.reserved || !reserve) {
        return INVALID_ARGUMENT;
      }

      long page_size = sysconf(_SC_PAGESIZE);
      if (page_size <= 0 || (size_t)page_size > PTRDIFF_MAX) {
        return MEMORY_ERROR;
      }

      size_t page = (size_t)page_size;
      size_t padding = (page - reserve % page) % page;
      if (reserve > PTRDIFF_MAX - padding) {
        return TOO_LARGE;
      }

      size_t bytes = reserve + padding;
      void* base = mmap(nullptr, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
      if (base == MAP_FAILED) {
        return NO_MEMORY;
      }

      constexpr size_t step = 64 * 1024;

      *self = (VirtualArena){
          .base = base,
          .reserved = bytes,
          .commit_step = step + (page - step % page) % page
      };

      return OK;
    }

    Status close(Self* self) {
      if (!self || !self.reserved) {
        return INVALID_ARGUMENT;
      }
#if __has_feature(address_sanitizer)
      ASAN_UNPOISON_MEMORY_REGION(self.base, self.high_water);
#endif
      if (munmap(self.base, self.reserved) != 0) {
#if __has_feature(address_sanitizer)
        ASAN_POISON_MEMORY_REGION(self.base + self.used, self.high_water - self.used);
#endif
        return MEMORY_ERROR;
      }

      *self = (VirtualArena){0};
      return OK;
    }

    ArenaMark mark(const Self* self) {
      return (ArenaMark){self, self.used};
    }

    Status rewind(Self* self, ArenaMark mark) {
      if (!self || !self.base || mark.owner != self || mark.used > self.used ||
          mark.used % 8) {
        return INVALID_ARGUMENT;
      }

      reclaim(self, mark.used);
      return OK;
    }

    void reset(Self* self) {
      reclaim(self, 0);
    }

    void erase(Self* self) {
#if __has_feature(address_sanitizer)
      ASAN_UNPOISON_MEMORY_REGION(self.base, self.used);
#endif
      memory_erase(self.base, self.used);
      self.reset();
    }
  }

  impl Allocator for VirtualArena {
    MemoryChunk alloc(Self* self, size_t size, size_t alignment) {
      if (!self || !self.base || !request_fits(size, alignment, 4096)) {
        return (MemoryChunk){0};
      }

      size_t effective = alignment < 8 ? 8 : alignment;
      uintptr_t next = (uintptr_t)(self.base + self.used);
      size_t padding = (-next) & (effective - 1);
      if (padding > self.reserved - self.used) {
        return (MemoryChunk){0};
      }

      size_t start = self.used + padding;
      if (!publish(self, start, 0, size)) {
        return (MemoryChunk){0};
      }

      return (MemoryChunk){self.base + start, size, alignment};
    }

    bool resize(Self* self, MemoryChunk* chunk, size_t size) {
      if (!self || !self.base || !chunk || !chunk.data || !chunk.size ||
          chunk.size > self.used || !request_fits(size, chunk.alignment, 4096)) {
        return false;
      }

      size_t bytes = padded(chunk.size);
      if (bytes > self.used || chunk.data != self.base + (self.used - bytes)) {
        return false;
      }

      if (!publish(self, self.used - bytes, chunk.size, size)) {
        return false;
      }

      chunk.size = size;
      return true;
    }

    void free(Self* self, MemoryChunk* chunk) {
      // El dueño recupera el espacio en conjunto.
      if (self && chunk && chunk.data) {
        *chunk = (MemoryChunk){0};
      }
    }
  }
}
