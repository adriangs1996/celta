#include "jobs.h"

std::IOResult echo_one(Channel* reader, Output* writer) {
  uint8_t byte;
  auto r = reader.read((std::Buffer){&byte, 1});
  if (r.status != std::OK) {
    return r;
  }

  return writer.write((std::Bytes){&byte, 1});
}
