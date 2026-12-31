generic<Self> // expected-error {{duplicate or reserved generic parameter Self}}
int reserved_self(int x) { return x; }

generic<T> // expected-error {{invalid generic definition}}
int no_params(void) { return 1; }

generic<T> // expected-error {{invalid generic definition}}
int first_var, second_var;

generic<T: nope::I> // expected-error {{unknown namespace nope}} expected-error {{expected identifier or '('}}
int bad_ns(T* x) { return 0; }

generic<T: MissingIface> // expected-error {{unknown interface MissingIface}} expected-error {{expected identifier or '('}}
int bad_iface(T* x) { return 0; }

generic<> // expected-error {{invalid generic definition}} expected-error {{expected identifier or '('}}
int empty_params(int x) { return x; }
