#include <std/span.h>

void f(std::Bytes b) {
  std::Buffer bad = b; // expected-error {{incompatible type}}
}
