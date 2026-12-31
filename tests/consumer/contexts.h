#pragma once
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <std/io.h>
#include <std/task.h>
#include <std/threads.h>
#include <sys/socket.h>

typedef struct {
  int fd;
  int error;
} Channel;

static inline std::IOResult progress(Channel* ch, ssize_t n) {
  if (n >= 0) {
    return (std::IOResult){(size_t)n, n ? std::OK : std::EOF_REACHED};
  }

  ch.error = errno;
  return (std::IOResult){0, errno == EAGAIN || errno == EWOULDBLOCK ? std::WOULD_BLOCK : std::IO_ERROR};
}

impl std::Reader for Channel {
  std::IOResult read(Self* ch, std::Buffer dst) {
    if (!dst.len) {
      return (std::IOResult){};
    }

    return progress(ch, recv(ch.fd, dst.data, dst.len, 0));
  }
}

impl std::Writer for Channel {
  std::IOResult write(Self* ch, std::Bytes src) {
    if (!src.len) {
      return (std::IOResult){};
    }

    return progress(ch, send(ch.fd, src.data, src.len, MSG_DONTWAIT | MSG_NOSIGNAL));
  }
}
