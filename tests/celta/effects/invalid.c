#include <std/io.h>
generic<R: std::Reader>
std::IOResult wrong(R* r, std::Bytes src) {
  return r->read(src); // expected-error {{incompatible type}}
}
typedef struct {int n;} Input;
impl std::Reader for Input {
  std::IOResult read(Self* self, std::Buffer dst) {return (std::IOResult){};}
}
void test(Input* input, std::Bytes src) {
  wrong(input, src);
}
