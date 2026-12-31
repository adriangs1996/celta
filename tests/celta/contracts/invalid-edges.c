interface Reader {
  int read(const Self* self);
}

interface Writer {
  void write(Self* self, int v);
}

typedef struct {
  int n;
} OnlyWrite;

impl Writer for OnlyWrite {
  void write(Self* self, int v) {
    self.n = v;
  }
}

struct Opaque;

void invalid_access(OnlyWrite** pp, const OnlyWrite* c, volatile OnlyWrite* v) {
  pp.n = 1;    // expected-error {{is not a structure or union}}
  pp.write(1); // expected-error {{is not a structure or union}}
  c.n = 1;     // expected-error {{const-qualified}}
  c.write(1);  // expected-error {{discards qualifiers of receiver}}
  v.write(1);  // expected-error {{discards qualifiers of receiver}}
}

int take_ref(Writer* w) {
  (void)w.write; // expected-error {{is not an operation of the declared interfaces}}
  (void)w.n;     // expected-error {{is not an operation of the declared interfaces}}
  w.read();      // expected-error {{is not an operation of the declared interfaces}}
  return 0;
}

void bad_const(const Writer* w) {
  w.write(1); // expected-error {{discards qualifiers of receiver}}
}

generic<C: Reader & Writer>
int need_both(C* c) {
  return c.read();
}

generic<T>
typedef struct {
  T x;
} Wrap;

generic<T>
T unwrap(const Wrap<T>* w) {
  return w.x;
}

generic<T>
T add2(T a, T b) {
  return a + b;
}

Writer* stored; // expected-error {{unknown type name 'Writer'}}

void send(Writer w) {
  w.write(2);
}

int test(int* ip, struct Opaque* op, OnlyWrite* ow) {
  need_both(ow); // expected-error {{does not implement Reader required by need_both (parameter C)}}
  need_both(ip); // expected-error {{does not implement Reader required by need_both (parameter C)}}
  need_both(op); // expected-error {{does not implement Reader required by need_both (parameter C)}}
  send(*ip); // expected-error {{does not implement Writer required by send}}
  bad_const(ow);
  unwrap(ip); // expected-error {{cannot deduce generic type for unwrap}}
  add2(1);    // expected-error {{cannot deduce generic type for add2}}
  return 0;
}
