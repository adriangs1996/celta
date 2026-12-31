#pragma once
#include <std/io.h>
#include <string.h>

typedef struct {
  std::Buffer space;
  std::Status error;
} Output;

impl std::Writer for Output {
  std::IOResult write(Self* out, std::Bytes src) {
    if (!src.len) {
      return (std::IOResult){0, std::OK};
    }

    if (!out.error && src.len > out.space.len) {
      out.error = std::FULL;
    }

    if (out.error) {
      return (std::IOResult){0, out.error};
    }

    std::Buffer space = out.space;
    if (space.slice(src.len, space.len - src.len, &out.space) != std::OK) {
      out.error = std::IO_ERROR;
      return (std::IOResult){0, out.error};
    }

    memcpy(space.data, src.data, src.len);
    return (std::IOResult){src.len, std::OK};
  }
}

// La sesión mantiene el campo inmóvil hasta consumir pending.
typedef struct {
  uint8_t bytes[65];
  std::Bytes pending;
} Field;

static inline std::Status digits(Field* field, unsigned base, uint64_t value, bool negative) {
  if (base < 2 || base > 16) {
    return std::INVALID_ARGUMENT;
  }

  static const uint8_t alphabet[] = "0123456789abcdef";
  std::Bytes symbols = {alphabet, sizeof alphabet};
  std::Buffer buf = {field.bytes, sizeof field.bytes};
  size_t i = buf.len;

  do {
    *buf.at(--i) = *symbols.at(value % base);
    value /= base;
  } while (value);

  if (negative) {
    *buf.at(--i) = '-';
  }

  field.pending = (std::Bytes){buf.at(i), buf.len - i};
  return std::OK;
}

static inline std::Status little_endian(Field* field, size_t width, uint64_t value) {
  if (width != 1 && width != 2 && width != 4 && width != 8) {
    return std::INVALID_ARGUMENT;
  }

  if (width < 8 && value >> (8 * width)) {
    return std::TOO_LARGE;
  }

  std::Buffer buf = {field.bytes, sizeof field.bytes};

  for (size_t i = 0; i < width; ++i) {
    *buf.at(i) = (uint8_t)value;
    value >>= 8;
  }

  field.pending = (std::Bytes){buf.data, width};
  return std::OK;
}
