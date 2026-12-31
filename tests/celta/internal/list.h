#pragma once
#include <stddef.h>

typedef struct {
  int open;
  [[celta::internal]] int hidden;
} Plain;

generic<T>
typedef struct {
  T* items;
  [[celta::internal]] size_t capacity;
} List;

impl Plain {
  int get(const Self* self);
}

static inline int peek(const Plain* plain) {
  return plain->hidden;
}
