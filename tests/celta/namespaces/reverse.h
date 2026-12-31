#ifndef REVERSE_H
#define REVERSE_H

namespace rev {
  typedef int Id;

  static inline Id bump(Id x) {
    return x + 10;
  }

  Id lookup(Id x) {
    return bump(x);
  }

  generic<T>
  typedef struct {
    T value;
  } Box;
}
#endif
