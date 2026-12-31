#pragma once

namespace cli {
  typedef struct {
    int count;
  } Words;

  typedef struct {
    int step;
  } ParserConfig;

  interface IParser {
    int remaining(const Self* self);
    void next(Self* self);
  }

  [[nodiscard]] IParser create(Words words, ParserConfig config);
  IParser single(Words word);
  IParser pass(IParser parser);
  int read(const IParser* parser);
}
