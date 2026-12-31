namespace outer {
  struct Raw {
    int x;
  };
  enum Kind {
    K_ONE
  };
  int ok(void) { return 1; }
}

int test_bad_expr(void) {
  int a = outer::123;      // expected-error {{expected identifier}}
  int (*b)(void) = outer::ok::more; // expected-error {{unknown namespace outer::ok}}
  int c = outer::Raw;      // expected-error {{unknown member outer::Raw}}
  int d = outer::Kind;     // expected-error {{unknown member outer::Kind}}
  return a + (b != 0) + c + d;
}

struct Incomplete;
void test_incomplete_init(void) {
  struct Incomplete arr[1] = {{}}; // expected-error {{array has incomplete element type}}
  (void)arr;
}
