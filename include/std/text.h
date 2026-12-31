#pragma once
#include <std/span.h>

namespace std {
  /// Compares lengths and byte contents, including embedded zeros.
  /// Two empty spans compare equal regardless of their addresses.
  [[nodiscard]] bool text_equal(Bytes a, Bytes b);

  /// Stores the first byte offset of `part` in `at`. An empty pattern
  /// matches at zero. A missing pattern returns false and leaves `at` intact.
  [[nodiscard]] bool text_find(Bytes text, Bytes part, size_t* at);

  /// Borrows the next field from `text`, including empty fields. Start
  /// `cursor` at zero. Each match consumes the entire delimiter. An empty
  /// delimiter yields all remaining text once. The last field sets `cursor`
  /// to `SIZE_MAX`. An exhausted or invalid cursor returns false without
  /// changing either output.
  [[nodiscard]] bool text_split(Bytes text, Bytes delimiter, size_t* cursor, Bytes* field);

  /// Parses one or more ASCII digits in base 2 through 16, accepting
  /// either case for A through F. The entire input must consist of digits
  /// valid in that base. A value above `limit` or invalid input returns
  /// false and leaves `out` unchanged.
  [[nodiscard]] bool parse_uint(Bytes text, unsigned base, uint64_t limit, uint64_t* out);

  /// Parses decimal digits with an optional leading minus sign. A plus
  /// sign, whitespace, or trailing input fails. Both bounds are inclusive.
  /// On failure, returns false and leaves `out` unchanged.
  [[nodiscard]] bool parse_int(Bytes text, int64_t minimum, int64_t maximum, int64_t* out);
}
