#ifndef FIND_H
#define FIND_H
#include "records.h"

namespace panel {
  generic<K, V>
  impl Table<K, V> {
    const V* find(const Self* self, K key) {
      for (size_t i = 0; i < self->entries.len; ++i) {
        auto entry = self->entries.at(i);
        if (entry->key == key) {
          return &entry->value;
        }
      }

      return nullptr;
    }
  }
}
#endif
