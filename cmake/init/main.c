#include <std/text.h>
#include <std/vector.h>
#include <stdio.h>

namespace words {
  // Cuenta las palabras distintas. Quien llama elige de dónde sale la memoria.
  std::Status distinct(std::Allocator* memory, std::Bytes text, size_t* count) {
    std::Vector<std::Bytes> seen = {};

    defer {
      seen.close(memory);
    }

    std::Bytes word = {};

    for (size_t at = 0; std::text_split(text, {(const uint8_t*)" ", 1}, &at, &word);) {
      bool known = !word.len;

      for (size_t i = 0; i < seen.len && !known; ++i) {
        known = std::text_equal(*seen.at(i), word);
      }

      if (!known && seen.push(memory, word) != std::OK) {
        return std::NO_MEMORY;
      }
    }

    *count = seen.len;
    return std::OK;
  }
}

int main(void) {
  static const char text[] = "el mar y el cielo y el mar";
  std::Heap heap = {};
  size_t count = 0;
  if (words::distinct(&heap, {(const uint8_t*)text, sizeof(text) - 1}, &count) != std::OK) {
    return 1;
  }

  printf("%zu palabras distintas\n", count);
}
