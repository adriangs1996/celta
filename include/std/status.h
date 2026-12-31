#pragma once

namespace std {
  /// The outcome of a fallible operation. `OK` is zero. The names
  /// `EOF_REACHED` and `TOO_LARGE` avoid the C library macros `EOF` and
  /// `OVERFLOW`.
  typedef enum [[nodiscard]] {
    OK = 0,
    NO_MEMORY,
    TOO_LARGE,
    INVALID_ARGUMENT,
    MEMORY_ERROR,
    FULL,
    OUT_OF_RANGE,
    EOF_REACHED,
    WOULD_BLOCK,
    IO_ERROR,
    CANCELLED,
    TIMED_OUT,
  } Status;
}
