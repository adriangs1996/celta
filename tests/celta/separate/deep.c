#include <stddef.h>

generic<T>
typedef struct {
  T value;
  T again;
} Twice;

generic<T: std::Sized>
size_t grow(const T* value, size_t depth);

generic<T: std::Sized>
size_t grow(const T* value, size_t depth) {
  Twice<T> next = {*value, *value};

  return depth ? grow(&next, depth - 1) : sizeof(T);
}

int main(void) {
  char value = 1;

  return (int)grow(&value, 3);
}
