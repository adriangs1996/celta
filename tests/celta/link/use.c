#include "api.h"
generic<T>
typedef struct {
  T x;
} Box;

generic<T>
impl Box<T> {
  T run(const Self* self) {
    return self->x;
  }
}

extern int total;

namespace a::b {
  // Same name as the private one of the other file.
  static int calls = 100;
}

static int shared(void) {
  a::b::total += 1;
  return a::b::total != 41 || a::b::run(0) != 5 || a::b::calls != 100 || a_1_b::total != 1 || total != 2;
}

int main(void) {
  Box<int> box = {7};

  return box.run() != 7 || a_b::run(0) != 1 || a_b::twice(3) != 6 || a::b_run(0) != 2 || a::b::run(0) != 4 || celta_ns_3_a_b_run(0) != 3 || shared();
}
