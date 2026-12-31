#include <std/testing.h>

#undef NDEBUG
#include <assert.h>
#include <string.h>

static bool empty(std::MemoryChunk c) {
  return !c.data && !c.size && !c.alignment;
}

static bool same(std::MemoryChunk a, std::MemoryChunk b) {
  return a.data == b.data && a.size == b.size && a.alignment == b.alignment;
}

static void test_lifetime(void) {
  std::Heap heap = {};
  std::Tracking<std::Heap> t = {.backing = &heap};

  assert(empty(t.alloc(0, 1)));
  assert(empty(t.alloc(8, 3)));
  assert(empty(t.alloc(PTRDIFF_MAX, 1)));
  assert(t.check() == std::OK);

  std::MemoryChunk c = t.alloc(4, alignof(max_align_t));

  assert(c.data && c.size == 4 && c.alignment == alignof(max_align_t));
  assert((uintptr_t)c.data % c.alignment == 0);
  memcpy(c.data, "abcd", 4);
  assert(t.check() == std::MEMORY_ERROR);
  std::MemoryChunk original = c;

  assert(!t.resize(&c, 0));
  assert(!t.resize(&c, SIZE_MAX));
  assert(same(c, original) && memcmp(c.data, "abcd", 4) == 0);
  assert(t.resize(&c, 32));
  assert(c.size == 32 && c.alignment == original.alignment);
  assert(t.live_count == 1 && t.live_bytes == 32);
  assert(t.resize(&c, 3));
  assert(t.live_bytes == 3 && memcmp(c.data, "abc", 3) == 0);
  t.free(&c);
  assert(empty(c) && t.live_count == 0 && t.live_bytes == 0);
  assert(!t.resize(&c, 1) && empty(c));
  t.free(&c);
  assert(t.check() == std::OK);
  t.reset();
}

static void test_bad_descriptors(void) {
  std::Heap heap = {};
  std::Tracking<std::Heap> t = {.backing = &heap};
  std::MemoryChunk c = t.alloc(8, 1);

  assert(c.data);
  std::MemoryChunk bad = c;

  bad.size++;
  t.free(&bad);
  assert(t.errors == 1 && t.live_count == 1);
  bad = c;
  bad.alignment = 2;
  assert(!t.resize(&bad, 16));
  assert(t.errors == 2 && t.live_bytes == 8);
  int local;

  bad = (std::MemoryChunk){&local, sizeof local, alignof(int)};
  t.free(&bad);
  assert(t.errors == 3);
  bad = c;
  assert(t.resize(&c, 9));
  t.free(&bad);
  assert(t.errors == 4 && t.live_count == 1);
  bad = c;
  t.free(&c);
  t.free(&bad);
  assert(t.errors == 5 && t.live_count == 0);
  assert(t.check() == std::MEMORY_ERROR);
  t.reset();
  assert(t.check() == std::OK);
}

static void test_corruption_and_leaks(void) {
  std::Heap heap = {};
  std::Tracking<std::Heap> t = {.backing = &heap};

  // Los accesos intencionados alcanzan las guardas y la cuarentena de tracking.
  for (int i = 0; i < 3; ++i) {
    std::MemoryChunk c = t.alloc(8, 1);

    assert(c.data);
    unsigned char* p = c.data;

    if (i < 2) {
      p[i ? 8 : -1] ^= 1;
    }

    t.free(&c);
    if (i == 2) {
#if __has_feature(address_sanitizer)
      // Con ASan la escritura aborta y se prueba en celta.expired.free-write.
      t.reset();
      continue;
#else
      p[0] ^= 1;
#endif
    }

    assert(empty(c) && t.live_count == 0);
    assert(t.check() == std::MEMORY_ERROR);
    t.reset();
  }

  assert(t.alloc(8, 1).data);
  assert(t.check() == std::MEMORY_ERROR);
  t.reset();
  assert(t.check() == std::OK);
}

static void test_injected_failure(void) {
  std::Heap heap = {};
  std::Tracking<std::Heap> t = {.backing = &heap};

  for (size_t i = 0; i < 3; ++i) {
    std::Failing<std::Tracking<std::Heap>> f;

    f.init(&t, i == 2 ? SIZE_MAX : i);
    std::MemoryChunk c = f.alloc(4, 1);

    if (i == 0) {
      assert(empty(c) && t.live_count == 0);
      c = f.alloc(4, 1);
    }

    assert(c.data);
    memcpy(c.data, "abcd", 4);
    std::MemoryChunk original = c;

    if (i == 1) {
      assert(!f.resize(&c, 8));
      assert(same(c, original) && t.live_bytes == 4 && t.live_count == 1);
    }

    assert(f.resize(&c, 8));
    assert(c.size == 8 && memcmp(c.data, "abcd", 4) == 0);
    f.free(&c);
    assert(empty(c) && f.attempts == (i == 2 ? 2u : 3u));
    assert(t.check() == std::OK);
    t.reset();
  }
}

int main(void) {
  test_lifetime();
  test_bad_descriptors();
  test_corruption_and_leaks();
  test_injected_failure();
}
