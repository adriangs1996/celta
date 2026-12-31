#if defined(__cplusplus) || __STDC_VERSION__ != 202311L
#error expected C23
#endif

generic<T>
T identity(T value) {
  return value;
}

int main(void) {
  auto a = identity(42);
  auto b = identity(3.14);
  typedef int Count;
  const Count repeated = a;
  auto c = identity(repeated);
  static_assert(_Generic(a, int: 1, default: 0));
  static_assert(_Generic(b, double: 1, default: 0));

  return a != 42 || b != 3.14 || c != a;
}
