#include "ranking.h"

// The versions made for other files share this state.
namespace stats {
  static long growths;
}

static const size_t first_capacity = 4;

static size_t next_capacity(size_t n) {
  static int calls;

  ++calls;
  ++stats::growths;
  return n ? n * 2 : first_capacity + (size_t)(calls - stats::growths);
}

long ranking_growths(void) {
  return stats::growths;
}

// Un genérico sin prototipo es privado de este archivo.
generic<T>
static void copy_items(T* to, const T* from, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    to[i] = from[i];
  }
}

generic<T: Score>
impl Ranking<T> {
  const T* best(const Self* self) {
    const T* best = nullptr;

    for (size_t i = 0; i < self->len; ++i) {
      const T* item = &self->items[i];

      best = best ? pick::higher(best, item) : item;
    }

    return best;
  }

  T last(const Self* self) {
    T empty = {};

    return self->len ? pick::last(self->items, self->len) : empty;
  }

  Self empty(void) {
    return (Self){};
  }
}

generic<T: Score, A: std::Allocator>
impl Ranking<T> {
  std::Status grow(Self* self, A* memory) {
    size_t count = next_capacity(self->capacity);
    std::MemoryChunk next = memory->alloc(count * sizeof(T), alignof(T));
    if (!next.data) {
      return std::NO_MEMORY;
    }

    size_t len = self->len;

    copy_items((T*)next.data, self->items, len);
    self->close(memory);
    *self = (Self){next.data, len, count};
    return std::OK;
  }

  std::Status add(Self* self, A* memory, T item) {
    if (self->len == self->capacity) {
      std::Status status = self->grow(memory);
      if (status != std::OK) {
        return status;
      }
    }

    self->items[self->len++] = item;
    return std::OK;
  }

  void close(Self* self, A* memory) {
    std::MemoryChunk old = {self->items, self->capacity * sizeof(T), alignof(T)};

    memory->free(&old);
    *self = Self::empty();
  }

  Self of(A* memory, T item) {
    Self made = Ranking<T>::empty();

    (void)made.add(memory, item);
    return made;
  }
}

namespace pick {
  generic<T>
  T last(const T* items, size_t count) {
    return items[count - 1];
  }

  generic<T: std::Sized>
  void swap(T* a, T* b) {
    T old = *a;

    *a = *b;
    *b = old;
  }

  generic<T: Score>
  const T* higher(const T* a, const T* b) {
    return b->score() > a->score() ? b : a;
  }
}

generic<T>
Pair<T> pair(T first, T second) {
  return (Pair<T>){first, second};
}

generic<T: Score>
long pair_score(Pair<T> pair) {
  return pair.first.score() + pair.second.score();
}

generic<L: Score, R: Score>
long total_score(L a, const R* b) {
  return a.score() + b.score();
}
