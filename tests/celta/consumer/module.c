#include <std/hash_map.h>
#include <std/io.h>

typedef struct {
  uint8_t* slot;
} Output;

impl std::Writer for Output {
  std::IOResult write(Self* self, std::Bytes src) {
    if (!src.len) {
      return (std::IOResult){0, std::OK};
    }

    *self->slot = *src.at(0);
    return (std::IOResult){1, std::OK};
  }
}

typedef std::HashMap<uint64_t, uint32_t> PositionIndex;

int render(uint64_t id, uint8_t* slot);

int render(uint64_t id, uint8_t* slot) {
  unsigned char data[512];
  std::Arena arena = {};

  arena.init(data, sizeof(data));
  PositionIndex table = {};
  if (table.reserve(&arena, 2) != std::OK ||
      table.put(&arena, 1, 0) != std::OK ||
      table.put(&arena, UINT64_MAX, 42) != std::OK) {
    return -3;
  }

  const uint32_t* p = table.find(id);
  uint32_t position = p ? *p : 0;
  bool found = p != nullptr;

  table.close(&arena);
  if (!found) {
    return -1;
  }

  uint8_t bytes[] = {(uint8_t)position, 7};
  Output output = {slot};
  std::Bytes pending = {bytes, 2};
  auto result = output.write(pending);
  if (result.status != std::OK || pending.slice(result.count, 1, &pending) != std::OK || *pending.at(0) != 7) {
    return -2;
  }

  return (int)result.count;
}
