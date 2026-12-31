#include "library.h"

int main(void) {
  int values[] = {1, 2, 3};
  return plain_twice(library_sum(values, 3)) != 12;
}
