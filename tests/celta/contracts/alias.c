interface Copy {
  Self* copy(Self* self, const Self* other);
}

typedef struct {
  int value;
} Counter;

typedef Counter Alias;

impl Copy for Alias {
  Counter* copy(Self* self, const Counter* other) {
    *self = *other;
    return self;
  }
}

static_assert(sizeof(Counter) == sizeof(int));

int main(void) {
  Counter a = {1}, b = {2};

  return a.copy(&b) != &a || a.value != 2;
}
