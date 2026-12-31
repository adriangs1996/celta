#include "list.h"

static size_t room(const List<int>* list) {
  return list->capacity;
}

impl Plain {
  int get(const Self* self) {
    List<int> list = {.capacity = 2};

    return self->hidden + (int)room(&list);
  }
}
