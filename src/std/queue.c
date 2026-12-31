#include <errno.h>
#include <std/descriptor.h>
#include <std/queue.h>
#include <unistd.h>

namespace std {
  generic<T>
  impl Queue<T> {
    Status init(Self* self, Span<T> slots) {
      if (!slots.data || !slots.len || (slots.len & (slots.len - 1))) {
        return INVALID_ARGUMENT;
      }

      if (slots.len > UINT32_MAX || slots.len > PTRDIFF_MAX / sizeof(T)) {
        return TOO_LARGE;
      }

      atomic_init(&self.written, 0);
      atomic_init(&self.read, 0);
      self.slots = slots;
      return OK;
    }

    bool push(Self* self, T value) {
      uint32_t n = atomic_load_explicit(&self.written, memory_order_relaxed);
      if (n - atomic_load_explicit(&self.read, memory_order_acquire) == self.slots.len) {
        return false;
      }

      *self.slots.at(n & (self.slots.len - 1)) = value;
      atomic_store_explicit(&self.written, n + 1, memory_order_release);
      return true;
    }

    bool pop(Self* self, T* out) {
      uint32_t n = atomic_load_explicit(&self.read, memory_order_relaxed);
      if (n == atomic_load_explicit(&self.written, memory_order_acquire)) {
        return false;
      }

      *out = *self.slots.at(n & (self.slots.len - 1));
      atomic_store_explicit(&self.read, n + 1, memory_order_release);
      return true;
    }
  }

  impl Wakeup {
    int init(Self* self) {
      int pair[2];
      if (pipe(pair)) {
        return errno;
      }

      for (int i = 0; i < 2; ++i) {
        Descriptor d = {.fd = pair[i]};
        if (d.prepare() != OK) {
          close(pair[0]);
          close(pair[1]);
          return d.error;
        }
      }

      *self = (Wakeup){pair[0], pair[1]};
      return 0;
    }

    int notify(const Self* self) {
      ssize_t n;

      do {
        n = write(self.writer, "!", 1);
      } while (n < 0 && errno == EINTR);

      if (n == 1 || (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))) {
        return 0;
      }

      return n < 0 ? errno : EIO;
    }

    int drain(const Self* self) {
      unsigned char buf[256];

      for (;;) {
        ssize_t n = read(self.reader, buf, sizeof buf);
        if (!n) {
          return EPIPE;
        }

        if (n < 0 && errno != EINTR) {
          return errno == EAGAIN || errno == EWOULDBLOCK ? 0 : errno;
        }
      }
    }

    int close(Self* self) {
      int error = close(self.writer) ? errno : 0;
      if (close(self.reader) && !error) {
        error = errno;
      }

      *self = (Wakeup){-1, -1};
      return error;
    }
  }

  impl Pollable for Wakeup {
    int handle(const Self* self) {
      return self.reader;
    }
  }
}
