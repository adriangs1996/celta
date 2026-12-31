#include "ns_api.h"

namespace local {
  int size(int n) {
    return n + 1;
  }
}

namespace remote {
  int size(int n) {
    return n + 2;
  }
}
