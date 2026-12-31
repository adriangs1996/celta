#include <std/memory.h>

typedef struct {
  int age;
} User;

impl User {
  Self make(int age) { return (Self){age}; }
  int years(const Self* self) { return self->age; }
}
impl User { // expected-error {{expected Self pointer as first parameter}}
  int older(const User* user) { return user->age; }
}
impl User { // expected-error {{ambiguous operation on context}}
  int make(const Self* self) { return self->age; }
}
impl User { // expected-error {{ambiguous operation on context}}
  int age(void) { return 1; }
}
interface Make { // expected-error {{invalid operation declaration or body}}
  Self make(void);
}
interface Copy { // expected-error {{expected Self pointer as first parameter}}
  Self copy(Self other);
}

generic<T>
typedef struct {
  T value;
} Box;
generic<T>
impl Box<T> {
  Self of(T value) { return (Self){value}; }
  T get(const Self* self) { return self->value; }
  bool same(T a, std::Allocator* memory) { return memory != nullptr; }
}
generic<T>
impl Box<T> {
  T peek(const Box<T>* box) { return box->value; } // expected-error {{expected Self pointer as first parameter}}
}
generic<T>
int unknown(T value) {
  return T::make(1); // expected-error {{the functions of generic parameter T are not known here}}
}

int test(User* user) {
  user->make(1);           // expected-error {{make belongs to type 'User', call it as Type::make()}}
  User::years();           // expected-error {{years needs a value of type 'User', call it as value.years()}}
  User::missing();         // expected-error {{unknown member missing of 'User'}}
  User::make();            // expected-error {{too few arguments}}
  User::1;                 // expected-error {{expected identifier}}
  Box<int>::get();         // expected-error {{get needs a value of type}}
  Box::of(1);              // expected-error {{Box needs its generic arguments before ::}}
  Box<int, int>::of(1);    // expected-error {{wrong number of generic arguments}}
  auto same = Box<int>::same; // expected-error {{has no address}}
  Box<int>::same(1, user); // expected-error {{does not implement std::Allocator}}
  return 0;
}
