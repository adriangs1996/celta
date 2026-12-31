generic<T> typedef struct {T x;} Box;
generic<T> impl Box<T>{T set(Self* self,T v){self->x=v;return v;}}
Box<int> make(void);
int wrong(const Box<int>* b) {
  b->set(2); // expected-error {{discards qualifiers of receiver}}
  make().set(3); // expected-error {{is a temporary}}
  return b->absent(); // expected-error {{no member named}}
}
