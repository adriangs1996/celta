namespace net {
  struct Frame {
    int size;

    struct Inner {
      int depth;
    } inner;
  };

  union Word {
    int number;
    char bytes[4];
  };

  enum Kind {
    PLAIN,
    CODED = 5,
  };

  // Completed when the namespace opens again.
  struct Node;

  struct Node* next(struct Node* node);

  namespace http {
    // Hides the outer one.
    struct Frame {
      double size;
    };

    enum Status : unsigned char {
      OK = 200,
    };

    int width(struct net::Frame frame) {
      return frame.size;
    }
  }
}

struct Frame {
  char size;
};

struct net::Node* pending;

namespace net {
  struct Node {
    int value;
    struct Node* next;
  };

  struct Node* next(struct Node* node) {
    return node.next;
  }
}

generic<T>
static int count(const struct net::Node* node, T step) {
  int total = 0;

  for (; node; node = node.next) {
    total += step;
  }

  return total;
}

static const struct net::http::Frame* same(const struct net::http::Frame* frame) {
  return frame;
}

static enum net::Kind flip(enum net::Kind kind) {
  return kind == net::PLAIN ? net::CODED : net::PLAIN;
}

typedef struct {
  struct net::Frame frame;
  enum net::Kind kind : 4;
  union net::Word words[2];
} Packet;

int main(void) {
  struct net::Node last = {2, nullptr};
  struct net::Node first = {1, &last};
  Packet packet = {.frame = {3, {4}}, .kind = net::CODED, .words = {{.number = 0}}};

  struct net::Inner inner = packet.frame.inner;

  pending = net::next(&first);
  static_assert(sizeof(struct net::Frame) == 8 && sizeof(struct net::http::Frame) == 8 && sizeof(struct Frame) == 1);
  static_assert(sizeof(enum net::http::Status) == 1);

  if (pending != &last || count(&first, 2) != 4 || net::http::width((struct net::Frame){6, {}}) != 6) {
    return 1;
  }

  struct net::http::Frame half = {0.5};

  return flip(packet.kind) != net::PLAIN || inner.depth != 4 || same(&half).size != 0.5;
}
