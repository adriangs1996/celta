#undef NDEBUG
#include <assert.h>
#include <std/memory.h>
#include <std/span.h>
#include <stdint.h>
#ifdef CELTA_TEST_FAILURES
#include <std/testing.h>
#endif

static void* change(std::Allocator* memory, size_t* used, void* block, size_t old, size_t size) {
  size_t kept = *used - (block ? old : 0);
  if (size > 32 - kept) {
    return NULL;
  }

  std::MemoryChunk c = {block, old, alignof(max_align_t)};

  if (!size) {
    if (block) {
      memory.free(&c);
    }
  } else if (!block) {
    c = memory.alloc(size, alignof(max_align_t));
    if (!c.data) {
      return NULL;
    }
  } else if (!memory.resize(&c, size)) {
    return NULL;
  }

  *used = kept + size;
  return c.data;
}

static bool budget(std::Allocator* memory) {
  const uint8_t sizes[] = {8, 32, 4, 32};
  std::Bytes requests = {sizes, sizeof sizes};
  size_t used = 0;
  void* block = NULL;
  size_t old = 0;
  bool failed = false;

  assert(!change(memory, &used, NULL, SIZE_MAX, 0) && !used);
  for (size_t i = 0; i < requests.len; ++i) {
    size_t size = *requests.at(i);
    void* next = change(memory, &used, block, block ? old : SIZE_MAX, size);
    if (!next) {
      assert(!failed);
      failed = true;
      assert(used == old && (!block || *(unsigned char*)block == 42));
      next = change(memory, &used, block, old, size);
    }

    block = next;
    assert(block && used == size);
    if (old) {
      assert(*(unsigned char*)block == 42);
    }

    *(unsigned char*)block = 42;
    old = size;
    assert(!change(memory, &used, block, old, SIZE_MAX));
    assert(used == old && *(unsigned char*)block == 42);
  }

  assert(!change(memory, &used, block, old, 0) && !used);
  return !failed;
}

int main(void) {
  std::Heap heap = {};

  assert(budget(&heap));
#ifdef CELTA_TEST_FAILURES
  for (size_t i = 0;; ++i) {
    std::Tracking<std::Heap> tracking = {.backing = &heap};
    std::Failing<std::Tracking<std::Heap>> failing;

    failing.init(&tracking, i);
    bool complete = budget(&failing);

    assert(tracking.check() == std::OK);
    tracking.reset();
    if (i >= failing.attempts) {
      assert(complete && i > 0);
      break;
    }
  }
#endif
}
