#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <std/shared_memory.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif

namespace std {
  static bool valid(SharedName name) {
    return name.text[0] == '/' && name.text[1] && memchr(name.text, 0, sizeof name.text) &&
           !strchr(name.text + 1, '/') && strcmp(name.text, "/.") && strcmp(name.text, "/..");
  }

  impl SharedMemory {
    int init(Self* self, SharedName name, size_t size) {
      if (!valid(name) || !size || size > PTRDIFF_MAX || self.bytes.data || self.name.text[0]) {
        return EINVAL;
      }

      int fd = shm_open(name.text, O_CREAT | O_EXCL | O_RDWR, 0600);
      if (fd < 0) {
        return errno;
      }

      void* base = MAP_FAILED;

      if (!ftruncate(fd, (off_t)size)) {
        base = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
      }

      int error = base == MAP_FAILED ? errno : 0;
      if (close(fd) && !error) {
        error = errno;
      }

      if (error) {
        if (base != MAP_FAILED) {
          munmap(base, size);
        }

        shm_unlink(name.text);
        return error;
      }

      *self = (SharedMemory){name, {base, size}};
      return 0;
    }

    SharedName take_name(Self* self) {
      SharedName name = self.name;

      self.name = (SharedName){};
      return name;
    }

    int close(Self* self) {
      int error = 0;

      if (self.bytes.data) {
        if (munmap(self.bytes.data, self.bytes.len)) {
          error = errno;
        } else {
          self.bytes = (Buffer){};
        }
      }

      if (self.name.text[0]) {
        if (!shm_unlink(self.name.text) || errno == ENOENT) {
          self.name = (SharedName){};
        } else if (!error) {
          error = errno;
        }
      }

      return error;
    }
  }

  int shared_open(SharedName name, int* out) {
    if (!valid(name)) {
      return EINVAL;
    }

    int fd = shm_open(name.text, O_RDONLY, 0);
    if (fd < 0) {
      return errno;
    }

    struct stat st;
    int error = 0;

    if (fcntl(fd, F_SETFD, FD_CLOEXEC) || fstat(fd, &st)) {
      error = errno;
    } else if (st.st_uid != geteuid()) {
      error = EACCES;
    }

    if (error) {
      close(fd);
    } else {
      *out = fd;
    }

    return error;
  }

  int shared_read(int fd, uint64_t offset, Buffer dst) {
    if (!dst.len) {
      return 0;
    }

    struct stat st;
    if (fstat(fd, &st)) {
      return errno;
    }

    if (st.st_size < 0 || offset > (uint64_t)st.st_size || dst.len > (uint64_t)st.st_size - offset) {
      return EIO;
    }
#ifdef __APPLE__
    // shm_open no admite pread en Darwin. La copia del núcleo evita SIGBUS si encoge.
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) {
      return EIO;
    }

    size_t delta = offset % (uint64_t)page;
    size_t n = delta + dst.len;
    void* src = mmap(nullptr, n, PROT_READ, MAP_SHARED, fd, (off_t)(offset - delta));
    if (src == MAP_FAILED) {
      return errno;
    }

    mach_vm_size_t copied = 0;
    kern_return_t rc = mach_vm_read_overwrite(mach_task_self(), (mach_vm_address_t)src + delta, dst.len, (mach_vm_address_t)dst.data, &copied);
    int error = rc == KERN_SUCCESS && copied == dst.len ? 0 : EIO;
    if (munmap(src, n) && !error) {
      error = errno;
    }

    return error;
#else
    size_t pos = 0;

    while (pos < dst.len) {
      ssize_t got = pread(fd, dst.data + pos, dst.len - pos, (off_t)(offset + pos));
      if (got < 0 && errno == EINTR) {
        continue;
      }

      if (got <= 0) {
        return got ? errno : EIO;
      }

      pos += (size_t)got;
    }

    return 0;
#endif
  }
}
