#include <std/vector.h>
#include <stdio.h>

static std::Status sum_numbers(std::Allocator* allocator) {
  std::Vector<int> numbers = {0};

  std::Status status = std::OK;

  for (int i = 1; i <= 10; ++i) {
    status = numbers.push(allocator, i);
    if (status != std::OK) {
      break;
    }
  }

  if (status == std::OK) {
    std::Span<int> view = numbers.span();
    int sum = 0;

    for (size_t i = 0; i < view.len; ++i) {
      sum += view.data[i];
    }

    printf("Suma = %d\n", sum);
    if (sum != 55) {
      status = std::OUT_OF_RANGE;
    }
  }

  // El programador decide cuándo liberar, también si algún push falla.
  auto chunk = numbers.take_chunk();

  allocator.free(&chunk);
  return status;
}

int main(void) {
  std::Heap heap = {};
  auto status = sum_numbers(&heap);

  return status == std::OK ? 0 : 1;
}
