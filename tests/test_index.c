#undef NDEBUG
#include <assert.h>
#include <std/hash_map.h>
#ifdef CELTA_TEST_FAILURES
#include <std/testing.h>
#endif

static void compare(std::Allocator* memory) {
  std::HashMap<uint32_t, uint32_t> index = {.seed = 7};
  uint32_t values[128] = {};
  unsigned seed = 41;

  for (unsigned i = 1; i < 8192; ++i) {
    seed = 1664525u * seed + 1013904223u;
    uint32_t key = (seed >> 12) % 128;

    if (seed % 3 == 0) {
      assert(index.remove(key) == (values[key] != 0));
      values[key] = 0;
    } else {
      assert(index.put(memory, key, i) == std::OK);
      values[key] = i;
    }

    for (unsigned j = 0; j < 128; ++j) {
      const uint32_t* value = index.find(j);

      assert((value != nullptr) == (values[j] != 0));
      assert(!value || *value == values[j]);
    }
  }

  index.close(memory);
  assert(!index.slots.data && !index.count);
}

static void reuse(void) {
  std::VirtualArena arena = {};

  assert(arena.init(65536) == std::OK);
  std::HashMap<uint32_t, uint32_t> index = {.seed = 41};

  index.clear();
  assert(index.reserve(&arena, 0) == std::OK && !arena.used);
  assert(index.reserve(&arena, 128) == std::OK);
  auto peak = arena.high_water;
  auto storage = index.slots;

  assert(peak == storage.len * sizeof(*storage.data));
  for (unsigned round = 0; round < 10000; ++round) {
    assert(index.reserve(&arena, 127) == std::OK);
    for (uint32_t i = 0; i < 128; ++i) {
      assert(index.put(&arena, i, i) == std::OK);
    }

    assert(index.count == 128 && index.find(127) && *index.find(127) == 127);
    index.clear();
    assert(!index.count && !index.find(127));
    assert(index.slots.data == storage.data && index.seed == 41 && arena.high_water == peak);
  }

  index.close(&arena);
  assert(arena.close() == std::OK);
}

#ifdef CELTA_TEST_FAILURES
static void reserve_failure(void) {
  std::Heap heap = {};
  std::Tracking<std::Heap> tracker = {.backing = &heap};
  std::Failing<std::Tracking<std::Heap>> f;

  f.init(&tracker, SIZE_MAX);
  std::HashMap<uint32_t, uint32_t> index = {.seed = 5};

  assert(index.reserve(&f, 6) == std::OK);
  {
    uint32_t key = 5;

    for (uint32_t i = 0; i < 5; ++i) {
      assert(index.put(&f, i, i) == std::OK);
    }

    assert(index.put(&f, key, 5) == std::OK);
    assert(index.put(&f, key, 6) == std::OK);
    auto old = index.find(key);
    size_t capacity = index.capacity();

    f.init(&tracker, 0);
    assert(index.reserve(&f, SIZE_MAX) == std::TOO_LARGE);
    assert(index.reserve(&f, 128) == std::NO_MEMORY);
    assert(index.count == 6 && index.capacity() == capacity && index.find(key) == old);
    for (uint32_t i = 0; i < 6; ++i) {
      assert(index.find(i) && *index.find(i) == (i == key ? 6 : i));
    }

    assert(index.reserve(&f, 128) == std::OK);
    assert(index.find(key) && *index.find(key) == 6);
    index.clear();
  }

  assert(index.reserve(&f, 512) == std::OK && !index.count);
  index.close(&f);
  assert(tracker.check() == std::OK);
  tracker.reset();
}
#endif

int main(void) {
  std::Heap heap = {};

  compare(&heap);
  reuse();
#ifdef CELTA_TEST_FAILURES
  reserve_failure();
  for (size_t fail = 0;; ++fail) {
    std::Tracking<std::Heap> tracker = {.backing = &heap};
    std::Failing<std::Tracking<std::Heap>> f;

    f.init(&tracker, fail);
    std::HashMap<uint32_t, uint32_t> index = {.seed = 1};
    uint32_t n = 0;

    for (; n < 128; ++n) {
      auto status = index.put(&f, n, n);
      if (status == std::NO_MEMORY) {
        break;
      }

      assert(status == std::OK);
    }

    assert(index.count == n);
    for (uint32_t j = 0; j < n; ++j) {
      assert(index.find(j) && *index.find(j) == j);
    }

    index.close(&f);
    assert(tracker.check() == std::OK);
    tracker.reset();
    if (n == 128) {
      break;
    }
  }
#endif
}
