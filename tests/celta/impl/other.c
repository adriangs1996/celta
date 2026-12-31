#include "stamp.h"

// Las mismas instancias que main.c.
int other_total(void) {
  post::Letter<post::Letter<int>> letter = {{7, 1}, 10};

  return post::send(&letter, 3);
}
