#pragma once
#include <std/io.h>

typedef struct {
  int value;
} Counter;

impl Counter {
  int get(const Self* self);
  Self* add(Self* self, int delta);
  Self copy(const Self* self);
}

namespace net {
  typedef struct Connection Connection;

  Connection* open(void);

  impl Connection {
    size_t total(const Self* self);
    void close(Self* self);
  }

  impl std::Writer for Connection;
}

namespace other {
  typedef struct {
    int value;
  } Counter;

  impl Counter {
    int get(const Self* self);
  }
}
