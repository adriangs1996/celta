#include <std/hash_map.h>

typedef struct {
  uint32_t workspace;
  uint32_t pane;
} Place;

impl std::Key for Place {
  uint64_t hash(const Self* self, uint64_t seed) {
    return std::hash_mix(seed ^ ((uint64_t)self.workspace << 32 | self.pane));
  }

  bool equal(const Self* self, const Self* other) {
    return self.workspace == other.workspace && self.pane == other.pane;
  }
}

int main(void) {
  std::Heap heap = {};
  std::HashMap<Place, uint32_t> rows = {};
  Place place = {.workspace = 1, .pane = 42};
  if (rows.put(&heap, place, 0) != std::OK) {
    rows.close(&heap);
    return 1;
  }

  const uint32_t* found = rows.find(place);
  uint32_t row = found ? *found : UINT32_MAX;

  rows.clear();
  bool missing = !rows.find(place);

  rows.close(&heap);
  return row != 0 || !missing;
}
