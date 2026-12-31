#include "request.h"
#include <std/testing.h>
#include <string.h>
#if __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
#endif

namespace std {
  // Un único bloque del allocator envuelto contiene registro, guarda, datos y guarda.
  // Tanto el registro como cada guarda ocupan un múltiplo de la alineación máxima.
  enum {
    GUARD_SIZE = alignof(max_align_t),
    GUARD = 0xa5,
    RETIRED = 0xdd,
  };

  struct TrackingRecord {
    alignas(max_align_t) MemoryChunk storage;
    MemoryChunk original;
    TrackingRecord* next;
    bool live;
  };

  static bool filled(const unsigned char* p, size_t n, unsigned char byte) {
    for (size_t i = 0; i < n; ++i) {
      if (p[i] != byte) {
        return false;
      }
    }

    return true;
  }

  static bool guards_intact(MemoryChunk chunk) {
    const unsigned char* data = chunk.data;

    return filled(data - GUARD_SIZE, GUARD_SIZE, GUARD) &&
           filled(data + chunk.size, GUARD_SIZE, GUARD);
  }

  static void poison(MemoryChunk chunk) {
#if __has_feature(address_sanitizer)
    // La guarda completa el último gránulo de ASan incluso para una reserva de un byte.
    ASAN_POISON_MEMORY_REGION(chunk.data, chunk.size + GUARD_SIZE);
#else
    (void)chunk;
#endif
  }

  // Buscar la dirección antes de tocar los datos. El descriptor puede ser ajeno.
  generic<A: Allocator>
  static TrackingRecord* lookup(Tracking<A>* ctx, const MemoryChunk* chunk) {
    for (TrackingRecord* r = ctx.records; r; r = r.next) {
      if (r.original.data != chunk.data) {
        continue;
      }

      if (r.live && r.original.size == chunk.size &&
          r.original.alignment == chunk.alignment) {
        return r;
      }

      break;
    }

    ++ctx.errors;
    return nullptr;
  }

  generic<A: Allocator>
  static void retire(Tracking<A>* ctx, TrackingRecord* r) {
    memset(r.original.data, RETIRED, r.original.size);
    poison(r.original);
    r.live = false;
    --ctx.live_count;
    ctx.live_bytes -= r.original.size;
  }

  generic<A: Allocator>
  impl Allocator for Tracking<A> {
    MemoryChunk alloc(Self* self, size_t size, size_t alignment) {
      const size_t overhead = sizeof(TrackingRecord) + 2 * GUARD_SIZE;
      if (!self || !self.backing || !valid_request(size, alignment) || size > PTRDIFF_MAX - overhead) {
        return (MemoryChunk){0};
      }

      MemoryChunk storage = self.backing.alloc(overhead + size, alignof(max_align_t));
      if (!storage.data) {
        return (MemoryChunk){0};
      }

      TrackingRecord* r = storage.data;
      unsigned char* data = (unsigned char*)storage.data + sizeof(*r) + GUARD_SIZE;

      memset(data - GUARD_SIZE, GUARD, GUARD_SIZE);
      memset(data + size, GUARD, GUARD_SIZE);
      *r = (TrackingRecord){
          .storage = storage,
          .original = {data, size, alignment},
          .next = self.records,
          .live = true
      };

      self.records = r;
      ++self.live_count;
      self.live_bytes += size;
      return r.original;
    }

    bool resize(Self* self, MemoryChunk* chunk, size_t size) {
      if (!self || !chunk || (!chunk.data && !chunk.size && !chunk.alignment)) {
        return false;
      }

      TrackingRecord* r = lookup(self, chunk);
      if (!r) {
        return false;
      }

      if (!guards_intact(r.original)) {
        ++self.errors;
        return false;
      }

      MemoryChunk next = self.alloc(size, chunk.alignment);
      if (!next.data) {
        return false;
      }

      memcpy(next.data, chunk.data, size < chunk.size ? size : chunk.size);
      retire(self, r);
      *chunk = next;
      return true;
    }

    void free(Self* self, MemoryChunk* chunk) {
      if (!self || !chunk || (!chunk.data && !chunk.size && !chunk.alignment)) {
        return;
      }

      TrackingRecord* r = lookup(self, chunk);
      if (!r) {
        return;
      }

      if (!guards_intact(r.original)) {
        ++self.errors;
      }

      retire(self, r);
      *chunk = (MemoryChunk){0};
    }
  }

  generic<A: Allocator>
  impl Tracking<A> {
    Status check(const Self* self) {
      if (!self || self.errors || self.live_count) {
        return MEMORY_ERROR;
      }

      for (const TrackingRecord* r = self.records; r; r = r.next) {
#if __has_feature(address_sanitizer)
        ASAN_UNPOISON_MEMORY_REGION(r.storage.data, r.storage.size);
#endif
        bool intact = guards_intact(r.original) &&
                      filled(r.original.data, r.original.size, RETIRED);

        poison(r.original);
        if (!intact) {
          return MEMORY_ERROR;
        }
      }

      return OK;
    }

    void reset(Self* self) {
      if (!self) {
        return;
      }

      while (self.records) {
        MemoryChunk storage = self.records.storage;

        self.records = self.records.next;
#if __has_feature(address_sanitizer)
        ASAN_UNPOISON_MEMORY_REGION(storage.data, storage.size);
#endif
        self.backing.free(&storage);
      }

      *self = (Self){.backing = self.backing};
    }
  }

  generic<A: Allocator>
  static bool should_fail(Failing<A>* ctx) {
    if (!ctx || !ctx.backing) {
      return true;
    }

    size_t index = ctx.attempts++;

    return ctx.fail_at != SIZE_MAX && index == ctx.fail_at;
  }

  generic<A: Allocator>
  impl Allocator for Failing<A> {
    MemoryChunk alloc(Self* self, size_t size, size_t alignment) {
      if (should_fail(self)) {
        return (MemoryChunk){0};
      }

      return self.backing.alloc(size, alignment);
    }

    bool resize(Self* self, MemoryChunk* chunk, size_t size) {
      return !should_fail(self) && self.backing.resize(chunk, size);
    }

    void free(Self* self, MemoryChunk* chunk) {
      if (self) {
        self.backing.free(chunk);
      }
    }
  }

  generic<A: Allocator>
  impl Failing<A> {
    void init(Self* self, A* backing, size_t fail_at) {
      *self = (Self){.backing = backing, .fail_at = fail_at};
    }
  }

  generic<I: Io>
  impl Io for Interrupting<I> {
    Task* start(Self* self, const Call* call) {
      return self.backing.start(call);
    }

    void finish(Self* self, Task* task, void* result) {
      self.backing.finish(task, result);
    }

    void stop(Self* self, Task* task) {
      self.backing.stop(task);
    }

    Status wait(Self* self, const Event* event) {
      size_t index = self.waits++;

      return self.stop_at != SIZE_MAX && index >= self.stop_at ? CANCELLED : self.backing.wait(event);
    }

    void offload(Self* self, const Call* call, void* result) {
      self.backing.offload(call, result);
    }
  }

  generic<I: Io>
  impl Interrupting<I> {
    void init(Self* self, I* backing, size_t stop_at) {
      *self = (Self){.backing = backing, .stop_at = stop_at};
    }
  }
}
