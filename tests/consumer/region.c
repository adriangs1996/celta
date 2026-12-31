#include <std/memory.h>
int celta_capture(int*);

std::Status render(std::Allocator* memory, size_t size) {
  auto c = memory.alloc(32, alignof(int));
  if (!c.data) {
    return std::NO_MEMORY;
  }

  int* data = c.data;

  *data = 42;
  bool ok = memory.resize(&c, size);
  bool valid = (ok || (c.data == data && c.size == 32)) && c.data && *(int*)c.data == 42;

  memory.free(&c);
  if (!valid || c.data || c.size || c.alignment) {
    return std::MEMORY_ERROR;
  }

  return ok ? std::OK : std::NO_MEMORY;
}

#ifdef CELTA_TEST_FAILURES
#include <std/testing.h>
#endif

int celta_capture(int* value) {
  std::Heap heap = {};
  auto backing = heap.alloc(128, alignof(int));
  if (!backing.data) {
    return -1;
  }

  std::Arena fixed;

  fixed.init(backing.data, backing.size);
  bool ok = render(&heap, 64) == std::OK && render(&fixed, 64) == std::OK;

  heap.free(&backing);
#ifdef CELTA_TEST_FAILURES
  std::Tracking<std::Heap> tracker = {.backing = &heap};

  ok &= render(&tracker, 64) == std::OK && tracker.check() == std::OK;
  tracker.reset();
#endif
  std::VirtualArena region = {};
  if (region.init(4096) != std::OK) {
    return -1;
  }

  ok &= render(&region, 64) == std::OK && render(&region, region.reserved) == std::NO_MEMORY;
  if (region.close() != std::OK || !ok) {
    return -1;
  }

  *value += 2;
  return *value;
}
