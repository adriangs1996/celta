#include "second.h"

namespace panel {
  double lookup(double n); // expected-error {{conflicting types}}
}

namespace alt {
  Id lookup(Id id) { // expected-error {{redefinition}}
    return id;
  }

  typedef float Id; // expected-error {{typedef redefinition with different types}}
}

Id missing; // expected-error {{unknown type name}}
