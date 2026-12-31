#include <stddef.h>
#include <stdint.h>

namespace c23 {
  generic<T>
  typedef struct {
    T value;
  } Box;

  generic<T>
  impl Box<T> {
    Self of(T value) {
      Self box = {value};

      return box;
    }

    [[nodiscard]]
    T classify(const Self* self, int mode) {
      unsigned char scratch[sizeof(T)];

      scratch[0] = 0;
      (void)scratch;
      static_assert(sizeof(T) >= 1 && alignof(T) >= 1);
      typeof(self.value) copy = self.value;
      typeof_unqual(copy) out = copy;

      switch (mode) {
      case 0:
        goto done;
      case 1:
        out = (typeof_unqual(copy))(out + 1);
        goto done;
      default:
        out = (typeof_unqual(copy))(out + 2);
        break;
      }

    done:
      return out;
    }
  }

  typedef struct {
    int code;
  } Token;

  [[nodiscard]]
  Token make_token(int n) {
    return (Token){n};
  }
}

generic<T>
[[nodiscard]] [[maybe_unused]]
int type_tag(T value) {
  unsigned char buf[sizeof(T)];

  buf[0] = 0;
  (void)buf;
  typeof_unqual(value) local = value;
  c23::Box<typeof(value)> box = c23::Box<typeof(value)>::of(local);

  return _Generic(box.value, int: 1, double: 2, default: 3);
}

generic<T>
c23::Box<T> boxed(T value) {
  auto copy = value;
  auto* p = &copy;
  c23::Box<typeof(value)> result = c23::Box<typeof(value)>::of(*p);

  return result;
}

typedef union {
  c23::Box<int> box;
  double raw;
} Tagged;

static c23::Box<int> wrap_int(int n) {
  return (c23::Box<int>){n};
}

static c23::Token bump_token(c23::Token t) {
  return (c23::Token){t.code + 1};
}

generic<T>
T call_unary(T (*fn)(T), T arg) {
  return fn(arg);
}

int main(void) {
  constexpr size_t box_size = sizeof(c23::Box<int>);
  constexpr size_t box_align = alignof(c23::Box<int>);
  static_assert(box_size == sizeof(int) && box_align == alignof(int));

  const c23::Box<int> cb = {40};
  typeof_unqual(cb) copy = cb;
  c23::Box<double> fraction = boxed(0.5);
  if (copy.classify(0) != 40 || copy.classify(1) != 41 || copy.classify(2) != 42 ||
      fraction.classify(1) != 1.5) {
    return 1;
  }

  if (type_tag(1) != 1 || type_tag(1.5) != 2 || type_tag((short)3) != 3) {
    return 2;
  }

  Tagged tagged = {.box = {99}};
  if (tagged.box.classify(0) != 99) {
    return 3;
  }

  c23::Box<int> (*make_box)(int) = wrap_int;
  auto inferred_fn = wrap_int;
  static_assert(__builtin_types_compatible_p(typeof(inferred_fn), typeof(make_box)));
  const int numbers[] = {7};
  auto(*row)[1] = &numbers;
  static_assert(__builtin_types_compatible_p(typeof(*row), const int[1]));
  __auto_type narrow = (short)3;
  static_assert(__builtin_types_compatible_p(typeof(narrow), short));
  auto inferred_ptr = numbers;
  static_assert(__builtin_types_compatible_p(typeof(inferred_ptr), const int*));
  auto inferred_value = *inferred_ptr;

  inferred_value += 1;
  if (inferred_fn(inferred_value).value != 8) {
    return 5;
  }

  c23::Token (*next_tok)(c23::Token) = bump_token;
  c23::Box<int> made = make_box(7);
  c23::Token tok = call_unary(next_tok, c23::make_token(5));
  if (made.value != 7 || tok.code != 6) {
    return 4;
  }

  return 0;
}
