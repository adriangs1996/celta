#include "parser.h"

// expected-error@+1 {{an interface result requires a function body}}
typedef typeof(cli::create({}, {})) Hidden;

typedef struct {
  int value;
} Other;

impl cli::IParser for Other {
  int remaining(const Self* self) {
    return self.value;
  }

  void next(Self* self) {
    self.value--;
  }
}

cli::IParser bad(void) {
  return 42; // expected-error {{does not implement cli::IParser}}
}

cli::IParser mixed(bool first) {
  if (first) {
    return (Other){};
  }

  return cli::create({}, {}); // expected-error {{inconsistent concrete return types}}
}

int hidden(void) {
  auto p = cli::create({}, {});

  return p.count; // expected-error {{no member named 'count'}}
}

namespace cli {
  IParser* pointer(void); // expected-error {{unknown type name}}
}
