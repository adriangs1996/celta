#undef NDEBUG
#include "output.h"
#include <assert.h>
#include <std/memory.h>
#include <string.h>

static std::Status draft(std::Allocator* memory, std::Writer* writer, std::Bytes message, size_t count) {
  std::Bytes field;
  auto status = message.slice(1, count, &field);
  if (status != std::OK || !count) {
    return status;
  }

  auto copy = memory.alloc(count, 1);
  if (!copy.data) {
    return std::NO_MEMORY;
  }

  memcpy(copy.data, field.data, count);
  auto w = writer.write((std::Bytes){copy.data, count});

  memory.free(&copy);
  if (w.status != std::OK) {
    return w.status;
  }

  return w.count == count ? std::OK : std::IO_ERROR;
}

static void panel(std::Allocator* memory, std::VirtualArena* owner) {
  uint8_t input[] = {2, 'O', 'K'};
  std::Bytes message = {input, sizeof input};
  auto result = memory.alloc(3, 1);

  assert(result.data);
  memset(result.data, '!', 3);
  Output out = {.space = {result.data, 2}};
  std::ArenaMark mark = {};

  if (owner) {
    mark = owner.mark();
  }

  assert(draft(memory, &out, message, 2) == std::OK);
  assert(draft(memory, &out, message, 1) == std::FULL);
  assert(draft(memory, &out, message, 3) == std::OUT_OF_RANGE);
  if (owner) {
    assert(owner.rewind(mark) == std::OK);
  }

  memset(input, 0, sizeof input);
  auto reused = memory.alloc(2, 1);

  assert(reused.data);
  memset(reused.data, 'x', 2);
  assert(!memcmp(result.data, "OK!", 3));
  memory.free(&reused);
  memory.free(&result);
}

int main(void) {
  std::Heap heap = {};

  panel(&heap, NULL);
  std::VirtualArena arena = {};

  assert(arena.init(4096) == std::OK);
  panel(&arena, &arena);
  assert(arena.close() == std::OK);

  uint8_t sentinel = 7;
  Output out = {.space = {&sentinel, 1}};
  std::Bytes message = b"ab";
  std::Arena empty = {};

  assert(draft(&empty, &out, message, 0) == std::OK);
  assert(draft(&empty, &out, message, 1) == std::NO_MEMORY);
  assert(sentinel == 7 && out.space.len == 1);
}
