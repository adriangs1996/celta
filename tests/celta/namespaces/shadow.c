// Every kind of name repeated in an inner space hides the outer one.
#include <std/memory.h>

int f(char c) {
  return c;
}

namespace a {
  typedef int Id;
  int f(int n);

  static int hid(int n) {
    return n;
  }

  enum {
    RED = 1,
  };

  struct Tag {
    int x;
  };

  generic<T>
  int g(T n) {
    return 1;
  }

  interface I {
    int one(const Self* self);
  }

  namespace a {
    typedef float Id;
    double f(double n);

    static int hid(int n) {
      return n + 1;
    }

    enum {
      RED = 2,
    };

    struct Tag {
      double y;
    };

    generic<T, U>
    int g(T n, U m) {
      return 2;
    }

    interface I {
      int two(const Self* self);
    }

    typedef struct {
      Id id;
      struct Tag tag;
    } S;

    impl I for S {
      int two(const Self* self) {
        return RED;
      }
    }

    impl S {
      int me(const Self* self) {
        return hid(1);
      }
    }
  }

  int f(int n) {
    return n + a::RED;
  }
}

namespace a::a {
  double f(double n) {
    return n / 2;
  }
}

namespace std::extra {
  generic<T: Sized>
  void swap(T* x, T* y) {
    T t = *x;

    *x = *y;
    *y = t;
  }

  int use(Allocator* m) {
    MemoryChunk c = m.alloc(8, 8);
    int ok = c.data != nullptr;

    m.free(&c);
    return ok;
  }
}

int takes(a::a::I* i) {
  return i.two();
}

int main(void) {
  a::a::S s = {1.5f, {2}};
  static_assert(sizeof(a::a::S) == 16 && _Generic((a::Id){}, int: 1) && _Generic((a::a::Id){}, float: 1));
  int x = 1, y = 2;

  std::extra::swap(&x, &y);
  std::Heap heap = {};

  switch (x) {
  case a::a::RED:
    break;
  default:
    return 9;
  }

  return !(f(3) == 3 && a::f(1) == 3 && a::a::f(3.0) == 1.5 && a::g(1) == 1 && a::a::g(1, 2) == 2 && takes(&s) == 2 && s.me() == 2 && std::extra::use(&heap) == 1);
}
