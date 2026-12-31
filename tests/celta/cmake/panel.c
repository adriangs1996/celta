#ifndef __CELTA__
#error missing dialect
#endif
#include "panel.h"
#include <std/vector.h>

int main(void) {
  int n = 42;
  std::Heap heap = {};
  std::Vector<int> items = {};
  if (items.push(&heap, n) != std::OK) {
    return 1;
  }

  std::Span<int> values = items.span();
  int result = panel::read(&values);

  items.close(&heap);
  return result != 42;
}
