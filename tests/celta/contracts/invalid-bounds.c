#include <std/io.h>
typedef struct {int n;} Channel;
impl std::Writer for Channel {
  std::IOResult write(Self* self, std::Bytes src) {return (std::IOResult){src.len,std::OK};}
}
namespace other {
  interface Writer {int value(Self* self);}
}
generic<W: std::Writer>
int forbidden(W* w){return w->n;} // expected-error {{is not an operation of the declared interfaces}}
generic<W: std::Writer & std::Reader>
int both(W* w){return 1;}
generic<T>
int forward(T* c){return both(c);} // expected-error {{does not implement std::Reader required by both (parameter W)}}
generic<T: other::Writer>
int wrong(T* c){return 0;}
generic<W: std::Reader>
typedef struct { W* channel; } Source;
typedef Source<Channel> Rejected; // expected-error {{does not implement std::Reader required by Source (parameter W)}}
generic<T> typedef struct {T* value;} Sink;
generic<T: std::Reader> impl Sink<T> { int use(const Self* self){return 1;} }
int test(Channel* c) {
  Sink<Channel> sink={c};
  sink.use(); // expected-error {{does not implement std::Reader required by use}}
  wrong(c); // expected-error {{does not implement other::Writer}}
  return forward(c);
}
