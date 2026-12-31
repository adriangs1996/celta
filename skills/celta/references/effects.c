#include <std/io.h>

typedef struct {
  bool full;
  uint8_t byte;
} Slot;

impl std::Writer for Slot {
  std::IOResult write(Self* self, std::Bytes src) {
    if (!src.len) {
      return (std::IOResult){0, std::OK};
    }

    if (self.full) {
      return (std::IOResult){0, std::WOULD_BLOCK};
    }

    self.byte = *src.at(0);
    self.full = true;
    return (std::IOResult){1, std::OK};
  }
}

int main(void) {
  uint8_t data[] = {7, 42};
  std::Bytes pending = {data, sizeof data};
  Slot out = {};
  if (std::write_all(&out, &pending) != std::WOULD_BLOCK || pending.len != 1 || out.byte != 7) {
    return 1;
  }

  out.full = false;
  return std::write_all(&out, &pending) != std::OK || pending.len || out.byte != 42;
}
