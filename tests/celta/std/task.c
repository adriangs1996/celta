#undef NDEBUG
#include <assert.h>
#include <std/descriptor.h>
#include <std/loop.h>
#include <std/threads.h>
#include <unistd.h>

// Suma los bytes que llegan. No sabe de dónde ni quién espera.
static std::Status sum(std::Reader* in, unsigned* total) {
  for (;;) {
    uint8_t byte;
    auto got = in.read((std::Buffer){&byte, 1});
    if (got.status != std::OK) {
      return got.status == std::EOF_REACHED ? std::OK : got.status;
    }

    *total += byte;
  }
}

static std::Status feed(std::Io* io, int fd) {
  for (unsigned char byte = 1; byte <= 4; ++byte) {
    auto status = std::sleep(io, 1000000);
    if (status != std::OK || write(fd, &byte, 1) != 1) {
      return std::IO_ERROR;
    }
  }

  return close(fd) ? std::IO_ERROR : std::OK;
}

static std::Status both(std::Io* io) {
  int ends[2];

  assert(!pipe(ends));
  std::Descriptor source = {.fd = ends[0]};

  defer {
    close(ends[0]);
  }

  auto status = source.prepare();
  if (status != std::OK) {
    return status;
  }

  auto in = std::stream(io, &source);
  unsigned total = 0;
  auto job = io.async(sum, &in, &total);

  defer {
    (void)job.cancel();
  }

  status = feed(io, ends[1]);
  if (status != std::OK) {
    return status;
  }

  status = job.await();
  assert(total == 10);
  return status;
}

int main(void) {
  std::Heap heap = {};
  std::Threads<std::Heap> threads = {.memory = &heap, .limit = 2};
  std::Loop<std::Heap> loop = {.memory = &heap};

  defer {
    loop.close();
  }

  assert(both(&threads) == std::OK);
  assert(both(&loop) == std::OK);
  assert(loop.blocking(sum, &(std::Descriptor){.fd = -1}, &(unsigned){0}) == std::IO_ERROR);
}
