#undef NDEBUG
#include <assert.h>
#include <std/testing.h>
#include <std/vector.h>
#include <stdint.h>

typedef std::Vector<int> Numbers;
typedef std::Span<int> IntSpan;

typedef struct {
  int key;
  double value;
} Entry;

static void empty(std::MemoryChunk c) {
  assert(!c.data && !c.size && !c.alignment);
}

static void check_growth(std::Allocator* allocator) {
  Numbers v = {0};

  assert(v.reserve(allocator, 1) == std::OK);
  assert(v.push(allocator, 42) == std::OK);
  assert(v.push(allocator, v.data[0]) == std::OK);
  assert(v.len == 2 && v.data[1] == 42);
  auto chunk = v.take_chunk();

  allocator.free(&chunk);
  empty(chunk);
}

static void test_shared_consumer(void) {
  std::Heap heap = {};
  auto storage = heap.alloc(64, alignof(int));

  assert(storage.data);
  std::Arena arena;

  arena.init(storage.data, storage.size);
  std::Tracking<std::Heap> tracking = {.backing = &heap};
  std::Failing<std::Tracking<std::Heap>> failing;

  failing.init(&tracking, SIZE_MAX);
  check_growth(&heap);
  check_growth(&arena);
#if defined(__APPLE__) || defined(__linux__)
  std::VirtualArena region = {0};

  assert(region.init(128) == std::OK);
  check_growth(&region);
  Numbers v = {0};

  assert(v.reserve(&region, 1) == std::OK);
  assert(v.push(&region, 7) == std::OK);
  int* first = v.data;
  auto other = region.alloc(1, 1);

  assert(other.data);
  size_t used = region.used;

  assert(v.push(&region, 8) == std::NO_MEMORY);
  assert(v.len == 1 && v.capacity == 1 && v.data == first && *first == 7);
  auto chunk = v.take_chunk();

  assert(chunk.data == first && chunk.size == sizeof(int));
  region.free(&chunk);
  region.free(&other);
  assert(region.used == used && !v.data);
  assert(region.close() == std::OK);
#endif
  check_growth(&tracking);
  check_growth(&failing);
  assert(tracking.check() == std::OK);
  tracking.reset();
  heap.free(&storage);
}

static void test_heap_and_views(void) {
  std::Heap h = {};
  Numbers v = {};

  empty(v.take_chunk());
  assert(v.reserve(&h, 0) == std::OK);
  assert(v.data == NULL);
  size_t requested = 1;

  assert(v.reserve(&h, requested++) == std::OK && requested == 2);
  assert(v.reserve(&h, v.capacity + 2) == std::OK && v.capacity == 3);
  for (int i = 1; i <= 3; ++i) {
    assert(v.push_assume_capacity(i) == std::OK);
  }

  assert(v.push_assume_capacity(4) == std::FULL);
  size_t index = 0;

  assert(*v.at(index++) == 1 && index == 1);
  index = v.len - 1;
  assert(*v.at(index++) == 3 && index == v.len);
  assert(!v.at(index++) && index == v.len + 1);

  IntSpan view = v.span();
  IntSpan sub = {0};

  assert(view.slice(0, 0, &sub) == std::OK && !sub.len);
  assert(view.slice(1, 2, &sub) == std::OK);
  assert(sub.len == 2 && sub.data[0] == 2);
  assert(view.slice(1, SIZE_MAX, &sub) == std::OUT_OF_RANGE);
  assert(sub.len == 2);
  sub.data[0] = 77;
  assert(v.data[1] == 77);

  int last;

  assert(v.pop(&last) == std::OK && last == 3);
  int* storage = v.data;

  v.clear();
  assert(v.data == storage && !v.len && v.capacity == 3);
  assert(v.pop(&last) == std::OUT_OF_RANGE);
  auto c = v.take_chunk();

  assert(c.data == storage && c.size == 3 * sizeof(int) && c.alignment == alignof(int));
  assert(!v.data && !v.len && !v.capacity);
  empty(v.take_chunk());
  h.free(&c);
  empty(c);
}

static void test_arena(void) {
  // El búfer reservado por Heap sirve de soporte para objetos de tipo int.
  std::Heap h = {};
  auto backing = h.alloc(256, alignof(max_align_t));

  assert(backing.data);
  std::Arena a;

  a.init(backing.data, backing.size);
  Numbers v = {0};

  assert(v.reserve(&a, 1) == std::OK);
  int calls = 0;

  assert(v.push((++calls, &a), 42) == std::OK && calls == 1);
  int* first = v.data;
  auto other = a.alloc(8, 1);

  assert(other.data);
  assert(v.push((++calls, &a), v.data[0]) == std::OK && calls == 2);
  assert(v.data != first && v.data[0] == 42 && v.data[1] == 42);
  int* moved = v.data;

  assert(v.reserve(&a, 8) == std::OK && v.data == moved);
  size_t used = a.used;

  assert(v.reserve(&a, 256) == std::NO_MEMORY);
  assert(v.data == moved && v.len == 2 && v.capacity == 8 && a.used == used);
  auto c = v.take_chunk();

  assert(c.data == moved && c.size == 8 * sizeof(int));
  a.free(&c);
  a.free(&other);
  assert(a.used == used);
  a.reset();
  assert(!a.used);
  h.free(&backing);
}

static void test_tracking(void) {
  std::Heap heap = {};
  std::Tracking<std::Heap> t = {.backing = &heap};
  std::Vector<Entry> v = {0};

  assert(v.reserve(&t, 1) == std::OK);
  assert(v.push(&t, ((Entry){7, 0.5})) == std::OK);
  Entry* original = v.data;

  // Tracking siempre reubica y sobrescribe el almacenamiento retirado.
  assert(v.push(&t, v.data[0]) == std::OK);
  assert(v.data != original && v.data[1].key == 7 && v.data[1].value == 0.5);
  assert(v.reserve(&t, 12) == std::OK);
  assert(t.live_count == 1 && t.live_bytes == 12 * sizeof(Entry));
  assert(v.reserve(&t, SIZE_MAX) == std::TOO_LARGE);
  assert(v.len == 2 && v.capacity == 12 && v.data[0].key == 7);
  auto c = v.take_chunk();

  assert(!v.len && !v.capacity && !v.data);
  assert(c.alignment == alignof(Entry) && c.size == 12 * sizeof(Entry));
  assert(t.live_count == 1);
  assert(v.push(&t, ((Entry){1, 1.0})) == std::OK);
  assert(t.live_count == 2);
  auto d = v.take_chunk();

  t.free(&c);
  t.free(&d);
  assert(t.check() == std::OK);
  t.reset();
}

static size_t run_with_failure(size_t fail_at) {
  std::Heap heap = {};
  std::Tracking<std::Heap> t = {.backing = &heap};
  std::Failing<std::Tracking<std::Heap>> f;

  f.init(&t, fail_at);
  Numbers v = {0};
  bool failed = false;

  for (int i = 0; i < 100; ++i) {
    Numbers before = v;
    size_t used = t.live_bytes;
    std::Status status = v.push(&f, i);
    if (status != std::OK) {
      assert(!failed && status == std::NO_MEMORY);
      assert(t.live_bytes == used);
      assert(v.len == before.len && v.capacity == before.capacity && v.data == before.data);
      for (int j = 0; j < i; ++j) {
        assert(v.data[j] == j);
      }

      assert(v.push(&f, i) == std::OK);
      failed = true;
    }
  }

  assert(failed == (fail_at != SIZE_MAX));
  for (int i = 0; i < 100; ++i) {
    assert(v.data[i] == i);
  }

  size_t attempts = f.attempts;

  assert(v.reserve(&f, 50) == std::OK && f.attempts == attempts);
  assert(v.reserve(&f, SIZE_MAX) == std::TOO_LARGE && f.attempts == attempts);
  auto c = v.take_chunk();

  assert(t.live_count == 1 && t.live_bytes == c.size);
  f.free(&c);
  empty(c);
  assert(t.check() == std::OK);
  t.reset();
  return attempts;
}

static void check_items(const Numbers* v, IntSpan expected) {
  assert(v.len == expected.len);
  for (size_t i = 0; i < expected.len; ++i) {
    assert(*v.at(i) == *expected.at(i));
  }
}

// Devuelve los intentos de reserva. Cada fallo conserva el vector.
static size_t edit_with_failure(size_t fail_at) {
  std::Heap heap = {};
  std::Tracking<std::Heap> t = {.backing = &heap};
  std::Failing<std::Tracking<std::Heap>> f;

  f.init(&t, fail_at);
  int source[] = {1, 2, 3};
  IntSpan three = {source, 3};
  Numbers v = {};

  while (v.append(&f, three.view()) != std::OK) {
    assert(!v.len && !v.data);
  }

  assert(v.capacity == 4);
  // Los elementos salen del propio vector, que se mueve al crecer.
  std::Span<const int> own = {};
  std::Span<const int> all = v.view();

  assert(all.slice(1, 2, &own) == std::OK);
  while (v.append(&f, own) != std::OK) {
    assert(v.len == 3 && v.data == &own.data[-1]);
  }

  check_items(&v, (IntSpan){(int[]){1, 2, 3, 2, 3}, 5});
  assert(v.append(&f, (std::Span<const int>){}) == std::OK && v.len == 5);
  IntSpan slots = {source, 3};

  while (v.extend(&f, 100, &slots) != std::OK) {
    assert(v.len == 5 && slots.data == source && slots.len == 3);
  }

  assert(slots.data == &v.data[5] && slots.len == 100 && v.len == 105);
  *slots.at(0) = 9;
  assert(v.truncate(6) == std::OK && v.capacity == 105);
  assert(v.truncate(7) == std::OUT_OF_RANGE && v.len == 6);
  assert(v.remove(0) == std::OK && v.remove(4) == std::OK && v.remove(1) == std::OK);
  check_items(&v, (IntSpan){(int[]){2, 2, 3}, 3});
  assert(v.remove(3) == std::OUT_OF_RANGE && v.len == 3);
  size_t attempts = f.attempts;

  assert(v.extend(&f, SIZE_MAX, &slots) == std::TOO_LARGE && f.attempts == attempts);
  assert(v.extend(&f, 0, &slots) == std::OK && !slots.len && v.len == 3);
  v.close(&f);
  assert(t.check() == std::OK);
  t.reset();
  return attempts;
}

static void test_alloc_span(void) {
  std::Heap heap = {};
  std::Tracking<std::Heap> t = {.backing = &heap};
  std::Failing<std::Tracking<std::Heap>> f;

  f.init(&t, 0);
  std::Span<Entry> entries = {};

  assert(std::alloc_span(&f, 3, &entries) == std::NO_MEMORY && !entries.data);
  assert(std::alloc_span(&f, 3, &entries) == std::OK && entries.len == 3);
  assert(t.live_bytes == 3 * sizeof(Entry) && (uintptr_t)entries.data % alignof(Entry) == 0);
  *entries.at(2) = (Entry){7, 0.5};
  std::Span<Entry> kept = entries;

  assert(std::alloc_span(&f, SIZE_MAX / 2, &kept) == std::TOO_LARGE);
  assert(kept.data == entries.data && kept.len == 3 && f.attempts == 2);
  std::free_span(&f, &entries);
  assert(!entries.data && !entries.len && t.check() == std::OK);
  assert(std::alloc_span(&f, 0, &entries) == std::OK && !entries.data && f.attempts == 2);
  std::free_span(&f, &entries);
  t.reset();
}

int main(void) {
  test_shared_consumer();
  test_heap_and_views();
  test_arena();
  test_tracking();
  size_t calls = run_with_failure(SIZE_MAX);

  assert(calls > 0);
  for (size_t i = 0; i < calls; ++i) {
    run_with_failure(i);
  }

  test_alloc_span();
  calls = edit_with_failure(SIZE_MAX);
  assert(calls == 3);
  for (size_t i = 0; i < calls; ++i) {
    assert(edit_with_failure(i) == calls + 1);
  }
}
