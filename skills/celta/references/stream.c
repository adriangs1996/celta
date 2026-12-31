#include <signal.h>
#include <std/descriptor.h>
#include <std/vector.h>
#include <stdio.h>
#include <unistd.h>

// Reads everything in pieces. A file, a pipe and a test double all fit.
static std::Status read_everything(std::Reader* reader, std::Allocator* memory, std::Vector<uint8_t>* out) {
  while (true) {
    std::Buffer space;
    size_t before = out.len;
    auto status = out.extend(memory, 4096, &space);
    if (status != std::OK) {
      return status;
    }

    auto result = reader.read(space);

    status = out.truncate(before + result.count);
    if (status != std::OK || result.status != std::OK) {
      return result.status == std::EOF_REACHED ? status : result.status;
    }
  }
}

int main(void) {
  // Without this, a reader that goes away ends the program instead of failing the write.
  signal(SIGPIPE, SIG_IGN);
  int ends[2];
  if (pipe(ends)) {
    return 1;
  }

  // std has no number formatting. The one of C goes through a buffer.
  char line[32];
  int len = snprintf(line, sizeof(line), "%d\n", 42);
  std::Bytes pending = {(const uint8_t*)line, (size_t)len};
  // As they come from the system both ends block, so nothing returns WOULD_BLOCK.
  std::Descriptor input = {.fd = ends[0]}, output = {.fd = ends[1]};
  auto written = std::write_all(&output, &pending);

  close(ends[1]);

  std::Heap heap = {};
  std::Vector<uint8_t> text = {};
  auto status = read_everything(&input, &heap, &text);
  bool right = written == std::OK && status == std::OK && text.len == 3 && *text.at(1) == '2';

  text.close(&heap);
  close(ends[0]);
  return !right;
}
