#pragma once
#include <errno.h>
#include <std/io.h>
#include <sys/types.h>

namespace std {
  // El proveedor del sistema puede interrumpirse o devolver un prefijo.
  static inline Status fill_random(System* ctx, Buffer dst, ssize_t (*take)(void*, size_t)) {
    size_t i = 0;

    while (i < dst.len) {
      size_t n = dst.len - i;
      ssize_t got = take(dst.data + i, n > 256 ? 256 : n);
      if (got < 0 && errno == EINTR) {
        continue;
      }

      if (got <= 0 || (size_t)got > n) {
        ctx.error = got < 0 ? errno : EIO;
        return IO_ERROR;
      }

      i += (size_t)got;
    }

    return OK;
  }
}
