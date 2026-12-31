#undef NDEBUG
#include <assert.h>
#include <std/memory.h>
#include <stdckdint.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

static void check_empty(const std::VirtualArena* arena) {
  assert(!arena.base && !arena.reserved);
  assert(!arena.committed && !arena.used && !arena.high_water && !arena.commit_step);
}

static void test_allocations(std::VirtualArena* arena) {
  assert(!arena.alloc(0, 1).data && !arena.alloc(SIZE_MAX, 8).data);
  assert(!arena.alloc(1, 0).data && !arena.alloc(1, 3).data);
  assert(!arena.alloc(1, 8192).data && !arena.used && !arena.committed);
  size_t alignments[] = {1, 8, 64, 4096};

  for (size_t i = 0; i < 4; ++i) {
    size_t a = alignments[i];
    auto c = arena.alloc(1, a);

    assert(c.data && c.size == 1 && c.alignment == a);
    assert((uintptr_t)c.data % a == 0 && (uintptr_t)c.data % 8 == 0);
    assert(!*(unsigned char*)c.data);
    assert(arena.base + arena.used == (unsigned char*)c.data + 8);
    assert(arena.committed == 64 * 1024);
    arena.free(&c);
    assert(!c.data && !c.size && !c.alignment);
    assert(!arena.resize(&c, 1));
    arena.free(&c);
  }

  auto first = arena.alloc(9, 8);

  assert(first.data);
  memset(first.data, 42, first.size);
  auto last = arena.alloc(15, 64);

  assert(last.data);
  unsigned char* data = last.data;

  memset(data, 7, last.size);
  size_t used = arena.used;

  assert(!arena.resize(&first, 8) && !arena.resize(&first, 32));
  assert(!arena.resize(&last, 0) && !arena.resize(&last, SIZE_MAX));
  assert(!arena.resize(&last, arena.reserved));
  assert(last.data == data && last.size == 15 && last.alignment == 64 && data[14] == 7);
  assert(arena.used == used && arena.high_water == used);
  assert(arena.resize(&last, 10) && arena.used == used);
  assert(arena.resize(&last, 16) && arena.used == used);
  assert(data[9] == 7 && data[10] == 0 && data[14] == 0 && data[15] == 0);
  assert(arena.resize(&last, 3) && arena.used == used - 8);
  assert(arena.high_water == used);
  assert(arena.resize(&last, 17) && arena.used == used + 8);
  assert(last.size == 17 && last.alignment == 64);
  assert(last.data == data && data[2] == 7 && data[3] == 0 && data[16] == 0);
  data[8] = 77;
  assert(arena.resize(&last, 1));
  auto reused = arena.alloc(1, 1);

  assert(reused.data == data + 8 && !*(unsigned char*)reused.data);
  assert(first.size == 9 && *(unsigned char*)first.data == 42);
  arena.free(&reused);
  arena.free(&last);
  arena.free(&first);
  assert(arena.used == used);

  auto growing = arena.alloc(1, 8);

  assert(growing.data);
  unsigned char* base = growing.data;

  *base = 33;
  size_t size = arena.reserved - (size_t)(base - arena.base);

  assert(arena.resize(&growing, size));
  assert(growing.data == base && *base == 33 && !base[size - 1]);
  assert(arena.committed == arena.reserved && arena.used == arena.reserved);
  arena.free(&growing);
}

static void test_growth(void) {
  constexpr size_t piece = 1024 * 1024;
  std::VirtualArena arena = {0};

  assert(arena.init(10 * piece) == std::OK);
  std::MemoryChunk chunks[10];

  for (size_t i = 0; i < 10; ++i) {
    chunks[i] = arena.alloc(piece, 1);
    unsigned char* p = chunks[i].data;

    assert(p == arena.base + i * piece && !p[0] && !p[piece - 1]);
    memset(p, (int)i + 1, piece);
  }

  assert(!arena.alloc(1, 1).data);
  assert(arena.used == arena.reserved && arena.committed == arena.used);
  for (size_t i = 0; i < 10; ++i) {
    unsigned char* p = chunks[i].data;

    assert(p[0] == i + 1 && p[piece - 1] == i + 1);
    arena.free(&chunks[i]);
  }

  assert(arena.close() == std::OK);
}

static void test_marks(std::VirtualArena* arena) {
  std::VirtualArena other = {0};

  assert(other.init(8) == std::OK);
  auto result = arena.alloc(1, 1);

  *(unsigned char*)result.data = 73;
  auto outer = arena.mark();
  auto temp = arena.alloc(9, 64);

  memset(temp.data, 42, temp.size);
  auto inner = arena.mark();

  assert(arena.alloc(7, 1).data);
  assert(!arena.alloc(arena.reserved, 1).data);
  size_t high = arena.used, pages = arena.committed;

  assert(arena.rewind(other.mark()) == std::INVALID_ARGUMENT);
  assert(arena.used == high);
  assert(arena.rewind(inner) == std::OK);
  assert(*(unsigned char*)temp.data == 42);
  assert(arena.rewind(outer) == std::OK);
  assert(arena.rewind(inner) == std::INVALID_ARGUMENT);
  auto reused = arena.alloc(9, 64);

  assert(reused.data == temp.data && !memcmp(reused.data, (unsigned char[9]){0}, 9));
  assert(*(unsigned char*)result.data == 73);
  arena.reset();
  assert(!arena.used && arena.high_water == high && arena.committed == pages);
  auto first = arena.alloc(1, 1);

  assert(first.data == result.data && !*(unsigned char*)first.data);
  arena.reset();
  assert(other.close() == std::OK);
}

typedef struct {
  std::VirtualArena arena;
  unsigned id;
} Panel;

static std::Status self_hosted(size_t count) {
  std::VirtualArena owner = {};

  assert(owner.init(4096) == std::OK);
  auto storage = owner.alloc(sizeof(Panel), alignof(Panel));
  Panel* panel = storage.data;

  assert(panel);
  *panel = (Panel){owner, 17};
  owner = (std::VirtualArena){};

  auto mark = panel.arena.mark();
  size_t bytes;
  std::Status status = std::OK;

  if (ckd_mul(&bytes, count, sizeof(int))) {
    status = std::TOO_LARGE;
  } else if (!panel.arena.alloc(bytes, alignof(int)).data) {
    status = std::NO_MEMORY;
  }

  assert(panel.arena.rewind(mark) == std::OK);
  assert(panel.id == 17 && !owner.base);
  owner = panel.arena;
  panel.arena = (std::VirtualArena){};
  owner.free(&storage);
  assert(owner.close() == std::OK);
  return status;
}

int main(void) {
  assert(self_hosted(8) == std::OK);
  assert(self_hosted(PTRDIFF_MAX / sizeof(int)) == std::NO_MEMORY);
  assert(self_hosted(SIZE_MAX) == std::TOO_LARGE);
  long page_size = sysconf(_SC_PAGESIZE);

  assert(page_size > 1);
  size_t page = (size_t)page_size;
  std::VirtualArena arena = {0};

  std::VirtualArena* none = nullptr;

  assert(none.init(page) == std::INVALID_ARGUMENT);
  assert(arena.init(0) == std::INVALID_ARGUMENT);
  assert(arena.init(SIZE_MAX) == std::TOO_LARGE);
  assert(arena.init(PTRDIFF_MAX) == std::TOO_LARGE);
  check_empty(&arena);

  assert(arena.init(page + 1) == std::OK);
  assert(arena.base && (uintptr_t)arena.base % page == 0);
  assert(arena.reserved == page * 2);
  assert(!arena.committed && !arena.used && !arena.high_water);
  unsigned char* base = arena.base;

  assert(arena.init(1) == std::INVALID_ARGUMENT);
  assert(arena.base == base && arena.reserved == page * 2);
  assert(arena.close() == std::OK);
  check_empty(&arena);
  assert(arena.close() == std::INVALID_ARGUMENT);
  assert(none.close() == std::INVALID_ARGUMENT);

  assert(arena.init(page) == std::OK);
  auto exact = arena.alloc(1, 1);

  assert(exact.data == arena.base && arena.reserved == page && arena.committed == page);
  assert(arena.resize(&exact, page));
  assert(!arena.resize(&exact, page + 1));
  assert(arena.used == page && exact.size == page);
  arena.free(&exact);
  assert(arena.close() == std::OK);

  assert(arena.init(128 * 1024) == std::OK);
  test_allocations(&arena);
  test_growth();
  assert(arena.close() == std::OK);
  check_empty(&arena);
  assert(arena.init(page) == std::OK);
  test_marks(&arena);
  auto old = arena.alloc(128, 1);

  memset(old.data, 37, 128);
  arena.reset();
  auto head = arena.alloc(1, 1);
  auto tail = arena.alloc(1, 64);

  *(unsigned char*)head.data = *(unsigned char*)tail.data = 73;
  arena.erase();
  assert(!arena.used && arena.high_water == 128);
#if !__has_feature(address_sanitizer)
  for (size_t i = 0; i < 72; ++i) {
    assert(!((volatile unsigned char*)arena.base)[i]);
  }

  assert(arena.base[72] == 37);
#endif
  auto clean = arena.alloc(128, 1);

  assert(!memcmp(clean.data, (unsigned char[128]){0}, 128));
  assert(arena.close() == std::OK);
}
