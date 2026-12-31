#include <std/text.h>
#include <string.h>

namespace std {
  bool text_equal(Bytes a, Bytes b) {
    return a.len == b.len && (!a.len || !memcmp(a.data, b.data, a.len));
  }

  bool text_find(Bytes text, Bytes part, size_t* at) {
    if (part.len > text.len) {
      return false;
    }

    for (size_t i = 0; i <= text.len - part.len; ++i) {
      if (!part.len || !memcmp(text.data + i, part.data, part.len)) {
        *at = i;
        return true;
      }
    }

    return false;
  }

  bool text_split(Bytes text, Bytes delimiter, size_t* cursor, Bytes* field) {
    size_t start = *cursor;
    Bytes rest;
    if (start == SIZE_MAX || start > text.len ||
        text.slice(start, text.len - start, &rest) != OK) {
      return false;
    }

    size_t n = rest.len;
    bool more = delimiter.len && text_find(rest, delimiter, &n);

    if (rest.slice(0, n, field) != OK) {
      return false;
    }

    *cursor = more ? start + n + delimiter.len : SIZE_MAX;
    return true;
  }
}
