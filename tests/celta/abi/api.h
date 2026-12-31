#ifndef ABI_API_H
#define ABI_API_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint64_t id;
  uint32_t position;
} Position;

Position adjust(Position entry);
Position project(Position entry);
size_t position_size(void);
size_t position_alignment(void);
size_t position_offset(void);
#endif
