#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include "entropy.h"
#include <stdckdint.h>
#include <sys/random.h>
#include <time.h>

namespace std {
  impl Clock for System {
    Status monotonic_ns(Self* self, uint64_t* ns) {
      struct timespec t;
      if (clock_gettime(CLOCK_MONOTONIC, &t)) {
        self.error = errno;
        return IO_ERROR;
      }

      uint64_t value;
      if (ckd_mul(&value, t.tv_sec, 1000000000) || ckd_add(&value, value, t.tv_nsec)) {
        return TOO_LARGE;
      }

      *ns = value;
      return OK;
    }

    Status wall_ms(Self* self, int64_t* ms) {
      struct timespec t;
      if (clock_gettime(CLOCK_REALTIME, &t)) {
        self.error = errno;
        return IO_ERROR;
      }

      int64_t value;
      if (ckd_mul(&value, t.tv_sec, 1000) || ckd_add(&value, value, t.tv_nsec / 1000000)) {
        return TOO_LARGE;
      }

      *ms = value;
      return OK;
    }
  }

  static ssize_t entropy(void* data, size_t n) {
#ifdef __linux__
    return getrandom(data, n, 0);
#else
    return getentropy(data, n) ? -1 : (ssize_t)n;
#endif
  }

  impl Random for System {
    Status fill(Self* self, Buffer dst) {
      return fill_random(self, dst, entropy);
    }
  }

  generic<T>
  Status advance_io(Span<T>* pending, IOResult result) {
    if (result.status != OK) {
      return result.count ? IO_ERROR : result.status;
    }

    if (!result.count || result.count > pending.len ||
        pending.slice(result.count, pending.len - result.count, pending) != OK) {
      return IO_ERROR;
    }

    return OK;
  }

  Status read_all(Reader* reader, Buffer* pending) {
    while (pending.len) {
      Status status = advance_io(pending, reader.read(*pending));
      if (status != OK) {
        return status;
      }
    }

    return OK;
  }

  Status write_all(Writer* writer, Bytes* pending) {
    while (pending.len) {
      Status status = advance_io(pending, writer.write(*pending));
      if (status != OK) {
        return status;
      }
    }

    return OK;
  }
}
