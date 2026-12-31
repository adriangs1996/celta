#include "nested.h"

namespace net {
  int limit(void) {
    return LIMIT;
  }

  int through(void) {
    http::Request request = {http::header::count((Cell<Port>){7})};

    return http::port(&request) + limit() + http::limit();
  }
}

namespace net::http {
  Port port(const Request* request) {
    return request.port;
  }

  int limit(void) {
    return LIMIT * 10 + net::limit();
  }

  int drain(Reader* reader, Sink* sink) {
    return sink.put(reader.next());
  }

  generic<T>
  impl Pair<T> {
    T get(const Self* self) {
      return self.first;
    }
  }

  generic<T>
  impl Sink for Pair<T> {
    int put(Self* self, int n) {
      return n + (int)sizeof self.first;
    }
  }

  namespace header {
    int count(Cell<Port> cell) {
      return cell.value;
    }
  }
}

int http(void) {
  return 1;
}

typedef struct {
  int n;
} Queue;

impl net::http::Reader for Queue {
  int next(Self* self) {
    return self.n;
  }
}

generic<R: net::http::Reader & std::Sized>
static int twice(R* reader) {
  return 2 * reader.next();
}

int main(void) {
  Queue queue = {5};
  net::http::Pair<net::http::Request> pair = {{80}};
  net::Cell<net::http::Pair<int>> cell = {{3}};
  int (*port)(const net::http::Request*) = net::http::port;
  int sizes[net::LIMIT] = {};

  if (net::through() != 7 + 4 + 44 || http() != 1) {
    return 1;
  }

  if (net::http::drain(&queue, &pair) != 5 + (int)sizeof(net::http::Request) || twice(&queue) != 10) {
    return 2;
  }

  net::http::Request request = pair.get();

  return port(&request) != 80 || cell.value.get() != 3 || sizeof sizes != 16;
}
