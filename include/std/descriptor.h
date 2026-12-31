#pragma once
#include <std/io.h>
#include <sys/types.h>

namespace std {
  /// Identifies the system operation that set `Descriptor.error`.
  typedef enum {
    CLOEXEC,
    NONBLOCK,
    READ,
    WRITE,
    INSPECT,
  } DescriptorStep;

  /// Borrows an open file descriptor. The caller closes it.
  /// On `WOULD_BLOCK` or `IO_ERROR`, inspect `step` and `error` before retrying.
  /// The caller decides whether to retry an interrupted operation.
  typedef struct {
    int fd;
    int error;
    DescriptorStep step;
    bool socket;
    /// Reads and writes of disk files block even in nonblocking mode.
    bool disk;
  } Descriptor;

  impl Descriptor {
    /// Enables close-on-exec and then nonblocking I/O, preserving other flags.
    /// Sets `disk` for files and block devices. Returns `IO_ERROR` on failure
    /// and keeps the changes of the steps that succeeded.
    Status prepare(Self* self);

    /// Stores the user ID of the peer of a connected Unix domain socket.
    /// Returns zero on success or a system error code with `user` unchanged.
    [[nodiscard]] int peer(const Self* self, uid_t* user);
  }

  /// Reads once per nonempty request. A zero-byte read reports `EOF_REACHED`.
  impl Reader for Descriptor;

  /// Set `socket` for stream sockets to suppress `SIGPIPE` on each send.
  /// For an ordinary pipe the caller handles `SIGPIPE` if the reader closes.
  impl Writer for Descriptor;

  /// Returns `fd`, or -1 when `disk` is set.
  impl Pollable for Descriptor;
}
