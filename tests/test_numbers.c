#undef NDEBUG
#include "../examples/output.h"
#include <assert.h>
#include <std/text.h>

int main(void) {
  uint64_t u = 9;
  int64_t s = 7;

  assert(!std::parse_uint(b"18446744073709551616", 10, UINT64_MAX, &u));
  assert(!std::parse_uint(b"1", 10, 0, &u) && u == 9);
  assert(std::parse_uint(b"0", 10, 0, &u) && !u);
  assert(!std::parse_uint(b"", 10, 8, &u));
  assert(!std::parse_uint(b"2", 2, 8, &u));
  assert(!std::parse_uint(b"2", 1, 8, &u));
  assert(std::parse_uint(b"fF", 16, 255, &u) && u == 255);
  assert(!std::parse_int(b"-", INT64_MIN, INT64_MAX, &s));
  assert(!std::parse_int(b"+1", 0, 9, &s));
  assert(!std::parse_int(b"1x", 0, 9, &s));
  assert(!std::parse_int(b"-9223372036854775809", INT64_MIN, 0, &s) && s == 7);
  Field field;

  assert(digits(&field, 10, 0 - (uint64_t)INT64_MIN, true) == std::OK);
  assert(std::text_equal(field.pending, b"-9223372036854775808"));
  for (size_t i = 0; i <= 20; ++i) {
    assert(std::parse_int((std::Bytes){field.pending.data, i}, INT64_MIN, 0, &s) == (i >= 2));
  }

  assert(s == INT64_MIN);
  assert(std::parse_int(b"9223372036854775807", 0, INT64_MAX, &s) && s == INT64_MAX);
  assert(!std::parse_int(b"9223372036854775808", 0, INT64_MAX, &s) && s == INT64_MAX);
  assert(digits(&field, 17, 1, false) == std::INVALID_ARGUMENT);
  uint64_t seed = UINT64_MAX;

  for (unsigned base = 2; base <= 16; ++base) {
    for (size_t i = 0; i < 128; ++i) {
      assert(digits(&field, base, seed, false) == std::OK);
      assert(std::parse_uint(field.pending, base, UINT64_MAX, &u) && u == seed);
      seed = seed * 6364136223846793005ull + 1;
    }
  }

  uint8_t byte = 41;
  Output out = {.space = {&byte, 1}};

  assert(digits(&field, 10, 1, true) == std::OK);
  assert(std::write_all(&out, &field.pending) == std::FULL && out.space.len == 1);
  assert(byte == 41 && std::text_equal(field.pending, b"-1"));
}
