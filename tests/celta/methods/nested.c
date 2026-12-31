generic<T>
typedef struct {
  T x;
  int (*call)(int);
} Box;

generic<T>
impl Box<T> {
  T set(Self* self, T v) {
    self.x = v;
    return v;
  }

  T get(const Self* self) {
    return self.x;
  }

  int call(Self* self, int n) {
    return n + 1;
  }
}

static int twice(int n) {
  return n * 2;
}

generic<T>
int sum(T box) {
  return box.x + box.get();
}

int main(void) {
  Box<int> a[] = {{1, twice}, {3, twice}};
  Box<int>* p = a;
  int i = 1, j = 0;
  if ((p++).set(a[i++].get()) != 3 || p != a + 1 || i != 2) {
    return 1;
  }

  if (a[j++].call(4) != 8 || j != 1) {
    return 2;
  }

  const Box<int>* first = a;

  if (first.get() != 3 || sum(first) != 6 || sum(*first) != 6) {
    return 3;
  }

  p = a;
  (p++).x = 5;
  if (p != a + 1 || (p--).set(7) != 7 || p != a || p.call(4) != 8) {
    return 4;
  }

  union {
    Box<int>* box;
    int number;
  } link = {p}, *ptr = &link;

  Box<int>** indirect = &ptr.box;
  _Atomic(Box<int>*) atomic = p;

  return ptr.box.x != 5 || (*indirect).get() != 5 || (p + 1).x != 7 || a.x != 5 || atomic.x != 5;
}
