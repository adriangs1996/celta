generic<T,T> int repeat(T value) {return 1;} // expected-error {{duplicate or reserved generic parameter}}
int x = ; // expected-error {{expected expression}}
namespace incomplete { // expected-error {{expected '}'}}
