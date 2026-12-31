#include <std/span.h>

typedef struct {
  int* data;
  size_t len;
} Plain;

typedef struct {
  std::Span<int> values;
  int tail;
} Wrapper;

static_assert(sizeof(Plain) == sizeof(std::Span<int>));
static_assert(alignof(Plain) == alignof(std::Span<int>));

int main(void) {
  Wrapper w = {};
  std::Span<int> a[2] = {[1] = {.len = 4}};
  Wrapper other = {.tail = 3};

  return w.values.len || w.values.data || w.tail || a[0].len || a[0].data ||
         a[1].data || a[1].len != 4 || other.values.len || other.values.data;
}
