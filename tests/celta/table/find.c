#include "find.h"

generic<T>
const uint32_t* lookup(const T* index, uint64_t id) {
  return index->find(id);
}

static const uint32_t* position(const PositionIndex* index, uint64_t id) {
  return index->find(id);
}

typedef struct {
  const uint32_t* (*find)(uint64_t);
} Callback;

static const uint32_t* callback(uint64_t id) {
  static const uint32_t zero = 0;

  return id ? &zero : nullptr;
}

int main(void) {
  Entry a[] = {{1, 0}, {UINT64_MAX, 4}};
  PositionIndex table = {{a, 2}};
  panel::Table<uint64_t, double> second = {};
  static_assert(_Generic(second.find(1), const double*: 1));
  static_assert(_Generic(table.find(1), const uint32_t*: 1));

  if (second.find(1) || position(&table, UINT64_MAX) != &a[1].value) {
    return 2;
  }

  Callback cb = {callback};
  if (lookup(&cb, 0) || *lookup(&cb, 1)) {
    return 3;
  }

  return *lookup(&table, 1) || *table.find(UINT64_MAX) != 4 || table.find(3) != nullptr;
}
