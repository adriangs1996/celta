#include "counter.h"

impl Counter {
  int twice(const Self* self) {
    return self->get() * 3;
  }
}

int main(void) {
  Counter c = {0};
  other::Counter o = {5};
  if (c.add(1)->add(2)->copy().value != 4 || c.twice() != 12 || o.get() != -5) {
    return 1;
  }

  net::Connection* connection = net::open();
  if (!connection) {
    return 2;
  }

  std::Bytes pending = {(const uint8_t*)"hello world", 11};
  if (std::write_all(connection, &pending) != std::OK || pending.len || connection->total() != 14) {
    return 3;
  }

  connection->close();
  return 0;
}
