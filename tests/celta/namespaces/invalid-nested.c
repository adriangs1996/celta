namespace a {
  int f(void);

  namespace b {
    int g(void);
    typedef int Id;

    interface Value {
      int get(Self* self);
    }

  }

  int h(void) {
    return b::g() + g(); // expected-error {{use of undeclared identifier 'g'}}
  }
}

namespace a::b {
  double g(void); // expected-error {{conflicting types}}
}

namespace a:: { // expected-error {{expected '{'}}
}

namespace c {
  int f(void);
  int own(void) {
    return a::f();
  }

  namespace a {
    int inner(void);
  }

  // The nearest a decides, as in C++.
  int hidden(void) {
    return a::f(); // expected-error {{unknown member a::f}}
  }
}

typedef struct {
  int n;
} Item;

impl a::Value for Item { // expected-error {{unknown interface}}
  int get(Self* self) {
    return self.n;
  }
}

impl a::x::Value for Item; // expected-error {{unknown interface namespace}}

generic<T: a::x::Value> // expected-error {{unknown namespace a::x}} expected-error {{expected identifier or}}
int one(T* item);

b::Id outside; // expected-error {{unknown type name 'b'}} expected-error {{expected}}

int main(void) {
  int first = a::x::g();     // expected-error {{unknown namespace a::x}}
  int second = a::b::none(); // expected-error {{unknown member a::b::none}}
  int third = a::b::Id(0);   // expected-error {{a::b::Id is not a function or variable}}
  int fourth = a::b::1;      // expected-error {{expected identifier}}

  return first + second + third + fourth;
}
