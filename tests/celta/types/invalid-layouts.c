generic<T>
typedef struct {
  T value; // expected-error 3 {{invalid or unsupported field layout}}
} Box;

typedef Box<void> VoidBox;
typedef Box<int(int)> FnBox;

generic<T>
typedef union { // expected-error {{invalid or unsupported field layout}}
  T a;
  int b;
} Choice;
typedef Choice<int> BadUnion;

generic<T>
typedef struct __attribute__((packed)) { // expected-error {{invalid or unsupported field layout}}
  T a;
} Packed;
typedef Packed<int> BadPacked;

generic<T>
typedef struct {
  alignas(4) T a; // expected-error {{requested alignment is less than minimum alignment of 8 for type}}
} Aligned;
typedef Aligned<int> GoodAligned;
typedef Aligned<double> BadAligned;

generic<T>
typedef struct {
  T a __attribute__((packed)); // expected-error {{invalid or unsupported field layout}}
} PackedField;
typedef PackedField<int> BadPackedField;

generic<T>
typedef struct {
  struct { // expected-error {{invalid or unsupported field layout}}
    int a;
  };
  T tail;
} Anon;
typedef Anon<int> BadAnon;

generic<T>
typedef struct {
  struct {
    T a; // expected-error {{dependent field in nested or local record is not supported}}
  };
} AnonDep;

generic<T>
typedef struct {
  struct {
    T a; // expected-error {{dependent field in nested or local record is not supported}}
  } inner;
} NestedDep;

generic<T>
typedef struct {
  struct {
    T a; // expected-error {{dependent field in nested or local record is not supported}}
  } arr[2];
} NestedArr;

generic<T>
typedef struct {
  struct {
    struct {
      T a; // expected-error {{dependent field in nested or local record is not supported}}
    } b;
  } c;
} DeepDep;

generic<T>
int local_rec(T x) {
  struct Local {
    T a; // expected-error {{dependent field in nested or local record is not supported}}
  } arr[2];
  (void)x;
  (void)arr;
  return 0;
}

generic<T>
typedef struct {
  int n;
  T items[]; // expected-error {{invalid or unsupported field layout}}
} Flex;
typedef Flex<int> BadFlex;

generic<T> // expected-error {{invalid generic definition}}
typedef int Alias;

generic<T> // expected-error {{invalid generic definition}}
typedef struct Fwd Fwd;

void vla_case(int n) {
  typedef int Row[n];
  Box<Row> bad;
  (void)bad;
}
