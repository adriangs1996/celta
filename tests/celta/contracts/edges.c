interface Readable {
  int read(const Self* self);
}

interface Writable {
  void write(Self* self, int v);
}

interface Linkable {
  Self* touch(Self* self, const Self* other, const Self** out);
}

generic<T>
typedef struct {
  T item;
} Box;

impl Readable for Box<int> {
  int read(const Self* self) {
    return self.item;
  }
}

namespace io {
  interface Meter {
    int count(const Self* self);
  }

  typedef struct {
    int n;
  } Gauge;

  generic<T>
  T bounce(T v) {
    return v;
  }
}

namespace io {
  generic<T>
  T twice_bounce(T v) {
    return bounce(v);
  }
}

impl io::Meter for io::Gauge {
  int count(const Self* self) {
    return self.n;
  }
}

typedef struct {
  int n;
} Node;

impl Readable for Node {
  int read(const Self* self) {
    return self.n;
  }
}

typedef Node* NodePtr;

impl Readable for NodePtr {
  int read(const Self* self) {
    return -(*self).n;
  }
}

impl io::Meter for NodePtr {
  int count(const Self* self) {
    return (*self).n;
  }
}

generic<T>
int count_of(T* p) {
  return p.count();
}

impl Writable for Node {
  void write(Self* self, int v) {
    self.n = v;
  }
}

impl Linkable for Node {
  Self* touch(Self* self, const Self* other, const Self** out) {
    self.n += other.n;
    *out = other;
    return self;
  }
}

generic<T: Readable & Writable>
int bump_both(T* x) {
  int cur = x.read();

  x.write(cur + 1);
  return x.read();
}

generic<T: Readable & Writable>
int forward_both(T* x) {
  return bump_both(x);
}

generic<T>
T step(T n) {
  return n == 0 ? 0 : step(n - 1) + 1;
}

generic<T>
T nested_call(T n) {
  return io::twice_bounce(step(n));
}

generic<T>
T apply_fn(T (*fn)(T), T x) {
  return fn(x);
}

static int inc(int x) {
  return x + 1;
}

int main(void) {
  Box<int> b = {9};
  if (b.read() != 9) {
    return 1;
  }

  io::Gauge g = {5};
  if (g.count() != 5 || io::twice_bounce(11) != 11) {
    return 2;
  }

  Node a = {2}, c = {4};
  const Node* out = nullptr;
  if (a.touch(&c, &out) != &a || out != &c || a.read() != 6) {
    return 3;
  }

  NodePtr ptr = &a;
  if (forward_both(ptr) != 7 || ptr.read() != 7 || (&ptr).read() != -7) {
    return 4;
  }

  if (ptr.count() != 7 || count_of(ptr) != 7) {
    return 6;
  }

  if (nested_call(4) != 4 || (io::bounce)(8) != 8 || apply_fn(inc, 6) != 7) {
    return 5;
  }

  return 0;
}
