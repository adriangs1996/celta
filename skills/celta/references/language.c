typedef int Value;

namespace sample {
  typedef float Value;

  generic<T>
  typedef struct {
    T item;
  } Box;

  // In a project these lines are the header...
  interface Score {
    int points(const Self* self);
  }

  Score make(int n);

  generic<T>
  impl Box<T> {
    Self of(T item);
    T get(const Self* self);
  }

  // ...and these are the source file.
  typedef struct {
    int n;
  } Counter;

  impl Score for Counter {
    int points(const Self* self) {
      return self.n;
    }
  }

  Score make(int n) {
    return (Counter){n};
  }

  generic<T>
  impl Box<T> {
    Self of(T item) {
      return (Self){item};
    }

    T get(const Self* self) {
      return self.item;
    }
  }
}

int main(void) {
  Value whole = 2;
  auto part = sample::Box<sample::Value>::of(0.5f);

  auto score = sample::make(whole);

  return score.points() != 2 || part.get() != 0.5f;
}
