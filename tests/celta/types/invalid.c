generic<T>
typedef struct { T value; } Box; // expected-error {{invalid or unsupported field layout}}
struct Opaque;
typedef Box<struct Opaque> Bad;
typedef Box<struct Opaque> Again; // expected-error {{invalid or recursive instance}}
typedef Box<int,int> Arity; // expected-error {{wrong number of generic arguments}}
generic<T>
typedef struct { T data; unsigned tag:1; } Bits; // expected-error {{unsupported field layout}}
typedef Bits<int> Unsupported;
typedef Box<int Unclosed; // expected-error {{expected '>'}}
typedef Box(int) Legacy; // expected-error {{expected '<'}} expected-error {{expected identifier or '('}} expected-error {{expected ')'}}
