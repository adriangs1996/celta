#include "records.h"

typedef struct {
  Entry* data;
  size_t len;
} Plain;

typedef panel::Table<uint64_t, double> Other;
static_assert(sizeof(Plain) == sizeof(PositionIndex));
static_assert(alignof(Plain) == alignof(PositionIndex));
static_assert(_Generic(((PositionIndex){}).entries, std::Span<Entry>: 1));
static_assert(_Generic(((Other){}).entries.data, panel::Entry<uint64_t, double>*: 1));

// La alineación de un campo se conserva, también si depende de T.
generic<T>
typedef struct {
  alignas(64) _Atomic uint32_t written;
  alignas(64) T* slots;
  alignas(T) unsigned char spare[sizeof(T)];
} Ring;

typedef struct {
  alignas(128) char wide;
} Wide;

static_assert(alignof(Ring<int>) == 64 && offsetof(Ring<int>, slots) == 64);
static_assert(offsetof(Ring<int>, spare) == 72 && alignof(Ring<Wide>) == 128);
static_assert(offsetof(Ring<Wide>, spare) == 128 && sizeof(Ring<Wide>) == 256);

static uint32_t last(PositionIndex index) {
  return index.entries.at(1)->value;
}

int main(void) {
  PositionIndex empty = {};
  Entry items[] = {{1, 3}, {2, 4}};
  PositionIndex table = {{items, 2}};

  return empty.entries.len || empty.entries.data || last(table) != 4;
}
