#pragma once
#include <std/span.h>

namespace std {
  /// Borrows the next `count` bytes in `field` and advances `cursor`.
  /// The two descriptors must be distinct. A zero count succeeds. If the
  /// range is unavailable, returns false and leaves both unchanged.
  [[nodiscard]] bool take_bytes(Bytes* cursor, size_t count, Bytes* field);

  /// Consumes an unsigned little-endian integer of 1, 2, 4, or 8 bytes.
  /// An unsupported width or short input returns false without changing
  /// `cursor` or `value`. The output must be separate from the cursor.
  [[nodiscard]] bool read_le(Bytes* cursor, size_t width, uint64_t* value);
}
