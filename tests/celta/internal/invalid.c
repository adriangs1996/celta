#include "list.h"

impl Plain {
  int more(const Self* self) { return self->hidden; } // expected-warning {{field 'hidden' is internal to list.h}}
}
generic<T>
impl List<T> {
  size_t room(const Self* self) { return self->capacity; } // expected-warning {{field 'capacity' is internal to list.h}}
}

int use(List<int>* list, List<long>* other) {
  Plain empty = {};
  Plain copy = empty;
  Plain first = {1};
  Plain both = {1, 2}; // expected-warning {{internal to list.h}}
  Plain named = {.hidden = 3}; // expected-warning {{internal to list.h}}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wcelta-internal"
  copy.hidden = 1;
#pragma clang diagnostic pop
  copy.hidden = 2; // expected-warning {{internal to list.h}}
  return (int)(list->room() + other->room()) + first.open + both.open + named.open + peek(&copy);
}

[[celta::internal]] int wrong; // expected-error {{[[celta::internal]] only applies to fields}}
