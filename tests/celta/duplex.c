#include <std/io.h>

typedef struct {
  uint8_t byte;
} Channel;

impl std::Reader for Channel {
  std::IOResult read(Self* self, std::Buffer dst) {
    if (dst.len) {
      *dst.at(0) = self.byte;
    }

    return (std::IOResult){dst.len != 0, std::OK};
  }
}

impl std::Writer for Channel {
  std::IOResult write(Self* self, std::Bytes src) {
    if (src.len) {
      self.byte = *src.at(0);
    }

    return (std::IOResult){src.len != 0, std::OK};
  }
}

generic<W: std::Writer>
typedef struct {
  W* out;
} Output;

generic<W: std::Writer>
impl Output<W> {
  std::IOResult send(Self* self, std::Bytes src) {
    return self.out.write(src);
  }
}

generic<C: std::Reader & std::Writer>
int increment(C* ch) {
  uint8_t n;
  auto r = ch.read((std::Buffer){&n, 1});
  if (r.status != std::OK || r.count != 1) {
    return 1;
  }

  ++n;
  auto w = ch.write((std::Bytes){&n, 1});

  return w.status != std::OK || w.count != 1;
}

int main(void) {
  Channel ch = {};
  Output<Channel> destinations[] = {{&ch}};
  uint8_t byte = 41;
  size_t i = 0;
  auto sent = destinations[i++].send((std::Bytes){&byte, 1});
  if (sent.status != std::OK || sent.count != 1 || i != 1) {
    return 1;
  }

  return increment(&ch) || ch.byte != 42;
}
