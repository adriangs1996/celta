#include <stddef.h>

namespace std {}

interface Value {
  int get(const Self* self);
}
interface Other {
  int other(const Self* self);
}
typedef struct Hidden Hidden;
impl Value for Hidden;

generic<T>
typedef struct {
  T* data;
} List;

generic<T: std::Sized>
int one(const T* a); // expected-note {{declared here}}
generic<T: std::Sized>
int one(const T* a); // expected-note {{previous declaration}}
generic<T>
int one(const T* a) { return 1; } // expected-note {{previous definition}} expected-error {{one does not repeat the interfaces of its declaration}}
generic<T: std::Sized>
int one(T* a) { return 1; } // expected-error {{conflicting types for 'one'}}
generic<T: std::Sized>
int one(const T* a) { return 1; } // expected-error {{redefinition of 'one'}}

generic<T>
impl List<T> {
  T at(const Self* self, size_t i); // expected-note {{declared here}}
  int two(const Self* self);
}
generic<T>
impl List<T> {
  T at(const Self* self, int i) { return self->data[i]; } // expected-error {{List.at does not match its declaration}}
}
generic<T>
impl List<T> {
  int two(const Self* self) { return 1; } // expected-note {{declared here}}
}
generic<T>
impl List<T> {
  int two(const Self* self) { return 2; } // expected-error {{second body for List.two}}
}

generic<T>
static int hidden(T* a); // expected-error {{a generic prototype is public}}
generic<T>
int variadic(T* a, ...); // expected-error {{a generic prototype is public}}
generic<T>
int callback(T* a, bool (*equal)(T, T)); // expected-error {{function type takes a generic parameter by value}}

generic<T>
int rules(T* a, T b, int n);
generic<T>
int rules(T* a, T b, int n) {
  static int calls;               // expected-error {{static variable in a separate generic body}}
  static_assert(sizeof(T) > 0);   // expected-error {{constant depends on a generic parameter}}
  char bytes[sizeof(T)];          // expected-error {{array size depends on a generic parameter}}
  bool (*equal)(T, T) = nullptr;  // expected-error {{function type takes a generic parameter by value}}
  _Atomic(T) shared;              // expected-error {{_Atomic needs a type that the body knows}}
  T start = {1};                  // expected-error {{can only start as {} or as a copy}}
  constexpr size_t size = sizeof(T); // expected-error {{constant depends on a generic parameter}}
  switch (n) {
  case sizeof(T):                 // expected-error {{constant depends on a generic parameter}}
    return 1;
  }
  return _Generic(b, int: 1, default: 2); // expected-error {{_Generic depends on a generic parameter}}
}

generic<T>
int counted(T* a) {
  enum { Size = sizeof(T) }; // expected-error {{enum inside a generic body}}
  return Size;
}

int print(const char* format, ...);
generic<T>
int values(T* a, T b);
generic<T>
int values(T* a, T b) {
  T copy = b;
  T zero = {};
  *a = copy;
  a[1] = zero;
  if (a == &copy) { return (int)sizeof(T); }
  print("%d", b); // expected-error {{cannot pass a generic parameter by value here}}
  return 0;
}
generic<T>
int add(T a, T b);
generic<T>
int add(T a, T b) { return a + b; } // expected-error {{invalid operands to binary expression}}
generic<T>
int field(const List<T>* a);
generic<T>
int field(const List<T>* a) { return a->data->x; } // expected-error {{no member named 'x'}}
generic<T: Value>
int calls(const T* a);
generic<T: Value>
int calls(const T* a) { return a->get() + a->other(); } // expected-error {{other is not an operation of the declared interfaces}}

// Un genérico local que recibe T sigue las mismas reglas.
generic<T>
static size_t local(const T* a) {
  static size_t count;            // expected-error {{static variable in a separate generic body}}
  return ++count;
}
generic<T>
size_t outer(const T* a);
generic<T>
size_t outer(const T* a) { return local(a); }

// La firma decide si T puede ser opaco. El cuerpo no exige más.
generic<T: Value>
int opaque(const T* a);
generic<T: Value>
int opaque(const T* a) { return a->get() + (int)sizeof(T); } // expected-error {{invalid application of 'sizeof' to an incomplete type}}
generic<T: Value>
int needs(const T* a);
generic<T: Value>
int needs(const T* a) { return one(a); } // expected-error {{one needs a complete type for T, got}}
generic<T>
int unbound(const T* a);
generic<T>
int unbound(const T* a) { return opaque(a); } // expected-error {{does not implement Value required by opaque}}

impl std::Sized for int {} // expected-error {{std::Sized is provided by the compiler}}
namespace std {
  interface Sized { int size(const Self* self); } // expected-error {{std::Sized is provided by the compiler}}
}

impl Value for int {
  int get(const Self* self) { return *self; }
}
impl Value for List<int> {
  int get(const Self* self) { return *self->data; }
}
int use(const Hidden* hidden, const List<Hidden>* list, _Atomic int* shared, const int* n, List<int>* ints) {
  one(shared);         // expected-error {{one needs a complete type for T, got '_Atomic(int)'}}
  one(hidden);         // expected-error {{needs a complete type for T}}
  list->two();         // expected-error {{List.two needs a complete type for T}}
  return opaque(hidden) + opaque(n) + opaque(ints) + ints->two();
}

int reordered(Value a, Other b); // expected-note {{previous declaration}}
generic<T: Other>
int reordered(Value a, T b) { return b.other(); } // expected-error {{conflicting types for 'reordered'}}
