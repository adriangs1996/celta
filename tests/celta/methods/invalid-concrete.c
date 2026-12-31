typedef struct {
  int value;
} Counter;

typedef struct Opaque Opaque;

impl Counter {} // expected-error {{expected nonempty interface}}

impl Opaque {
  int get(const Self* self) {
    return self.hidden; // expected-error {{incomplete definition of type 'const struct Opaque'}}
  }
}

impl Counter { // expected-error {{expected Self pointer as first parameter}}
  int bad(const Counter* x) {
    return x.value;
  }
}

impl Counter { // expected-error {{ambiguous operation on context}}
  int dup(const Self* self) {
    return self.value;
  }

  int dup(const Self* self) {
    return self.value;
  }
}

impl Counter { // expected-error {{ambiguous operation on context}}
  int value(const Self* self) {
    return self.value;
  }
}

interface Tag {
  int id(const Self* self);
}

impl Tag for Counter {
  int id(const Self* self) {
    return self.value;
  }
}

impl Counter { // expected-error {{ambiguous operation on context}}
  int id(const Self* self) {
    return self.value;
  }
}

impl Counter {
  int rolled_ok(const Self* self) {
    return self.value;
  }

  int rolled_bad(const Self* self) {
    return self.missing; // expected-error {{no member named 'missing'}}
  }
}

impl Counter {
  int rolled_ok(const Self* self) {
    return self.value;
  }

  int get(const Self* self) {
    return self.value;
  }

  Self copy(const Self* self) {
    return *self;
  }

  void set(Self* self, int value) {
    self.value = value;
  }
}

generic<T>
typedef struct {
  T x;
  int get;
} Shadow;

generic<T>
impl Shadow<T> {
  T get(const Self* self) {
    return self.x;
  }
}

interface Scale {
  int factor(const Self* self);
}

typedef struct {
  int k;
} GoodScale;

impl Scale for GoodScale {
  int factor(const Self* self) {
    return self.k;
  }
}

typedef struct {
  int k;
} NotScale;

generic<T>
typedef struct {
  T v;
} Box;

generic<T>
impl Box<T> {
  T mutate(Self* self, const Scale* a) {
    self.v += a.factor();
    return self.v;
  }
}

generic<T, U>
impl Box<T> {
  U same(const Self* self, U a, U b) {
    (void)self;
    return a + b;
  }
}

generic<T, X>
int forward_bad(Box<T>* b, const X* x) {
  return b.mutate(x); // expected-error {{does not implement Scale required by mutate}}
}

int test(Counter* c, volatile Counter* vc, const Box<int>* cb, Box<int>* b, GoodScale* gs, NotScale* ns) {
  Shadow<int> sh = {1, 2};

  sh.get();        // expected-error {{called object type 'int' is not a function}}
  c.copy().set(3); // expected-error {{method set can change its receiver, but this 'Counter' is a temporary}}
  // clang-format off
  c->copy()->get(); // expected-error {{is not a pointer; did you mean to use '.'?}} expected-error {{no member named 'get'}}
  // clang-format on
  (void)c.get;       // expected-error {{no member named 'get'}}
  (void)(*c).none(); // expected-error {{no member named 'none'}}
  vc.get();          // expected-error {{discards qualifiers of receiver}}
  cb.mutate(gs);     // expected-error {{discards qualifiers of receiver}}
  b.mutate(ns);      // expected-error {{does not implement Scale required by mutate}}
  b.same(1, 2.0);    // expected-error {{cannot deduce generic type for same}}
  forward_bad(b, ns);
  return 0;
}
