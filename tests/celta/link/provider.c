#include "api.h"

namespace a_b {
  static int helper(int n) {
    return n + 1;
  }

  int run(int n) {
    return helper(twice(n));
  }
}

namespace a {
  int b_run(int n) {
    return n + 2;
  }
}

namespace a::b {
  int total = 40;
  static int calls;

  int run(int n) {
    return n + 4 + calls++;
  }
}

namespace a_1_b {
  int total = 1;
}

int total = 2;

int celta_ns_3_a_b_run(int n) {
  return n + 3;
}
