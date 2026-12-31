#include "stamp.h"
#include <std/hash_map.h>
#include <std/vector.h>

typedef post::Letter<post::Letter<int>> Nested;

int main(void) {
  int seven = 7;
  Nested letter = {{7, 1}, 10};

  // Cada letter.stamp() pasa por dos sobres, y las versiones comparten el contador del módulo.
  if (letter.stamp() != 18 || letter.next().stamp() != 19 || letters_stamped() != 4) {
    return 1;
  }

  // 18 + 19 + 20 y el envoltorio final. Las operaciones solo viajan dentro de la forma de S.
  if (post::send(&letter, 3) != 57 + 21 + 100 || post::send(&seven, 1) != 7 + 8 + 100) {
    return 2;
  }

  std::Heap heap = {};
  post::Crate<std::Heap> one = {&heap, 0};
  post::Crate<post::Crate<std::Heap>> two = {&one, 0};
  std::HashMap<int, Nested> map = {};
  std::Vector<Nested> list = {};

  for (int i = 0; i < 50; ++i) {
    if (map.put(&two, i, letter) != std::OK || list.push(&two, letter) != std::OK) {
      return 3;
    }
  }

  list.close(&two);
  map.close(&two);
  if (!two.uses || one.uses != two.uses) {
    return 4;
  }

  return other_total() == 57 + 21 + 100 ? 0 : 5;
}
