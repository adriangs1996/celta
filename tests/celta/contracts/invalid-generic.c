interface Show {
  int show(const Self* self);
  void hide(Self* self);
}
interface Other {
  int show(const Self* self);
}
impl Show for int {
  int show(const Self* self) { return *self; }
  void hide(Self* self) { *self = 0; }
}

generic<T> typedef struct { T x; } Box;
generic<T> typedef struct { T x; } Bag;
generic<T> typedef struct { T x; } Jar;
generic<T> typedef struct { T x; } Short;
generic<T> typedef struct { T x; } Empty;
generic<T> typedef struct { T x; } Wrong;
generic<T> typedef struct { T x; } Extra;
generic<T> typedef struct { T x; } Bodiless;
generic<T> typedef struct { T show; } Field;
generic<K, V> typedef struct { K key; V value; } Pair;
typedef struct { int n; } Plain;

generic<T: Show>
impl Show for Box<T> {
  int show(const Self* self) { return self->x.show(); }
  void hide(Self* self) { self->x.hide(); }
}
generic<T: Show>
impl Show for Box<T> { // expected-error {{duplicate implementation}}
  int show(const Self* self) { return 0; }
  void hide(Self* self) {}
}
impl Show for Box<int> { // expected-error {{already implements Show for every Box}}
  int show(const Self* self) { return 0; }
  void hide(Self* self) {}
}
impl Show for Box<Plain>; // expected-error {{already implements Show for every Box}}
impl Other for Box<int> { // expected-error {{ambiguous operation on context}}
  int show(const Self* self) { return 0; }
}
generic<T>
impl Other for Box<T>; // expected-error {{ambiguous operation on context}}

impl Show for Bag<int> {
  int show(const Self* self) { return self->x; }
  void hide(Self* self) {}
}
generic<T>
impl Show for Bag<T>; // expected-error {{already implements Show}}

generic<T>
impl Show for Short<T> { // expected-error {{missing operation Show.hide}}
  int show(const Self* self) { return 0; }
}
generic<T>
impl Other for Empty<T> {} // expected-error {{missing operation Other.show}}
generic<T>
impl Show for Wrong<T> {
  long show(const Self* self) { return 0; } // expected-error {{signature mismatch for Show.show}}
}
generic<T>
impl Show for Extra<T> {
  int extra(const Self* self) { return 0; } // expected-error {{operation is not in interface}}
}
generic<T>
impl Show for Bodiless<T> {
  int show(const Self* self); // expected-error {{invalid operation declaration or body}}
}
generic<T>
impl Show for Field<T>; // expected-error {{ambiguous operation on context}}
generic<T, U>
impl Show for Jar<T>; // expected-error {{an implementation takes exactly the parameters of Jar}}
generic<K, V>
impl Show for Pair<V, K>; // expected-error {{repeats the parameters of its type in order}}
generic<T>
impl Show for T; // expected-error {{expected a generic type}}
generic<T>
impl Show for Plain; // expected-error {{expected a generic type}}
generic<T>
impl Missing for Jar<T>; // expected-error {{unknown interface Missing}}
generic<T>
impl std::Sized for Jar<T>; // expected-error {{std::Sized is provided by the compiler}}

generic<T: Show>
impl Show for Jar<T>;
generic<T: Show>
impl Show for Jar<T>;
generic<T>
impl Show for Jar<T>; // expected-error {{does not repeat the interfaces of its declaration}}

generic<T: Show>
impl Jar<T> {
  int show(const Self* self) { return 0; } // expected-error {{ambiguous operation on context}}
}

generic<S: Show>
int print(S* s) { return s->show(); }

int use(Box<Plain>* plain, Box<Box<Plain>>* nested, Box<Box<int>>* good) {
  plain->hide();       // expected-error {{'Plain' does not implement Show required by hide}}
  return print(good) +
         print(plain) +  // expected-error {{does not implement Show required by print}}
         print(nested);  // expected-error {{does not implement Show required by print}}
}
