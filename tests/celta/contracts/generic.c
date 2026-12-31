#include <std/span.h>
#include <std/vector.h>

interface Weight {
  int weight(const Self* self);
  Self heavier(const Self* self, int by);
}

impl Weight for int {
  int weight(const Self* self) {
    return *self;
  }

  Self heavier(const Self* self, int by) {
    return *self + by;
  }
}

typedef struct {
  char name;
} Feather;

namespace shelf {
  generic<T>
  typedef struct {
    T item;
    int boxes;
  } Box;
}

// Solo las cajas de algo con peso tienen peso. El tipo admite cualquier contenido.
generic<T: Weight>
impl Weight for shelf::Box<T> {
  int weight(const Self* self) {
    return self->item.weight() + self->boxes;
  }

  Self heavier(const Self* self, int by) {
    return (Self){self->item.heavier(by), self->boxes};
  }
}

// Una interfaz propia para un tipo de otro módulo.
generic<T: Weight>
impl Weight for std::Span<T> {
  int weight(const Self* self) {
    int total = 0;

    for (size_t i = 0; i < self->len; ++i) {
      total += self->at(i)->weight();
    }

    return total;
  }

  Self heavier(const Self* self, int by) {
    for (size_t i = 0; i < self->len; ++i) {
      *self->at(i) = self->at(i)->heavier(by);
    }

    return *self;
  }
}

generic<W: Weight>
int twice(const W* w) {
  return w->weight() * 2;
}

generic<W: Weight>
int after(W w, int by) {
  W next = w.heavier(by);

  return next.weight();
}

generic<A: std::Allocator>
typedef struct {
  A* backing;
  int calls;
} Counting;

generic<A: std::Allocator>
impl std::Allocator for Counting<A> {
  std::MemoryChunk alloc(Self* self, size_t size, size_t alignment) {
    ++self->calls;
    return self->backing->alloc(size, alignment);
  }

  bool resize(Self* self, std::MemoryChunk* chunk, size_t size) {
    ++self->calls;
    return self->backing->resize(chunk, size);
  }

  void free(Self* self, std::MemoryChunk* chunk) {
    self->backing->free(chunk);
  }
}

int main(void) {
  int three = 3;
  shelf::Box<int> small = {3, 1};
  shelf::Box<shelf::Box<int>> large = {small, 10};
  shelf::Box<Feather> light = {{'f'}, 1};

  if (twice(&three) != 6 || twice(&small) != 8 || twice(&large) != 28 || light.boxes != 1) {
    return 1;
  }

  if (small.weight() != 4 || after(large, 5) != 19 || large.weight() != 14) {
    return 2;
  }

  shelf::Box<int> row[] = {{1, 1}, {2, 2}};
  std::Span<shelf::Box<int>> boxes = {row, 2};
  if (twice(&boxes) != 12 || after(boxes, 1) != 8) {
    return 3;
  }

  // El cuerpo de push está en la biblioteca y llama a las operaciones locales.
  std::Heap heap = {};
  Counting<std::Heap> inner = {&heap};
  Counting<Counting<std::Heap>> outer = {&inner};
  std::Vector<int> v = {};

  for (int i = 0; i < 100; ++i) {
    if (v.push(&outer, i) != std::OK) {
      return 4;
    }
  }

  v.close(&outer);
  return !outer.calls || outer.calls != inner.calls;
}
