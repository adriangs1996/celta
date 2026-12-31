#include "output.h"
#include <string.h>

typedef struct {
  std::Bytes rest;
  size_t fragment;
} Input;

impl std::Reader for Input {
  std::IOResult read(Self* in, std::Buffer dst) {
    if (!dst.len) {
      return (std::IOResult){0, std::OK};
    }

    if (!in.rest.len) {
      return (std::IOResult){0, std::EOF_REACHED};
    }

    if (!in.fragment) {
      return (std::IOResult){0, std::IO_ERROR};
    }

    size_t n = dst.len < in.fragment ? dst.len : in.fragment;
    if (n > in.rest.len) {
      n = in.rest.len;
    }

    std::Bytes data = in.rest;
    if (data.slice(n, data.len - n, &in.rest) != std::OK) {
      return (std::IOResult){0, std::IO_ERROR};
    }

    memcpy(dst.data, data.data, n);
    return (std::IOResult){n, std::OK};
  }
}

// Este ejemplo usa un destino que acepta o rechaza cada pieza completa.
static std::Status copy(std::Reader* reader, std::Writer* writer) {
  uint8_t storage[8];
  std::Buffer buffer = {storage, sizeof storage};

  for (;;) {
    auto r = reader.read(buffer);
    if (r.status == std::EOF_REACHED) {
      return std::OK;
    }

    if (r.status != std::OK) {
      return r.status;
    }

    std::Buffer prefix;
    if (!r.count || buffer.slice(0, r.count, &prefix) != std::OK) {
      return std::IO_ERROR;
    }

    std::Bytes piece = {prefix.data, prefix.len};
    auto status = std::write_all(writer, &piece);
    if (status != std::OK) {
      return status;
    }
  }
}

typedef struct {
  Output out;
  size_t available;
} Link;

impl std::Writer for Link {
  std::IOResult write(Self* link, std::Bytes src) {
    if (!src.len) {
      return (std::IOResult){};
    }

    if (!link.available) {
      return (std::IOResult){0, std::WOULD_BLOCK};
    }

    auto r = link.out.write((std::Bytes){src.data, 1});

    link.available -= r.count;
    return r;
  }
}

static bool resume_number(void) {
  uint8_t bytes[4];
  Link link = {.out.space = {bytes, sizeof bytes}};
  Field field;
  if (digits(&field, 10, 1234, false) != std::OK) {
    return false;
  }

  link.available = 1;
  if (std::write_all(&link, &field.pending) != std::WOULD_BLOCK ||
      field.pending.len != 3 || bytes[0] != '1') {
    return false;
  }

  link.available = 3;
  return std::write_all(&link, &field.pending) == std::OK && !link.out.space.len &&
         !memcmp(bytes, "1234", sizeof bytes);
}

int main(void) {
  if (!resume_number()) {
    return 1;
  }

  const uint8_t data[] = {'T', 'e', 0, 'a', 'r'};
  uint8_t bytes[sizeof data] = {0};
  Input in = {.rest = {data, sizeof data}, .fragment = 2};
  Output out = {.space = {bytes, sizeof bytes}};
  if (copy(&in, &out) != std::OK || in.rest.len || out.space.len ||
      memcmp(bytes, data, sizeof data)) {
    return 1;
  }

  if (copy(&in, &out) != std::OK) {
    return 1;
  }

  // Un byte libre no basta para una pieza de dos.
  in.rest = (std::Bytes){data, sizeof data};
  bytes[0] = 0;
  out.space = (std::Buffer){bytes, 1};
  if (copy(&in, &out) != std::FULL || out.space.len != 1 || bytes[0]) {
    return 1;
  }

  return 0;
}
