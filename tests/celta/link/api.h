#ifndef LINK_API_H
#define LINK_API_H

namespace a_b {
  static inline int twice(int n) {
    return n * 2;
  }

  int run(int n);
}

namespace a {
  int b_run(int n);
}

namespace a::b {
  extern int total;
  int run(int n);
}

namespace a_1_b {
  extern int total;
}

int celta_ns_3_a_b_run(int n);
#endif
