#include <std/utf8.h>

namespace std {
  bool utf8_next(Bytes* rest, uint32_t* scalar) {
    if (!rest.len) {
      return false;
    }

    uint8_t lead = *rest.data;
    if (lead >= 0x80 && (lead < 0xc2 || lead > 0xf4)) {
      return false;
    }

    size_t n = lead < 0x80 ? 1 : lead < 0xe0 ? 2
                             : lead < 0xf0   ? 3
                                             : 4;
    if (n > rest.len) {
      return false;
    }

    uint32_t cp = n == 1 ? lead : lead & (0x7fu >> n);

    for (size_t i = 1; i < n; ++i) {
      uint8_t byte = rest.data[i];
      if ((byte & 0xc0) != 0x80) {
        return false;
      }

      cp = (cp << 6) | (byte & 63);
    }

    if ((n == 3 && cp < 0x800) || (n == 4 && cp < 0x10000) ||
        (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff) {
      return false;
    }

    if (rest.slice(n, rest.len - n, rest) != OK) {
      return false;
    }

    *scalar = cp;
    return true;
  }

  Status utf8_prefix(Bytes text, size_t limit, Bytes* out) {
    Bytes rest = text;
    size_t kept = 0;

    while (rest.len) {
      uint32_t cp;
      if (!utf8_next(&rest, &cp)) {
        return INVALID_ARGUMENT;
      }

      if (text.len - rest.len <= limit) {
        kept = text.len - rest.len;
      }
    }

    *out = (Bytes){text.data, kept};
    return kept == text.len ? OK : FULL;
  }

  bool utf8_valid(Bytes text) {
    return utf8_prefix(text, text.len, &text) == OK;
  }
}
