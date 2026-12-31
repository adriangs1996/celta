#include <stdio.h>
#include <stdlib.h>

typedef struct {
  int value;
} Counter;

impl Counter {
  int quad(const Self* self) {
    return self->twice() * 2;
  }

  int get(const Self* self) {
    return self->value;
  }

  int twice(const Self* self) {
    return self->get() * 2;
  }

  int countdown(const Self* self, int n) {
    return n <= 0 ? self->get() : self->countdown(n - 1) + 1;
  }

  Self* add(Self* self, int delta) {
    self->value += delta;
    return self;
  }

  Self snapshot(const Self* self) {
    return *self;
  }

  const int* ref(const Self* self) {
    return &self->value;
  }

  int remove(Self* self) {
    int prev = self->value;

    self->value = 0;
    return prev;
  }
}

namespace store {
  typedef struct {
    int n;
  } Cell;

  impl Cell {
    int read(const Self* self) {
      return self->n;
    }

    Self* bump(Self* self) {
      ++self->n;
      return self;
    }
  }
}

interface Scale {
  int factor(const Self* self);
  int doubled(const Self* self);
}

typedef struct {
  int k;
} Multiplier;

impl Scale for Multiplier {
  int doubled(const Self* self) {
    return self->factor() * 2;
  }

  int factor(const Self* self) {
    return self->k;
  }
}

generic<T>
typedef struct {
  T base;
} Accum;

generic<T, S: Scale>
impl Accum<T> {
  T scaled(const Self* self, const S* s) {
    return self->base * (T)s->factor();
  }

  T apply(Self* self, const S* s, T extra) {
    self->base = self->scaled(s) + extra;
    return self->base;
  }
}

generic<T, S: Scale>
T run_deduced(Accum<T>* acc, const S* s, T extra) {
  return acc->apply(s, extra);
}

generic<T>
impl Accum<T> {
  Self copy(const Self* self) {
    return *self;
  }

  T get(const Self* self) {
    return self->base;
  }
}

generic<T, S: Scale>
T from_copy(const Accum<T>* acc, const S* s) {
  return acc->copy().scaled(s) + acc->copy().copy().get();
}

impl Scale for int {
  int factor(const Self* self) {
    return *self;
  }

  int doubled(const Self* self) {
    return *self * 2;
  }
}

static Counter counted(int* calls) {
  return (Counter){++*calls};
}

// El receptor temporal se evalúa una vez y vive hasta el final del bloque.
static int temporaries(void) {
  Counter c = {12};
  Counter* p = &c;
  int calls = 0;
  const int* first = counted(&calls).ref();
  const int* second = counted(&calls).ref();

  if (*first != 1 || *second != 2 || calls != 2) {
    return 1;
  }

  if (c.snapshot().get() != 12 || p->snapshot().snapshot().twice() != 24) {
    return 2;
  }

  Multiplier m = {3};
  Accum<int> a = {4};
  if (from_copy(&a, &m) != 16 || (calls + 1).doubled() != 6) {
    return 3;
  }

  int total = 0;

  for (int i = 0; i < 3; ++i) {
    total += *(Counter){i}.snapshot().ref();
  }

  return total == 3 ? 0 : 4;
}

typedef struct {
  Counter inner;
  int marks[2];
} Outer;

impl Outer {
  long total(const Self* self) {
    return (long)(self->inner).value + (long)(self->marks)[1] + (long)(self->inner).twice();
  }
}

generic<S: Scale>
long widened(const S* s) {
  return (long)(s)->factor() + (long)(*s).doubled();
}

generic<T>
T same(T value) {
  return value;
}

// Tras una conversión, el receptor puede ir entre paréntesis.
static int casts(void) {
  Counter c = {3};
  Counter* p = &c;
  Outer o = {{5}, {0, 7}};
  Multiplier m = {4};

  (void)(c).add(1);
  (void)(p)->add(1);
  if ((long)(c).get() != 5 || (char)(int)(p)->twice() != 10 || (long)((void)0, c).get() != 5) {
    return 1;
  }

  if ((int)(o.inner).get() != 5 || o.total() != 22 || widened(&m) != 12) {
    return 2;
  }

  return (long)(same)(3) == 3 ? 0 : 3;
}

int main(void) {
  if (temporaries()) {
    return 5;
  }

  if (casts()) {
    return 6;
  }

  Counter c = {3};
  if (c.add(4)->add(5)->get() != 12 || c.twice() != 24 || c.quad() != 48 || c.countdown(3) != 15) {
    return 1;
  }

  Counter snap = c.snapshot();
  if (snap.get() != 12 || c.remove() != 12 || c.get() != 0) {
    return 2;
  }

  store::Cell cell = {7};
  if (cell.bump()->bump()->read() != 9) {
    return 3;
  }

  Multiplier m = {3};
  Accum<int> a = {4};
  if (m.doubled() != 6 || a.scaled(&m) != 12 || run_deduced(&a, &m, 5) != 17 || a.base != 17) {
    return 4;
  }

  return 0;
}
