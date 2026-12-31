#include <stddef.h>

int count = 100;

namespace pool {
  extern int count;
  int count; // tentative
  int count = 3;
  int slots[];
  int slots[4];
  static int hidden = 5;
  constexpr int LIMIT = 6;
  const char* const names[] = {"a", "b"};
  thread_local int local = 7;
  int first = 1, second = 2, *last = &second;

  typedef struct {
    int n;
  } Item;

  Item item = {8};

  int bump(void) {
    // A block can name the variable of its own namespace again.
    extern int count;

    return ++count;
  }

  generic<T>
  T keep(T value) {
    hidden += count;
    return value;
  }

  namespace inner {
    int count = 30;

    int both(void) {
      return count + pool::count + hidden;
    }
  }
}

namespace pool {
  int again(void) {
    return count + slots[1] + second;
  }
}

static int (*handlers[])(void) = {pool::bump, pool::again};
static int* address = &pool::inner::count;
static_assert(pool::LIMIT == 6);

int main(void) {
  int sizes[pool::LIMIT] = {};
  int count = 1;

  pool::slots[1] = 10;
  pool::item.n++;
  pool::local *= 2;
  if (handlers[0]() != 4 || handlers[1]() != 16 || pool::inner::both() != 39) {
    return 1;
  }

  if (pool::keep(count) != 1 || pool::hidden != 9 || *address != 30 || *pool::last != 2) {
    return 2;
  }

  typeof(pool::item) copy = pool::item;

  return copy.n != 9 || pool::local != 14 || sizeof pool::slots != 16 || pool::names[1][0] != 'b' || sizeof sizes != 24;
}
