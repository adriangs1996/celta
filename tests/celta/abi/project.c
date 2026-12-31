#include "api.h"

typedef uint64_t Key;
#ifdef BASELINE
static uint64_t key(uint64_t value) {
  return value;
}

static uint32_t pos(uint32_t value) {
  return value;
}
#else
generic<T>
T identity(T value) {
  return value;
}
#endif

Position project(Position entry) {
  Key id = entry.id;
#ifdef BASELINE
  return adjust((Position){key(key(id)), pos(entry.position)});
#else
  return adjust((Position){identity(identity(id)), identity(entry.position)});
#endif
}

size_t position_size(void) {
  return sizeof(Position);
}

size_t position_alignment(void) {
  return alignof(Position);
}

size_t position_offset(void) {
  return offsetof(Position, position);
}
