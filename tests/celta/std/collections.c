#undef NDEBUG
#include <assert.h>
#include <limits.h>
#include <std/hash_map.h>
#include <std/vector.h>
#ifdef TEST_ALLOCATORS
#include <std/testing.h>
#include <string.h>
#endif

typedef std::HashMap<uint64_t, uint32_t> Index;

void exercise(std::Allocator* memory) {
  std::Vector<int> v = {};
  int value = 0;

  assert(v.pop(&value) == std::OUT_OF_RANGE);
  assert(v.push_assume_capacity(1) == std::FULL);
  assert(v.reserve(memory, 1) == std::OK);
  assert(v.push_assume_capacity(42) == std::OK);
  assert(v.push(memory, *v.at(0)) == std::OK);
  std::Span<int> view = v.span();

  assert(*view.at(1) == 42 && !v.at(2));
  std::Vector<int>* p = &v;

  assert(*v.span().view().at(1) == 42 && p.span().view().data == v.data);
  assert(v.pop(&value) == std::OK && value == 42);
  v.clear();
  assert(!v.len && v.capacity == 2);
  assert(v.reserve(memory, SIZE_MAX) == std::TOO_LARGE);
  std::MemoryChunk chunk = v.take_chunk();

  assert(!v.data && chunk.size == 2 * sizeof(int));
  memory.free(&chunk);
  assert(!chunk.data);

  Index map = {.seed = 23};

  assert(!map.find(0) && !map.remove(0));
  assert(map.reserve(memory, SIZE_MAX) == std::TOO_LARGE);
  assert(map.reserve(memory, 128) == std::OK);
  auto storage = map.slots.data;

  for (uint32_t round = 0; round < 10; ++round) {
    for (uint32_t i = 0; i < 128; ++i) {
      assert(map.put(memory, UINT64_MAX - i, i) == std::OK);
    }

    assert(map.put(memory, UINT64_MAX, 0) == std::OK);
    assert(*map.find(UINT64_MAX) == 0 && map.count == 128);
    map.clear();
    assert(!map.find(UINT64_MAX) && storage == map.slots.data && map.seed == 23);
  }

  map.close(memory);
  assert(!map.count && !map.capacity());
}

typedef struct {
  uint64_t id;
  int ignored;
} Key;

// Todas las claves chocan y solo cuenta el identificador.
impl std::Key for Key {
  uint64_t hash(const Self* self, uint64_t seed) {
    (void)self;
    return seed;
  }

  bool equal(const Self* self, const Self* other) {
    return self.id == other.id;
  }
}

static void moving(void) {
  std::VirtualArena arena = {};

  assert(arena.init(65536) == std::OK);
  std::MovingArena memory = {&arena};
  auto mark = arena.mark();

  exercise(&memory);
  assert(arena.rewind(mark) == std::OK);

  std::Vector<int> a = {}, b = {};

  for (int i = 0; i < 100; ++i) {
    assert(a.push(&memory, i) == std::OK && b.push(&memory, -i) == std::OK);
  }

  for (int i = 0; i < 100; ++i) {
    assert(*a.at((size_t)i) == i && *b.at((size_t)i) == -i);
  }

  auto data = a.data;
  size_t used = arena.used, capacity = a.capacity;

  assert(a.reserve(&memory, arena.reserved) == std::NO_MEMORY);
  assert(a.data == data && a.capacity == capacity && arena.used == used && *a.at(99) == 99);
  a.close(&memory);
  b.close(&memory);

  std::MemoryChunk first = memory.alloc(9, 64), last = memory.alloc(1, 1);

  assert(first.data && last.data);
  uint8_t* bytes = first.data;

  memset(bytes, 7, 9);
  used = arena.used;
  assert(!memory.resize(&first, 0) && !memory.resize(&first, SIZE_MAX));
  assert(first.data == bytes && first.size == 9 && arena.used == used);
  assert(memory.resize(&first, 3) && first.data == bytes && first.size == 3 && arena.used == used);
  assert(memory.resize(&first, 32) && first.data != bytes && first.size == 32);
  assert((uintptr_t)first.data % 64 == 0 && arena.used > used);
  uint8_t expected[32] = {7, 7, 7};

  assert(!memcmp(first.data, expected, sizeof(expected)));
  bytes = first.data;
  assert(memory.resize(&first, 64) && first.data == bytes);
  auto stale = first;

  memory.free(&first);
  assert(!first.data && !memory.resize(&first, 8));
  assert(arena.close() == std::OK);
  assert(!memory.resize(&stale, 8) && !memory.resize(&stale, 128));
}

generic<K>
void integer_key(K low, K high) {
  std::Heap heap = {};
  std::HashMap<K, int> map = {};

  assert(map.put(&heap, low, 1) == std::OK && map.put(&heap, high, 2) == std::OK);
  assert(map.count == 2 && *map.find(low) == 1 && *map.find(high) == 2);
  assert(map.remove(low) && !map.find(low) && *map.find(high) == 2);
  map.close(&heap);
}

static void integer_keys(void) {
  integer_key(false, true);
  integer_key('a', 'b');
  integer_key((signed char)-1, (signed char)1);
  integer_key((unsigned char)0, (unsigned char)255);
  integer_key((short)-1, (short)1);
  integer_key((unsigned short)0, (unsigned short)65535);
  integer_key(INT_MIN, INT_MAX);
  integer_key(0U, UINT_MAX);
  integer_key(LONG_MIN, LONG_MAX);
  integer_key(0UL, ULONG_MAX);
  integer_key(LLONG_MIN, LLONG_MAX);
  integer_key(0ULL, ULLONG_MAX);
  integer_key((size_t)0, SIZE_MAX);
}

static void collisions(void) {
  std::Heap heap = {};
  std::HashMap<Key, double> map = {.seed = 7};

  for (unsigned i = 0; i < 128; ++i) {
    assert(map.put(&heap, (Key){.id = i}, i) == std::OK);
  }

  for (unsigned i = 0; i < 128; i += 2) {
    assert(map.remove((Key){.id = i}));
  }

  assert(map.count == 64);
  for (unsigned i = 0; i < 128; ++i) {
    const double* p = map.find((Key){i, 1});

    assert(i % 2 ? p && *p == i : !p);
  }

  map.close(&heap);
  uint8_t a[] = {7, 0, 3}, b[] = {7, 0, 3};
  std::HashMap<std::Bytes, int> names = {};
  std::Bytes first = {a, 3}, second = {b, 3}, empty = {};

  assert(names.put(&heap, first, 9) == std::OK);
  assert(names.put(&heap, second, 42) == std::OK);
  assert(names.put(&heap, empty, 1) == std::OK);
  assert(names.count == 2 && *names.find(first) == 42 && *names.find(empty) == 1);
  names.close(&heap);
}

#ifdef TEST_ALLOCATORS
static void failures(void) {
  std::Heap heap = {};
  std::Tracking<std::Heap> tracker = {.backing = &heap};
  std::Failing<std::Tracking<std::Heap>> f;

  for (size_t i = 0; i < 2; ++i) {
    f.init(&tracker, SIZE_MAX);
    std::Vector<int> v = {};

    if (i) {
      assert(v.reserve(&f, 1) == std::OK);
      assert(v.push(&f, 17) == std::OK);
    }

    auto first = v.at(0);
    size_t capacity = v.capacity;

    f.init(&tracker, 0);
    assert(v.push(&f, 23) == std::NO_MEMORY);
    assert(v.len == i && v.at(0) == first && v.capacity == capacity);
    assert(!i || *v.at(0) == 17);
    v.close(&f);

    Index index = {};

    f.init(&tracker, SIZE_MAX);
    if (i) {
      assert(index.put(&f, 5, 65) == std::OK);
    }

    auto value = index.find(5);

    f.init(&tracker, 0);
    assert(index.reserve(&f, 128) == std::NO_MEMORY);
    assert(index.count == i && index.find(5) == value);
    assert(!i || *index.find(5) == 65);
    assert(index.reserve(&f, 128) == std::OK);
    index.close(&f);
    assert(tracker.check() == std::OK);
    tracker.reset();
  }
}
#endif

int main(void) {
  std::Heap heap = {};

  exercise(&heap);
  std::VirtualArena arena = {};

  assert(arena.init(65536) == std::OK);
  auto mark = arena.mark();

  exercise(&arena);
  assert(arena.rewind(mark) == std::OK);
  std::Vector<int> items = {};

  assert(items.reserve(&arena, 1) == std::OK && items.push(&arena, 9) == std::OK);
  auto other = arena.alloc(1, 1);

  assert(other.data && items.push(&arena, 10) == std::NO_MEMORY);
  assert(items.len == 1 && *items.at(0) == 9);
  items.close(&arena);
  arena.free(&other);
  arena.erase();
  assert(arena.close() == std::OK);
  moving();
  integer_keys();
  collisions();
#ifdef TEST_ALLOCATORS
  failures();
#endif
}
