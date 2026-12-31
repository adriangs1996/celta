generic<K, V>
typedef struct {
  K k;
  V v;
} Pair;

generic<T>
impl Unknown<T> { // expected-error {{expected a generic type}}
  int m(Self* self) { return 0; }
}

generic<T> // expected-error {{invalid generic definition}}
impl Pair<T> { // expected-error {{expected identifier or '('}}
  int m(Self* self) { return 0; }
}

generic<K, V> // expected-error {{invalid generic definition}}
impl Pair<V, K> { // expected-error {{a type specifier is required}} expected-error {{expected ';'}}
  int m(Self* self) { return 0; }
}
