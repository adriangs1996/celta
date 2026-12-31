#include <std/loop.h>

static std::Status count(std::Io* io, int* ticks) {
  for (;;) {
    auto status = std::sleep(io, 1000000);
    if (status != std::OK) {
      return status;
    }

    ++*ticks;
  }
}

static std::Status run(std::Io* io, int* ticks) {
  auto job = io.async(count, io, ticks);
  auto status = std::sleep(io, 20000000);
  auto ended = job.cancel();

  return status == std::OK && ended == std::CANCELLED ? std::OK : std::IO_ERROR;
}

int main(void) {
  std::Heap heap = {};
  std::Loop<std::Heap> io = {.memory = &heap};

  defer {
    io.close();
  }

  int ticks = 0;

  return run(&io, &ticks) != std::OK || !ticks;
}
