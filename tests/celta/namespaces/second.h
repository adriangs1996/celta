#ifndef SECOND_H
#define SECOND_H
#include "first.h"

namespace panel {
  Id lookup(Id id);

  Id lookup(Id id) {
    return id + 1;
  }
}

namespace alt {
  typedef double Id;

  Id lookup(Id id) {
    return id + 0.5;
  }
}
#endif
