namespace left {
  generic<T>
  typedef struct {
    T value;
  } Box;
}

namespace right {
  generic<T>
  typedef struct {
    T value;
  } Box;
}

generic<T>
T unbox(left::Box<T> box) {
  return box.value;
}

generic<T>
T same(T a, T b) {
  return a;
}

generic<T>
T broken(T a) {
  return a.missing; // expected-error {{is not a structure or union}}
}

generic<T>
T make(int n) {
  return (T)n;
}

generic<T>
int as_int(T x) {
  typedef T Element;
  typedef int Element; // expected-error {{typedef redefinition with different types}}

  return (Element)x;
}

int adjust(int x);
extern int limit;

generic<T>
T adjusted(T x) {
  extern T adjust(T); // expected-error {{conflicting types for 'adjust'}}
  extern T limit;     // expected-error {{redeclaration of 'limit' with a different type}}

  return adjust(x) + limit;
}

int main(void) {
  struct {
    unsigned flag : 1;
  } bits = {};

  auto bit = bits.flag; // expected-error {{cannot pass bit-field}}
  auto list = {1};      // expected-error {{cannot use 'auto' with initializer list in C}}
  right::Box<int> box = {1};

  as_int(1);
  as_int(1.0);
  adjusted(1);
  adjusted(1.0); // expected-note {{in instantiation of Celta function 'adjusted'}}
  unbox(box);    // expected-error {{cannot deduce generic type for unbox}}
  same(1, 2.0);  // expected-error {{cannot deduce generic type for same}}
  broken(1);     // expected-note {{in instantiation of Celta function}}
  make(0);       // expected-error {{cannot deduce generic type for make}}
}
