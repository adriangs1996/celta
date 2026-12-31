#include "counter.h"
#include <stdlib.h>

impl Counter {
  int twice(const Self* self) {
    return self->get() * 2;
  }

  Self* add(Self* self, int delta) {
    self->value += self->twice() ? delta : delta + 1;
    return self;
  }

  Self copy(const Self* self) {
    return *self;
  }

  int get(const Self* self) {
    return self->value;
  }
}

namespace net {
  struct Connection {
    size_t sent;
    int turns;
  };

  Connection* open(void) {
    return calloc(1, sizeof(Connection));
  }

  impl Connection {
    size_t total(const Self* self) {
      return self->sent + (size_t)self->turns;
    }

    void close(Self* self) {
      free(self);
    }
  }

  impl std::Writer for Connection {
    std::IOResult write(Self* self, std::Bytes bytes) {
      size_t count = bytes.len > 4 ? 4 : bytes.len;

      self->sent += count;
      ++self->turns;
      return (std::IOResult){count, std::OK};
    }
  }
}

namespace other {
  impl Counter {
    int get(const Self* self) {
      return -self->value;
    }
  }
}
