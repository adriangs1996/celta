namespace pool {
  int count = 1;
  int count = 2;      // expected-error {{redefinition of 'count'}}
  constexpr int LIMIT = 6;
  const int fixed = 1;
  int count(void); // expected-error {{redefinition of 'count' as different kind of symbol}}
}

namespace pool {
  extern char* fixed; // expected-error {{redeclaration of 'fixed' with a different type}}
}

int use(void) {
  pool::LIMIT = 1; // expected-error {{cannot assign to variable 'LIMIT'}}
  pool::fixed = 1; // expected-error {{cannot assign to variable 'fixed'}}
  return pool::count() + count; // expected-error {{is not a function}} expected-error {{undeclared identifier 'count'}}
}
