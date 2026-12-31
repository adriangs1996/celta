#undef NDEBUG
#include "../examples/output.h"
#include <assert.h>
#include <std/text.h>
#include <string.h>

static void compose(std::Writer* out) {
  size_t cursor = 0, pos = 7;
  std::Bytes line = b"a\0b::", field;
  std::Bytes sep = b"::";

  assert(std::text_find(line, sep, &pos) && pos == 3);
  assert(!std::text_find(sep, line, &pos) && pos == 3);
  assert(std::text_find(line, (std::Bytes){}, &pos) && !pos);
  assert(std::text_split(line, sep, &cursor, &field) && field.len == 3);
  auto r = out.write(field);

  assert(r.status == std::OK && r.count == 3);
  assert(std::text_split(line, sep, &cursor, &field) && !field.len);
  assert(!std::text_split(line, sep, &cursor, &field));
  cursor = 0;
  assert(std::text_split(line, (std::Bytes){}, &cursor, &field));
  assert(std::text_equal(field, line) && cursor == SIZE_MAX);
  assert(out.write(sep).status == std::FULL);
}

int main(void) {
  uint8_t bytes[4] = {};
  Output out = {.space = {bytes, 4}};

  compose(&out);
  assert(!memcmp(bytes, "a\0b", 3));
  std::Bytes piece = b"x";

  assert(out.write(piece).status == std::FULL && !bytes[3]);
  out = (Output){.space = {bytes, 1}};
  assert(out.write(piece).count == 1 && bytes[0] == 'x');
  unsigned seed = 41;

  for (size_t i = 0; i < 128; ++i) {
    seed = seed * 1664525u + 1013904223u;
    uint8_t key = (uint8_t)seed;

    for (size_t n = 0; n <= sizeof bytes; ++n) {
      size_t pos;

      assert(std::text_find((std::Bytes){bytes, n}, (std::Bytes){&key, 1}, &pos) == (memchr(bytes, key, n) != NULL));
    }
  }
}
