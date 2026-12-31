namespace panel {
  typedef enum { RED, BLUE } Color;
}

namespace panel {
  enum { BLUE = 4 }; // expected-error {{redefinition of enumerator 'BLUE'}}
}

int bare(void) {return RED;}                // expected-error {{use of undeclared identifier 'RED'}}
int absent(void) {return panel::GREEN;}     // expected-error {{unknown member panel::GREEN}}
void assign(void) {panel::RED = 1;}         // expected-error {{expression is not assignable}}
