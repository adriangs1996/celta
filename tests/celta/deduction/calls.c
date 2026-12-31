#include <std/span.h>
generic<T>
T identity(T x) {
  return x;
}

generic<T>
T forward(T x) {
  return identity(x);
}

generic<T>
T first(const std::Span<T>* x) {
  return *x.at(0);
}

generic<T>
T corner(const std::Span<std::Span<T>>* rows, T fallback) {
  return rows.len && rows.data[0].len ? rows.data[0].data[0] : fallback;
}

generic<T>
T apply(T (*fn)(T), const T (*row)[2]) {
  return fn((*row)[1]);
}

generic<T>
T sum(const T values[], int count) {
  typedef T Element;
  Element value = values[0], rest = 0;

#pragma clang loop unroll_count(sizeof(T))
  for (int i = 1; i < count; ++i) {
    Element value = values[i];

    rest += value;
  }

  return value + rest;
}

static int twice(int x) {
  return 2 * x;
}

generic<T>
T same(T a, T b) {
  return a + b;
}

generic<T>
T descend(T n) {
  if (n == 0) {
    return 7;
  }

  return descend(n - 1);
}

int main(void) {
  int a[2] = {1, 2};
  const int* ptr = a;
  static_assert(_Generic(identity(ptr), const int*: 1));

  if (*identity(ptr) != 1 || *identity(a) != 1 || descend(3) != 7) {
    return 2;
  }

  typedef int Id;
  const Id alias = 3;
  if (identity(alias) != 3) {
    return 3;
  }

  int n = 42;
  std::Span<int> s = {&n, 1};
  typedef std::Span<Id> Row;
  std::Span<Row> rows = {&s, 1};

  if (corner(&rows, alias) != 42 || apply(twice, &a) != 4) {
    return 4;
  }

  const double fractions[] = {0.5, 1.25, 2.0};
  if (sum(a, 2) != 3 || sum(fractions, 3) != 3.75) {
    return 5;
  }

  return forward(1) != 1 || identity(2) != 2 || first(&s) != 42 || same(2, 3) != 5;
}
