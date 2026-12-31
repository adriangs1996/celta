#undef NDEBUG
#include <assert.h>
#include <std/span.h>

static std::Status take(std::Bytes* input, size_t count, std::Bytes* field) {
  std::Bytes prefix, rest;
  auto status = input.slice(0, count, &prefix);
  if (status != std::OK) {
    return status;
  }

  status = input.slice(count, input.len - count, &rest);
  if (status != std::OK) {
    return status;
  }

  *field = prefix;
  *input = rest;
  return std::OK;
}

int main(void) {
  auto message = b"A\0B";
  std::Bytes input = message;
  std::Bytes field = {0};

  assert(take(&input, 2, &field) == std::OK);
  assert(field.data == message.data && field.len == 2);
  assert(*field.at(1) == 0);
  assert(take(&input, 2, &field) == std::OUT_OF_RANGE);
  assert(field.data == message.data && field.len == 2);
  assert(input.data == message.at(2) && input.len == 1);
  assert(take(&input, 1, &field) == std::OK);
  assert(*field.data == 'B' && input.len == 0);
}
