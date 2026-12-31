#include <std/binary.h>

namespace std {
  bool take_bytes(Bytes* cursor, size_t count, Bytes* field) {
    Bytes prefix;
    if (cursor.slice(0, count, &prefix) != OK ||
        cursor.slice(count, cursor.len - count, cursor) != OK) {
      return false;
    }

    *field = prefix;
    return true;
  }

  static bool valid_width(size_t n) {
    return n == 1 || n == 2 || n == 4 || n == 8;
  }

  bool read_le(Bytes* cursor, size_t width, uint64_t* value) {
    Bytes bytes;
    if (!valid_width(width) || !take_bytes(cursor, width, &bytes)) {
      return false;
    }

    uint64_t result = 0;

    for (size_t i = 0; i < width; ++i) {
      result |= (uint64_t)bytes.data[i] << (8 * i);
    }

    *value = result;
    return true;
  }
}
