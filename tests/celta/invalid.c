auto missing = b"x"; // expected-error {{byte literal requires std::Bytes from <std/span.h>}}
#include <std/io.h>

std::Bytes plain = "abc";     // expected-error {{incompatible type}}
std::Buffer mutable = b"abc"; // expected-error {{incompatible type}}
auto mixed = b"x"
             L"y"; // expected-error@-1 {{cannot concatenate}}
auto utf = u8"x"
           b"y"; // expected-error@-1 {{cannot concatenate}}

int check(std::Writer* out) {
  return 1;
}

typedef struct {
  std::IOResult (*write)(std::Bytes);
} Lookalike;

int reject(Lookalike* ctx) {
  return check(ctx); // expected-error {{does not implement std::Writer}}
}

void bad(std::Bytes* bytes) {
  *b"x".data = 1;   // expected-error {{read-only variable}}
  bytes.find(0);    // expected-error {{no member named 'find'}}
  *bytes.at(0) = 2; // expected-error {{read-only variable}}
}

impl std::Writer for Lookalike {
  int write(Self* self, std::Bytes src) { // expected-error {{signature mismatch for std::Writer.write}}
    return 0;
  }
}

generic<W: std::Writer>
typedef struct {
  W* output;
} Sink;

typedef Sink<Lookalike> Invalid; // expected-error {{does not implement std::Writer required by Sink}}
