#pragma once
#include <errno.h>
#include <fcntl.h>
#include <std/descriptor.h>

namespace std {
  static inline Status prepare_with(Descriptor* d, int (*control)(int, int, ...)) {
    d.step = CLOEXEC;
    int flags = control(d.fd, F_GETFD);
    if (flags < 0 || (!(flags & FD_CLOEXEC) && control(d.fd, F_SETFD, flags | FD_CLOEXEC) < 0)) {
      goto fail;
    }

    d.step = NONBLOCK;
    flags = control(d.fd, F_GETFL);
    if (flags < 0 || (!(flags & O_NONBLOCK) && control(d.fd, F_SETFL, flags | O_NONBLOCK) < 0)) {
      goto fail;
    }

    return OK;
  fail:
    d.error = errno;
    return IO_ERROR;
  }
}
