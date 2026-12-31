#include <std/io.h>

namespace panel {
  typedef struct {
    std::Buffer space;
  } Output;

  std::IOResult send(std::Writer* writer, std::Bytes message) {
    return writer.write(message);
  }
}

impl std::Writer for panel::Output {
  std::IOResult write(Self* self, std::Bytes src) {
    if (!src.len) {
      return (std::IOResult){0, std::OK};
    }

    uint8_t* dst = self.space.at(0);
    if (!dst) {
      return (std::IOResult){0, std::WOULD_BLOCK};
    }

    auto status = self.space.slice(1, self.space.len - 1, &self.space);
    if (status != std::OK) {
      return (std::IOResult){0, status};
    }

    *dst = *src.at(0);
    return (std::IOResult){1, std::OK};
  }
}

int main(void) {
  uint8_t slot;
  panel::Output out = {{&slot, 1}};
  std::Bytes pending = b"\x07\x2a";
  auto sent = panel::send(&out, pending);
  if (sent.status != std::OK || sent.count != 1 || slot != 7) {
    return 1;
  }

  if (pending.slice(sent.count, pending.len - sent.count, &pending) != std::OK) {
    return 2;
  }

  sent = panel::send(&out, pending);
  return sent.status != std::WOULD_BLOCK || sent.count || *pending.at(0) != 42;
}
