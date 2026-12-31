#undef NDEBUG
#include "../examples/output.h"
#include <assert.h>
#include <std/binary.h>
#include <string.h>

int main(void) {
  uint8_t bytes[10] = {};
  const uint8_t sample[] = {8, 7, 6, 5, 4, 3, 2, 1};
  Output dest = {.space = {bytes + 1, 8}};
  uint64_t value = 0x0102030405060708;
  Field field;

  assert(little_endian(&field, 8, value) == std::OK);
  assert(std::write_all(&dest, &field.pending) == std::OK && !memcmp(bytes + 1, sample, 8));
  assert(little_endian(&field, 1, 1) == std::OK);
  assert(std::write_all(&dest, &field.pending) == std::FULL && field.pending.len == 1);
  for (size_t n = 0; n < 8; ++n) {
    std::Bytes cursor = {bytes + 1, n};
    uint64_t x = 777;

    assert(!std::read_le(&cursor, 8, &x) && x == 777 && cursor.len == n);
    assert(cursor.data == bytes + 1);
  }

  std::Bytes input = {bytes + 1, 8}, part = {};

  assert(std::take_bytes(&input, 0, &part) && !part.len && input.len == 8);
  assert(!std::take_bytes(&input, SIZE_MAX, &part) && !part.len && input.len == 8);
  assert(!std::read_le(&input, 3, &value) && input.len == 8);
  assert(std::read_le(&input, 8, &value) && value == 0x0102030405060708 && !input.len);
  assert(little_endian(&field, 1, 256) == std::TOO_LARGE);
  assert(little_endian(&field, 0, 0) == std::INVALID_ARGUMENT);
  assert(field.pending.len == 1 && *field.pending.data == 1);
  for (size_t width = 1; width <= 8; width *= 2) {
    uint64_t seed = 7;

    for (size_t i = 0; i < 256; ++i) {
      seed = seed * 6364136223846793005ull + 1;
      std::Bytes src = {(uint8_t*)&seed, width};

      assert(std::read_le(&src, width, &value) && !src.len);
      dest = (Output){.space = {bytes + 1, width}};
      assert(little_endian(&field, width, value) == std::OK);
      assert(std::write_all(&dest, &field.pending) == std::OK && !dest.space.len);
      assert(!memcmp(bytes + 1, &seed, width));
    }
  }
}
