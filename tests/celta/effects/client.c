#include <std/io.h>
#include <std/memory.h>

typedef struct {
  int reads;
} Input;

impl std::Reader for Input {
  std::IOResult read(Self* self, std::Buffer dst) {
    ++self->reads;
    *dst.at(0) = 1;
    *dst.at(1) = 2;
    return (std::IOResult){2, std::OK};
  }
}

typedef struct {
  int value;
  int calls;
} Partial;

impl std::Writer for Partial {
  std::IOResult write(Self* self, std::Bytes src) {
    if (++self->calls == 2) {
      return (std::IOResult){0, std::WOULD_BLOCK};
    }

    self->value = self->value * 10 + *src.at(0);
    return (std::IOResult){1, std::OK};
  }
}

typedef struct {
  int value;
} Whole;

impl std::Writer for Whole {
  std::IOResult write(Self* self, std::Bytes src) {
    self->value = *src.at(0) * 10 + *src.at(1);
    return (std::IOResult){2, std::OK};
  }
}

generic<M: std::Allocator, R: std::Reader, W: std::Writer>
int copy(M* mem, R* input, W* output) {
  std::MemoryChunk c = mem->alloc(2, 1);
  if (!c.data) {
    return 1;
  }

  std::Buffer dst = {c.data, 2};
  auto read = input->read(dst);
  int result = 0;

  if (read.status != std::OK || read.count != 2 ||
      mem->resize(&c, SIZE_MAX) || c.data != dst.data || c.size != 2 ||
      *dst.at(0) != 1 || *dst.at(1) != 2) {
    result = 2;
  } else {
    std::Bytes pending = {dst.data, read.count};
    std::Status status = std::write_all(output, &pending);
    if (status == std::WOULD_BLOCK) {
      status = std::write_all(output, &pending);
    }

    if (status != std::OK || pending.len) {
      result = 3;
    }
  }

  mem->free(&c);
  if (c.data || c.size || c.alignment) {
    return 4;
  }

  return result;
}

int main(void) {
  unsigned char data[16];
  std::Heap heap = {};
  std::Arena arena = {};

  arena.init(data, sizeof(data));
  Input in = {};
  Whole first = {};
  Partial second = {};

  if (arena.alloc(20, 1).data) {
    return 1;
  }

  if (copy(&heap, &in, &first) || copy(&arena, &in, &second)) {
    return 2;
  }

  return in.reads != 2 || first.value != 12 || second.value != 12 || second.calls != 3;
}
