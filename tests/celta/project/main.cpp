#include "library.h"
#include <vector>

int main() {
  std::vector<int> values = {1, 2, 3};
  return plain_twice(library_sum(values.data(), 3)) != 12;
}
