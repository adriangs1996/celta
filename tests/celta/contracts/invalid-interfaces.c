interface Empty {} // expected-error {{expected nonempty interface}}

interface Value {
  int get(const Self* self);
}
interface Value { // expected-error {{duplicate interface}}
  int get(const Self* self);
}

interface DupOp { // expected-error {{duplicate interface operation}}
  int get(const Self* self);
  int get(const Self* self);
}

interface HasBody { // expected-error {{invalid operation declaration or body}}
  int get(const Self* self) { return 0; }
}

interface ZeroParam { // expected-error {{invalid operation declaration or body}}
  int get(void);
}

interface BadRecv { // expected-error {{expected Self pointer as first parameter}}
  int get(int x);
}

interface ValRecv { // expected-error {{expected Self pointer as first parameter}}
  int get(Self self);
}

interface FieldDecl { // expected-error {{expected one operation}}
  int x;
}

typedef struct {
  int v;
} Box;

impl MissingIface for Box { // expected-error {{unknown interface}}
  int get(const Self* self) { return self->v; }
}

impl badns::Value for Box { // expected-error {{unknown interface namespace}}
  int get(const Self* self) { return self->v; }
}

impl Value for int[2] { // expected-error {{expected unqualified context type}}
  int get(const Self* self) { return *self; }
}

impl Value for const Box { // expected-error {{expected unqualified context type}}
  int get(const Self* self) { return self->v; }
}

impl Value for Box { // expected-error {{invalid operation declaration or body}}
  int get(const Self* self);
}

interface TwoOps {
  int first(const Self* self);
  int second(const Self* self);
}

impl TwoOps for Box { // expected-error {{missing operation TwoOps.second}}
  int first(const Self* self) { return self->v; }
}

impl TwoOps for Box { // expected-error {{ambiguous operation on context}}
  int first(const Self* self) { return self->v; }
  int first(const Self* self) { return self->v; }
}

interface Clash {
  int get(const Self* self);
}

impl Value for Box {
  int get(const Self* self) { return self->v; }
}

impl Clash for Box { // expected-error {{ambiguous operation on context}}
  int get(const Self* self) { return self->v; }
}
