#include "reverse.h"
#include <stddef.h>

typedef double Id;

static Id lookup(Id x) {
  return x + 0.5;
}

static_assert(_Generic((Id){}, double: 1));
static_assert(_Generic((rev::Id){}, int: 1));
static_assert(sizeof(rev::Box<int>) == sizeof(int));
static_assert(alignof(rev::Box<int>) == alignof(int));

static rev::Box<int> global_zero;

int main(void) {
  int rev = 3;
  int (*fn)(rev::Id) = &rev::lookup;
  const rev::Box<int>* p = &(rev::Box<int>){42};
  rev::Box<int> lit = (rev::Box<int>){};
  rev::Box<int> arr[2] = {[1] = {.value = 7}};
  if (global_zero.value != 0 || lit.value != 0 || arr[0].value != 0 || arr[1].value != 7) {
    return 1;
  }

  if (p->value != 42 || rev != 3 || fn(5) != 15 || rev::bump(2) != 12) {
    return 2;
  }

  if (lookup(1.0) != 1.5 || rev::lookup(1) != 11) {
    return 3;
  }

  return 0;
}
