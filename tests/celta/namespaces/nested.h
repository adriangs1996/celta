#ifndef NESTED_H
#define NESTED_H
#include <std/vector.h>

namespace net {
  typedef int Port;

  enum {
    LIMIT = 4,
  };

  int limit(void);

  interface Sink {
    int put(Self* self, int n);
  }

  generic<T>
  typedef struct {
    T value;
  } Cell;

  namespace http {
    typedef struct {
      Port port;
    } Request;

    Port port(const Request* request);
    // Hides the outer one.
    int limit(void);

    namespace header {
      int count(Cell<Port> cell);
    }
  }
}

namespace net::http {
  interface Reader {
    int next(Self* self);
  }

  int drain(Reader* reader, Sink* sink);

  generic<T>
  typedef struct {
    T first;
  } Pair;

  generic<T>
  impl Pair<T> {
    T get(const Self* self);
  }

  generic<T>
  impl Sink for Pair<T>;
}

int http(void);
#endif
