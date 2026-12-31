namespace a {
  generic<T>
  typedef struct {
    T value;
  } Box;

  generic<T>
  impl Box<T> {
    T get(Self* self) {
      return self.value;
    }
  }
}

namespace b {
  generic<T>
  typedef struct {
    T value;
  } Box;

  generic<T>
  impl Box<T> {
    T get(Self* self) {
      return self.value + 1;
    }
  }
}

int main(void) {
  a::Box<int> x = {11};
  b::Box<int> y = {11};

  return x.get() != 11 || y.get() != 12;
}
