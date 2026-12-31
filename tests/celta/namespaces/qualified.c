#include "second.h"
#include <std/io.h>

namespace panel {
  interface Writer {
    int put(Self* self, int n);
  }

  generic<T>
  typedef struct {
    T value;
  } Box;
}

typedef struct {
  int n;
} Channel;

impl panel::Writer for Channel {
  int put(Self* self, int n) {
    return self->n + n;
  }
}

generic<T: panel::Writer>
int send(T* channel, panel::Id n) {
  return channel->put(panel::lookup(n));
}

int main(void) {
  panel::Box<panel::Id> box = {(panel::Id)1.5};
  std::IOResult r = (std::IOResult){1, std::OK};
  Channel c = {2};

  return r.count != 1 || send(&c, box.value) != 4;
}
