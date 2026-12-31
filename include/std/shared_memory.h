#pragma once
#include <std/span.h>

namespace std {
  /// A null-terminated POSIX name with a leading slash and a single
  /// nonempty component other than `.` or `..`.
  typedef struct {
    char text[256];
  } SharedName;

  /// Owns a shared mapping and, until transferred, the duty to unlink its
  /// name. Initialize with `{}`. Direct access through `bytes` requires
  /// control over the object's size for the duration of the access.
  typedef struct {
    SharedName name;
    Buffer bytes;
  } SharedMemory;

  impl SharedMemory {
    /// Exclusively creates and maps `size` writable bytes. Requires an empty
    /// owner, a valid name, and a size from 1 through `PTRDIFF_MAX`.
    /// Returns zero on success or a system error with the owner unchanged.
    [[nodiscard]] int init(Self* self, SharedName name, size_t size);

    /// Transfers responsibility for `shm_unlink` to the caller, keeping
    /// the mapping live. Returns an empty name if already transferred.
    /// Reusing the name before unlinking can remove the wrong object.
    [[nodiscard]] SharedName take_name(Self* self);

    /// Unmaps the bytes and unlinks any name still owned. Returns zero
    /// on success. On error, the descriptor retains only the resources
    /// that still need cleanup and the return value is the first error.
    [[nodiscard]] int close(Self* self);
  }

  /// Opens a read-only, close-on-exec descriptor for an object owned by
  /// the effective user. On success, returns zero and the caller closes
  /// `fd`. A system error leaves `fd` unchanged.
  [[nodiscard]] int shared_open(SharedName name, int* fd);

  /// Copies bytes at `offset` into `dst` without changing the file position.
  /// Zero means the entire range was copied. On error, discard all of `dst`.
  /// Concurrent writes can produce a mixture of old and new data.
  [[nodiscard]] int shared_read(int fd, uint64_t offset, Buffer dst);
}
