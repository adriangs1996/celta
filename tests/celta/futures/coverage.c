#include <std/task.h>
#include <std/vector.h>

static int triple(int x) {
  if (x < 0) {
    // Nunca se ejecuta.

    return 0;
  }

  return x * 3;
}

int main(void) {
  std::Heap heap = {};
  std::Vector<int> all = {};
  std::Direct io = {};
  auto future = io.async(triple, 14);

  // Un comentario entre dos sentencias.
  bool ok = all.push(&heap, future.await()) == std::OK && *all.at(0) == 42;

  all.close(&heap);
  return ok ? 0 : 1;
}
