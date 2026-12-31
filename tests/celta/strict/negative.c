int no_prototype(int x) {
  return x;
}

generic<T>
T access_element(T* p) {
  return p[2];
}

generic<T>
T* escape(T x) {
  return &x;
}

int main(void) {
  int a[3] = {};

  return access_element(a) + *escape(1);
}
