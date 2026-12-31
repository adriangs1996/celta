#include "library.h"
#include <std/vector.h>

int library_sum(const int* values, int count) {
  std::Heap heap = {};
  std::Vector<int> copy = {};

  defer {
    copy.close(&heap);
  }

  if (copy.append(&heap, {values, (size_t)count}) != std::OK) {
    return -1;
  }

  int sum = 0;

  for (size_t i = 0; i < copy.len; ++i) {
    sum += *copy.at(i);
  }

  return sum;
}
