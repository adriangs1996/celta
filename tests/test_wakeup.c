#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <std/queue.h>
#include <unistd.h>

static int ready(std::Wakeup* w) {
  struct pollfd fd = {w.reader, POLLIN, 0};

  return poll(&fd, 1, 0);
}

int main(void) {
  std::Queue<uint8_t> q;
  uint8_t space[1], n = 7;

  assert(q.init((std::Buffer){space, 1}) == std::OK);
  for (int i = 0; i < 100; ++i) {
    std::Wakeup w;

    assert(!w.init() && !ready(&w));
    assert(!q.pop(&n));
    assert(q.push(n));
    assert(!w.notify() && !w.notify() && ready(&w));
    assert(!w.drain() && !ready(&w));
    assert(q.pop(&n) && n == 7);
    if (!i) {
      assert(q.push(n));
      std::Wakeup broken = {.reader = w.reader, .writer = -1};

      assert(broken.notify() == EBADF);
      assert(!w.drain());
      assert(q.pop(&n) && n == 7 && !q.pop(&n));

      uint8_t chunk[512] = {};

      while (write(w.writer, chunk, sizeof chunk) > 0) {
      }

      while (write(w.writer, &n, 1) > 0) {
      }

      assert(errno == EAGAIN || errno == EWOULDBLOCK);
      assert(q.push(n));
      assert(!w.notify() && ready(&w));
      assert(!w.drain() && !ready(&w));
      assert(q.pop(&n) && n == 7 && !q.pop(&n));
    }

    int r = w.reader, s = w.writer;

    assert(!w.close());
    assert(fcntl(r, F_GETFD) < 0 && errno == EBADF);
    assert(fcntl(s, F_GETFD) < 0 && errno == EBADF);
  }
}
