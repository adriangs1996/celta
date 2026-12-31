#ifndef RECORDS_H
#define RECORDS_H
#include <std/span.h>

namespace panel {
  generic<K, V>
  typedef struct {
    K key;
    V value;
  } Entry;

  generic<K, V>
  typedef struct {
    std::Span<Entry<K, V>> entries;
  } Table;
}

typedef panel::Entry<uint64_t, uint32_t> Entry;
typedef panel::Table<uint64_t, uint32_t> PositionIndex;
#endif
