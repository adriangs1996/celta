#undef NDEBUG
#include "../src/std/prepare.h"
#include <assert.h>
#include <sys/socket.h>
#include <unistd.h>

static int reject_flags(int fd, int cmd, ...) {
  if (cmd == F_GETFL) {
    errno = EACCES;
    return -1;
  }

  return fcntl(fd, cmd);
}

static void transfer(std::Descriptor* reader, std::Descriptor* writer) {
  uint8_t x = 33, y = 0;
  std::Buffer dst = {&y, 1};

  assert(reader.read(dst).status == std::WOULD_BLOCK);
  auto w = writer.write((std::Bytes){&x, 1});
  auto r = reader.read(dst);

  assert(w.status == std::OK && w.count == 1 && r.status == std::OK && r.count == 1 && y == x);
}

int main(void) {
  int fds[2];

  assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, fds));
  std::Descriptor a = {.fd = fds[0]}, b = {.fd = fds[1]};
  int flags = fcntl(a.fd, F_GETFL);

  assert(flags >= 0);
  assert(a.prepare() == std::OK);
  assert(a.prepare() == std::OK);
  assert(fcntl(a.fd, F_GETFL) == (flags | O_NONBLOCK));
  assert(fcntl(a.fd, F_GETFD) & FD_CLOEXEC);
  assert(std::prepare_with(&a, reject_flags) == std::IO_ERROR);
  assert(a.step == std::NONBLOCK && a.error == EACCES);
  int writer_fd_flags = fcntl(b.fd, F_GETFD);

  assert(writer_fd_flags >= 0 && !(fcntl(b.fd, F_GETFL) & O_NONBLOCK));
  transfer(&a, &b);
  // Darwin cambia bits internos de F_GETFL en la primera escritura.
  assert(fcntl(a.fd, F_GETFL) & O_NONBLOCK);
  assert(!(fcntl(b.fd, F_GETFL) & O_NONBLOCK));
  assert(fcntl(b.fd, F_GETFD) == writer_fd_flags);
  assert(!close(b.fd));
  uint8_t byte;

  assert(a.read((std::Buffer){&byte, 1}).status == std::EOF_REACHED);
  assert(!close(a.fd));
  assert(a.prepare() == std::IO_ERROR && a.error == EBADF);
  assert(a.step == std::CLOEXEC);
  assert(a.read((std::Buffer){}).status == std::OK);
  assert(a.write((std::Bytes){&byte, 1}).status == std::IO_ERROR);
  assert(a.step == std::WRITE && a.error == EBADF);
}
