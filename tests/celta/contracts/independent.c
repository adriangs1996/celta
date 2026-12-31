interface Value {
  int value(const Self* self);
}

typedef struct {
  int x;
} A;

typedef struct {
  int y;
} B;

impl Value for A {
  int value(const Self* self) {
    return self.x;
  }
}

impl Value for B {
  int value(const Self* self) {
    return self.y;
  }
}

int sum(const Value* l, const Value* r) {
  return l.value() + r.value();
}

interface Increment {
  int increment(Self* self);
}

impl Increment for A {
  int increment(Self* self) {
    return ++self.x;
  }
}

int next(Increment counter) {
  return counter.increment();
}

int advance(Increment* counter) {
  return counter.increment();
}

impl A {
  int add(const Self* self, const Value other);
}

impl A {
  int add(const Self* self, const Value other) {
    return self.x + other.value();
  }
}

int main(void) {
  A a = {3};
  B b = {4};

  if (next(a) != 4 || a.x != 3 || a.add(b) != 7) {
    return 1;
  }

  if (advance(&a) != 4 || a.x != 4) {
    return 2;
  }

  return sum(&a, &b) != 8 || sum(&b, &a) != 8;
}
