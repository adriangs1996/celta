#include "parser.h"

namespace cli {
  typedef struct {
#ifdef LARGE
    alignas(32) unsigned char padding[64];
#endif
    int count;
    int step;
  } Parser;

  impl IParser for Parser {
    int remaining(const Self* self) {
      return self.count;
    }

    void next(Self* self) {
      self.count -= self.step;
    }
  }

  IParser create(Words words, ParserConfig config) {
    if (!words.count) {
      return (Parser){};
    }

    Parser parser = {.count = words.count, .step = config.step};

    return parser;
  }

  generic<T>
  typedef struct {
    T value;
    bool consumed;
  } Single;

  generic<T>
  impl IParser for Single<T>;

  generic<T>
  impl IParser for Single<T> {
    int remaining(const Self* self) {
      return !self.consumed;
    }

    void next(Self* self) {
      self.consumed = true;
    }
  }

  IParser single(Words word) {
    return (Single<Words>){.value = word};
  }

  IParser pass(IParser parser) {
    return parser;
  }

  int read(const IParser* parser) {
    return parser ? parser.remaining() : create({}, {}).remaining();
  }
}
