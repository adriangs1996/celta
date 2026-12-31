#include <std/memory.h>
#include <std/vector.h>

static bool exercise(std::Allocator* memory) {
  std::MemoryChunk chunk = memory.alloc(sizeof(int), alignof(int));
  if (!chunk.data) {
    return false;
  }

  int* value = chunk.data;

  *value = 42;
  bool preserved = !memory.resize(&chunk, 0) && chunk.data == value &&
                   chunk.size == sizeof(int) && *value == 42;

  memory.free(&chunk);
  return preserved && !chunk.data;
}

static bool interleave(std::VirtualArena* arena) {
  std::MovingArena moving = {arena};
  std::Vector<int> rows = {}, columns = {};

  for (int i = 0; i < 100; ++i) {
    if (rows.push(&moving, i) != std::OK || columns.push(&moving, i) != std::OK) {
      return false;
    }
  }

  return *rows.at(99) == 99 && *columns.at(99) == 99;
}

int main(void) {
  std::Heap heap = {};
  std::VirtualArena arena = {};
  if (!exercise(&heap) || arena.init(65536) != std::OK) {
    return 1;
  }

  bool ok = interleave(&arena);

  return arena.close() != std::OK || !ok;
}
