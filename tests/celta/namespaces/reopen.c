typedef float Id;

Id lookup(Id id) {
  return id - 1;
}

#include "first.h"
#include "second.h"

static_assert(_Generic((Id){}, float: 1));
static_assert(_Generic((panel::Id){}, int: 1));
static_assert(_Generic((alt::Id){}, double: 1));

int main(void) {
  panel::Id n = 2;

  return lookup(n) != 1 || panel::lookup(n) != 3 || alt::lookup(1) != 1.5;
}
