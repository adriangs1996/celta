#include "stamp.h"

impl Stamp for int {
  int stamp(const Self* self) {
    return *self;
  }

  Self next(const Self* self) {
    return *self + 1;
  }
}

static int letters;

int letters_stamped(void) {
  return letters;
}

namespace post {
  generic<T: Stamp>
  impl Stamp for Letter<T> {
    int stamp(const Self* self) {
      ++letters;
      return self->inside.stamp() + self->fee;
    }

    Self next(const Self* self) {
      return (Self){self->inside.next(), self->fee};
    }
  }

  generic<A: std::Allocator>
  impl std::Allocator for Crate<A> {
    std::MemoryChunk alloc(Self* self, size_t size, size_t alignment) {
      ++self->uses;
      return self->data->alloc(size, alignment);
    }

    bool resize(Self* self, std::MemoryChunk* chunk, size_t size) {
      ++self->uses;
      return self->data->resize(chunk, size);
    }

    void free(Self* self, std::MemoryChunk* chunk) {
      self->data->free(chunk);
    }
  }

  // Comprueba la restricción sobre un sobre cuyo contenido aún se desconoce.
  generic<S: Stamp>
  static int peek(const S* item) {
    return item->stamp();
  }

  generic<S: Stamp & std::Sized>
  int send(const S* item, int times) {
    S now = *item;
    int total = 0;

    for (int i = 0; i < times; ++i) {
      total += now.stamp();
      now = now.next();
    }

    // Una instancia que solo aparece dentro de este cuerpo.
    Letter<S> wrapped = {};

    wrapped.inside = now;
    wrapped.fee = 100;
    return total + peek(&wrapped);
  }
}
