#include <std/text.h>

namespace std {
  bool parse_uint(Bytes bytes, unsigned base, uint64_t limit, uint64_t* out) {
    if (!bytes.len || base < 2 || base > 16) {
      return false;
    }

    uint64_t x = 0;

    for (size_t i = 0; i < bytes.len; ++i) {
      unsigned c = bytes.data[i];
      unsigned digit = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                    : c >= 'a' && c <= 'f'   ? c - 'a' + 10
                                                                             : 16;
      if (digit >= base || digit > limit || x > (limit - digit) / base) {
        return false;
      }

      x = x * base + digit;
    }

    *out = x;
    return true;
  }

  bool parse_int(Bytes bytes, int64_t minimum, int64_t maximum, int64_t* out) {
    bool negative = bytes.len && *bytes.data == '-';
    if (negative && bytes.slice(1, bytes.len - 1, &bytes) != OK) {
      return false;
    }

    uint64_t magnitude;
    if (!parse_uint(bytes, 10, (uint64_t)INT64_MAX + negative, &magnitude)) {
      return false;
    }

    int64_t x = magnitude > INT64_MAX ? INT64_MIN : negative ? -(int64_t)magnitude
                                                             : (int64_t)magnitude;
    if (x < minimum || x > maximum) {
      return false;
    }

    *out = x;
    return true;
  }
}
