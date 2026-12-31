#include <std/testing.h>
#include <std/vector.h>

int main(void) {
  for (size_t i = 0;; ++i) {
    std::Heap heap = {};
    std::Tracking<std::Heap> tracker = {.backing = &heap};
    std::Failing<std::Tracking<std::Heap>> failing;

    failing.init(&tracker, i);
    std::Vector<int> values = {};
    auto status = values.push(&failing, 42);
    bool injected = i < failing.attempts;
    bool ok = status == std::OK;

    if (injected) {
      ok = status == std::NO_MEMORY && !values.len && values.push(&failing, 42) == std::OK;
    }

    const int* item = values.at(0);

    ok = ok && values.len == 1 && item && *item == 42;
    values.close(&failing);
    auto check = tracker.check();

    tracker.reset();
    if (!ok || check != std::OK) {
      return 1;
    }

    if (!injected) {
      return 0;
    }
  }
}
