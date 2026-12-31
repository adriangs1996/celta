#undef NDEBUG
#include "../../examples/output.h"
#include <assert.h>
#include <std/binary.h>
#include <std/hash_map.h>
#include <std/text.h>
#include <std/utf8.h>
#include <string.h>

static std::Status compose(std::Allocator* memory, std::Bytes packet, Output* output) {
  std::HashMap<std::Bytes, uint32_t> index = {.seed = 41};
  std::Status status = index.reserve(memory, 2);
  if (status != std::OK) {
    return status;
  }

  status = std::INVALID_ARGUMENT;
  for (uint32_t slot = 0; slot < 2; ++slot) {
    uint64_t n;
    std::Bytes name;
    if (!std::read_le(&packet, 1, &n) || !std::take_bytes(&packet, (size_t)n, &name) ||
        !std::utf8_valid(name)) {
      goto done;
    }

    status = index.put(memory, name, slot);
    if (status != std::OK) {
      goto done;
    }

    status = std::INVALID_ARGUMENT;
  }

  const uint32_t* position = index.find(b"eu");
  std::Bytes prefix;
  if (!position || packet.len != 5 ||
      std::utf8_prefix(packet, 4, &prefix) != std::FULL) {
    goto done;
  }

  if (output.space.len < 3 + prefix.len) {
    status = std::FULL;
    goto done;
  }

  Field field;

  status = little_endian(&field, 2, *position);
  if (status == std::OK) {
    status = std::write_all(output, &field.pending);
  }

  if (status == std::OK) {
    status = little_endian(&field, 1, prefix.len);
  }

  if (status == std::OK) {
    status = std::write_all(output, &field.pending);
  }

  if (status == std::OK) {
    status = std::write_all(output, &prefix);
  }

done:
  index.clear();
  index.close(memory);
  return status;
}

int main(void) {
  const uint8_t bytes[] = {2, 'u', 's', 2, 'e', 'u', 'a', 0xc2, 0xa2, 0xc2, 0xa2};
  const uint8_t expected[] = {1, 0, 3, 'a', 0xc2, 0xa2};
  uint8_t buffer[sizeof expected] = {};
  Output out = {.space = {buffer, sizeof buffer}};
  std::Heap heap = {};

  for (size_t i = 0; i < sizeof bytes; ++i) {
    assert(compose(&heap, (std::Bytes){bytes, i}, &out) == std::INVALID_ARGUMENT);
  }

  std::Bytes packet = {bytes, sizeof bytes};
  std::Arena empty = {};

  assert(compose(&empty, packet, &out) == std::NO_MEMORY && out.space.len == sizeof buffer);
  assert(compose(&heap, packet, &out) == std::OK && !out.space.len);
  assert(!memcmp(buffer, expected, sizeof buffer));
  std::Bytes cursor = {buffer, sizeof buffer}, field;
  uint64_t id, n;

  assert(std::read_le(&cursor, 2, &id) && id == 1);
  assert(std::read_le(&cursor, 1, &n) && n == 3);
  assert(std::take_bytes(&cursor, (size_t)n, &field) && !cursor.len);
  assert(std::text_equal(field, b"a¢"));
}
