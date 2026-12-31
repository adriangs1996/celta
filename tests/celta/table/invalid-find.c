typedef struct {
  int x;
} Other;

typedef struct {
  int (*find)(int, int);
} Binary;

generic<T>
int call(T* p) {
  return p.find(0); // expected-error {{no member named 'find'}} expected-error {{too few arguments}}
}

int test(Other* p) {
  return call(p); // expected-note {{in instantiation of Celta function}}
}

int test_binary(Binary* p) {
  return call(p); // expected-note {{in instantiation of Celta function}}
}
