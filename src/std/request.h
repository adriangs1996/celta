#pragma once
#include <stddef.h>
#include <stdint.h>

namespace std {
  static inline bool request_fits(size_t bytes, size_t alignment, size_t limit) {
    return bytes > 0 && bytes <= PTRDIFF_MAX && alignment > 0 &&
           alignment <= limit && (alignment & (alignment - 1)) == 0;
  }

  static inline bool valid_request(size_t bytes, size_t alignment) {
    return request_fits(bytes, alignment, alignof(max_align_t));
  }
}
