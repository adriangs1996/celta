#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <string.h>

#include <std/memory.h>

static void check_empty(std::MemoryChunk chunk) {
  assert(!chunk.data && chunk.size == 0 && chunk.alignment == 0);
}

static void check_chunk(std::MemoryChunk chunk, size_t size, size_t alignment) {
  assert(chunk.data && (uintptr_t)chunk.data % alignment == 0);
  assert(chunk.size == size && chunk.alignment == alignment);
}

static void test_heap(std::Heap* allocator) {
  check_empty(allocator.alloc(0, 1));
  check_empty(allocator.alloc(8, 0));
  check_empty(allocator.alloc(8, 3));
  check_empty(allocator.alloc(8, 2 * alignof(max_align_t)));
  check_empty(allocator.alloc(SIZE_MAX, 1));

  for (size_t a = 1; a <= alignof(max_align_t); a *= 2) {
    std::MemoryChunk chunk = allocator.alloc(1, a);

    check_chunk(chunk, 1, a);
    *(unsigned char*)chunk.data = 0x5a;

    assert(allocator.resize(&chunk, 257));
    check_chunk(chunk, 257, a);
    assert(*(unsigned char*)chunk.data == 0x5a);
    memset(chunk.data, 0xa5, chunk.size);

    void* before = chunk.data;

    assert(!allocator.resize(&chunk, 0));
    assert(!allocator.resize(&chunk, SIZE_MAX));
    check_chunk(chunk, 257, a);
    assert(chunk.data == before);
    for (size_t i = 0; i < chunk.size; ++i) {
      assert(((unsigned char*)chunk.data)[i] == 0xa5);
    }

    assert(allocator.resize(&chunk, 1));
    check_chunk(chunk, 1, a);
    assert(*(unsigned char*)chunk.data == 0xa5);
    allocator.free(&chunk);
    check_empty(chunk);
    assert(!allocator.resize(&chunk, 1));
    allocator.free(&chunk);
    check_empty(chunk);
  }
}

static void test_arena_last_chunk(void) {
  const size_t a = alignof(max_align_t);
  alignas(max_align_t) unsigned char storage[4 * alignof(max_align_t)];
  std::Arena arena;

  arena.init(storage + 1, sizeof storage - 1);

  check_empty(arena.alloc(0, 1));
  check_empty(arena.alloc(8, 3));
  check_empty(arena.alloc(sizeof storage, 1));
  assert(arena.used == 0);

  // El primer byte utilizable depende de la dirección real de la arena.
  std::MemoryChunk chunk = arena.alloc(1, a);

  check_chunk(chunk, 1, a);
  assert(chunk.data == storage + a);
  *(unsigned char*)chunk.data = 42;
  assert(arena.resize(&chunk, 3 * a));
  check_chunk(chunk, 3 * a, a);
  assert(chunk.data == storage + a && arena.used == sizeof storage - 1);
  check_empty(arena.alloc(1, 1));
  assert(!arena.resize(&chunk, 3 * a + 1));
  check_chunk(chunk, 3 * a, a);
  assert(chunk.data == storage + a && arena.used == sizeof storage - 1);
  assert(*(unsigned char*)chunk.data == 42);

  assert(arena.resize(&chunk, 1));
  check_chunk(chunk, 1, a);
  assert(chunk.data == storage + a && arena.used == a);
  arena.free(&chunk);
  check_empty(chunk);
  assert(!arena.resize(&chunk, 1));
  arena.free(&chunk);
  assert(arena.used == a);
  arena.reset();
  assert(arena.used == 0);
}

static void test_arena_relocation(void) {
  unsigned char storage[64];
  std::Arena arena;

  arena.init(storage, sizeof storage);
  auto first = arena.alloc(5, 1);
  auto next = arena.alloc(4, 1);

  check_chunk(first, 5, 1);
  check_chunk(next, 4, 1);
  memcpy(first.data, "12345", 5);
  memcpy(next.data, "6789", 4);

  assert(!arena.resize(&first, sizeof storage));
  check_chunk(first, 5, 1);
  assert(first.data == storage && arena.used == 9);
  assert(memcmp(first.data, "12345", 5) == 0);

  assert(arena.resize(&first, 12));
  check_chunk(first, 12, 1);
  assert(first.data == storage + 9 && arena.used == 21);
  assert(memcmp(first.data, "12345", 5) == 0);
  assert(memcmp(next.data, "6789", 4) == 0);
  assert(arena.resize(&next, 2));
  check_chunk(next, 2, 1);
  assert(memcmp(next.data, "67", 2) == 0 && arena.used == 21);
  arena.free(&first);
  arena.free(&next);
  check_empty(first);
  check_empty(next);
  assert(arena.used == 21);
}

int main(void) {
  unsigned char secret[] = {7, 42, 12};

  std::memory_erase(NULL, 0);
  std::memory_erase(secret, sizeof secret);
  for (size_t i = 0; i < sizeof secret; ++i) {
    assert(!*(volatile unsigned char*)&secret[i]);
  }

  std::Heap heap = {};

  test_heap(&heap);
  test_arena_last_chunk();
  test_arena_relocation();
}
