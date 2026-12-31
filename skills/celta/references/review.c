#include <std/span.h>

int main(void) {
  uint8_t data[] = {1, 2};
  std::Bytes input = {data, sizeof data};
  std::Bytes out = {data, 1};
  if (input.slice(1, SIZE_MAX, &out) != std::OUT_OF_RANGE || out.data != data || out.len != 1) {
    return 1;
  }

  return input.slice(input.len, 0, &out) != std::OK || out.len;
}
