#include <std/span.h>
typedef int Count;
typedef std::Span<Count> Numbers;
typedef std::Span<int> Other;
typedef std::Span<const int> ReadOnly;

typedef struct {
  int* data;
  size_t len;
} Layout;

static_assert(__builtin_types_compatible_p(Numbers, Other));
static_assert(!__builtin_types_compatible_p(Numbers, ReadOnly));
static_assert(sizeof(Numbers) == sizeof(Layout) && alignof(Numbers) == alignof(Layout));
static_assert(__builtin_offsetof(Numbers, len) == __builtin_offsetof(Layout, len));

generic<T>
T at(T value) {
  return value + 1;
}

#define SUFFIX "Z"
#define b 7
static const std::Bytes message = b"A\0"
                                  b"\xff" SUFFIX;
static_assert(b == 7 && sizeof("A") == 2);
#undef b

generic<T>
T copy(T value) {
  return value;
}

int main(void) {
  auto text = copy("A"
                   b"\0\xffZ");
  static_assert(_Generic(text, std::Bytes: 1, default: 0));

  if (b"".len || b"é".len != 2 || message.len != 4 || text.len != message.len ||
      *message.at(1) != 0 || *text.at(2) != 255 || *message.at(3) != 'Z' ||
      *b"A".at(0) != *text.at(0)) {
    return 14;
  }

  int data[] = {11, 22};
  Numbers a[] = {{data, 2}, {}};
  Other* p = a;
  size_t i = 0;
  int* first = (p++).at(i++);
  if (p != a + 1 || first != data || i != 1) {
    return 1;
  }

  if (p.at(i++) || i != 2) {
    return 2;
  }

  i = 0;
  *a[i++].at(1) = 33;
  if (data[1] != 33 || i != 1) {
    return 3;
  }

  ReadOnly ro = {data, 2};
  static_assert(_Generic(ro.at(0), const int*: 1, default: 0));

  if (*ro.at(1) != 33) {
    return 4;
  }

  std::Span<const volatile int> device = {data, 2};
  static_assert(_Generic(device.at(1), const volatile int*: 1, default: 0));

  if (*device.at(1) != 33) {
    return 5;
  }

  std::Span<double> d = {};
  if (d.at(0)) {
    return 6;
  }

  Numbers huge = {data, SIZE_MAX};
  if (huge.at(PTRDIFF_MAX) || huge.at(SIZE_MAX)) {
    return 7;
  }

  typedef const int Row[2];
  Row matrix[] = {{1, 2}, {3, 4}};
  std::Span<Row> rows = {matrix, 2};
  if ((*rows.at(1))[1] != 4) {
    return 8;
  }

  if (at(*a[0].at(0)) != 12) {
    return 9;
  }

  Numbers part = {};
  if (a[0].slice(1, 1, &part) != std::OK || part.at(0) != data + 1) {
    return 10;
  }

  if (a[0].slice(1, SIZE_MAX, &part) != std::OUT_OF_RANGE ||
      part.len != 1 || part.data != data + 1) {
    return 11;
  }

  if (part.slice(1, 0, &part) != std::OK || part.data != data + 2 || part.len) {
    return 12;
  }

  if (a[1].slice(0, 0, &part) != std::OK || part.data || part.len) {
    return 13;
  }

  return 0;
}
