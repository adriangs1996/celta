#include "parser.h"

static int calls;

static cli::IParser start(int n) {
  ++calls;
  return cli::create({n}, {2});
}

int remaining(const cli::IParser* parser) {
  return parser.remaining();
}

generic<T>
typedef struct {
  T count;
} Box;

generic<T>
cli::IParser boxed(T box) {
  return cli::single({(int)box.count});
}

int main(void) {
  auto parser = start(7);
  auto copy = parser;
  auto passed = cli::pass(cli::pass(copy));

  parser.next();
  passed.next();
  passed.next();
  if (calls != 1 || remaining(&parser) != 5 || cli::read(&copy) != 7 || passed.remaining() != 3) {
    return 1;
  }

  auto word = cli::single({1});
  if (word.remaining() != 1) {
    return 2;
  }

  typedef int Count;
  auto a = boxed((Box<int>){1});
  auto b = boxed((Box<unsigned>){1});
  static_assert(!__builtin_types_compatible_p(typeof(a), typeof(b)));

  struct {
    int count;
  } x = {3};

  struct {
    int count;
  } y = {4};

  auto ax = boxed(x);
  auto by = boxed(y);
  static_assert(!__builtin_types_compatible_p(typeof(ax), typeof(by)));

  ax.next();
  if (ax.remaining() || !by.remaining()) {
    return 4;
  }

  a = boxed((Box<Count>){2});
  a.next();
  if (a.remaining() || !b.remaining()) {
    return 3;
  }

  word.next();
  parser = start(0);
  return calls != 2 || word.remaining() || parser.remaining() ||
         cli::read((typeof(copy)*)nullptr) || cli::create({4}, {1}).remaining() != 4;
}
