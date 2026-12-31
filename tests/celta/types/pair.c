#include <stddef.h>

generic<K, V>
typedef struct {
  K first;
  V second;
} Pair;

typedef int Id;
typedef int Row[3];
typedef const volatile int* Ref;
typedef Pair<Row, Ref> Entry;
typedef Pair<int[3], const volatile Id*> Alias;

typedef struct {
  Row first;
  Ref second;
} Layout;
struct Incomplete;
typedef Pair<struct Incomplete*, int> Forward;
static_assert(sizeof(Forward) >= sizeof(void*));
static_assert(sizeof(Entry) == sizeof(Layout));
static_assert(alignof(Entry) == alignof(Layout));
static_assert(offsetof(Entry, second) == offsetof(Layout, second));
static_assert(_Generic((Entry){}, Alias: 1, Pair<Ref, Row>: 0, Pair<Row, int*>: 0));

typedef Pair<int, Pair<int, Pair<int, double>>> Nested;
typedef Pair<int, Pair<int, Pair<int, double> > > Spaced;
static_assert(_Generic((Nested){}, Spaced: 1));

int main(void) {
  Alias alias = {{1, 2, 3}, nullptr};
  Entry entry = alias;
  int generic = entry.first[2];
  return generic < 3 || (generic >> 1) != 1;
}
