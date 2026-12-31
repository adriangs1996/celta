#pragma once
#include <std/span.h>

namespace std {
  /// Returns true if the entire span encodes Unicode scalar values in
  /// UTF-8. Empty input is valid. Overlong encodings and surrogates fail.
  [[nodiscard]] bool utf8_valid(Bytes text);

  /// Decodes one Unicode scalar into `scalar` and advances `rest` past it.
  /// Returns false without changing either argument on empty input or
  /// an invalid or incomplete leading sequence.
  [[nodiscard]] bool utf8_next(Bytes* rest, uint32_t* scalar);

  /// Borrows the longest prefix of at most `limit` bytes ending on a UTF-8
  /// scalar boundary. Returns `OK` if all text fits or `FULL` for a shorter
  /// prefix. Invalid UTF-8 anywhere, even beyond the limit, returns
  /// `INVALID_ARGUMENT` and leaves `out` unchanged.
  Status utf8_prefix(Bytes text, size_t limit, Bytes* out);
}
