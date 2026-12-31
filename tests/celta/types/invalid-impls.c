generic<K, V>
typedef struct {
  K k;
  V v;
} Pair;

generic<K, V>
impl Pair<K, V> {
  int wrong_recv(const Pair<K, V>* x) { return 1; } // expected-error {{expected Self pointer as first parameter}}
}

generic<K, V> // expected-error {{invalid generic definition}}
impl Pair<K, V> {
  K get(const Self* self) { return self->k; }
  K get(const Self* self) { return self->k; }
} // expected-error {{extraneous closing brace}}

generic<K, V>
impl Pair<K, V> {} // expected-error {{expected identifier or '('}} expected-error {{extraneous closing brace}}
