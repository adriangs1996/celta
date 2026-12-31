#undef NDEBUG
#include <assert.h>
#include <std/utf8.h>
#include <string.h>

int main(void) {
  std::Bytes text = b"a¢€😀";
  size_t ends[] = {0, 1, 1, 3, 3, 3, 6, 6, 6, 6, 10};

  assert(std::utf8_valid(text));
  for (size_t i = 0; i <= text.len; ++i) {
    std::Bytes prefix;

    assert(std::utf8_prefix(text, i, &prefix) == (i == 10 ? std::OK : std::FULL));
    assert(prefix.len == ends[i] && std::utf8_valid(prefix));
    assert(std::utf8_valid((std::Bytes){text.data, i}) == (i == ends[i]));
  }

  uint32_t cp, expected[] = {'a', 162, 8364, 0x1f600};

  for (size_t i = 0; i < 4; ++i) {
    assert(std::utf8_next(&text, &cp) && cp == expected[i]);
  }

  assert(!std::utf8_next(&text, &cp));
  const char* invalid[] = {"\x80", "\xc0\x80", "\xe0\x80\x80", "\xed\xa0\x80", "\xf0\x80\x80\x80", "\xf4\x90\x80\x80", "\xff", "\xc3?"};

  for (size_t i = 0; i < sizeof invalid / sizeof *invalid; ++i) {
    std::Bytes bad = {(const uint8_t*)invalid[i], strlen(invalid[i])};

    assert(std::utf8_prefix(bad, 0, &text) == std::INVALID_ARGUMENT && !text.len);
    assert(!std::utf8_next(&bad, &cp) && cp == 0x1f600);
  }

  uint32_t seed = 12;

  for (int i = 0; i < 4096; ++i) {
    seed = 1664525u * seed + 1013904223u;
    std::Bytes bytes = {(const uint8_t*)&seed, sizeof seed}, prefix;
    auto status = std::utf8_prefix(bytes, 2, &prefix);
    if (status == std::FULL) {
      assert(prefix.len <= 2 && std::utf8_valid(prefix));
    } else {
      assert(status == std::INVALID_ARGUMENT && !std::utf8_valid(bytes));
    }
  }
}
