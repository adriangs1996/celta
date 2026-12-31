#undef NDEBUG
#include "jobs.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

static void transfer(std::Io* io, Channel* in, Channel* peer) {
  uint8_t byte = 0;
  Output out = {.space = {&byte, 1}};
  uint8_t x = 33;
  std::Bytes data = {&x, 1};
  auto sent = peer.write(data);

  assert(sent.status == std::OK && sent.count == 1);
  auto direct = echo_one(in, &out);

  assert(direct.status == std::OK && direct.count == 1 && byte == x);
  byte = 0;
  out.space = (std::Buffer){&byte, 1};
  auto job = io.async(echo_one, in, &out);

  sent = peer.write(data);
  assert(sent.status == std::OK && sent.count == 1);
  auto result = job.await();

  assert(result.status == direct.status && result.count == direct.count && byte == x);
  assert(job.cancel().count == direct.count);

  auto last = io.async(echo_one, in, &out);

  assert(!shutdown(peer.fd, SHUT_WR));
  assert(last.await().status == std::EOF_REACHED);
}

static void resume(Channel* in, Channel* peer) {
  uint8_t buf[512] = {};
  size_t pending = 0;
  ssize_t n;

  while ((n = send(in.fd, buf, sizeof buf, MSG_DONTWAIT)) > 0) {
    pending += (size_t)n;
  }

  assert(pending && (errno == EAGAIN || errno == EWOULDBLOCK));
  assert(write(peer.fd, "ab", 2) == 2);
  uint8_t byte;
  std::Buffer dst = {&byte, 1};

  assert(std::read_all(in, &dst) == std::OK && byte == 'a');
  std::Bytes part = {&byte, 1};

  assert(std::write_all(in, &part) == std::WOULD_BLOCK && part.len == 1 && part.data == &byte);
  while (pending) {
    n = read(peer.fd, buf, pending < sizeof buf ? pending : sizeof buf);
    assert(n > 0);
    pending -= (size_t)n;
  }

  assert(std::write_all(in, &part) == std::OK && !part.len);
  assert(read(peer.fd, &byte, 1) == 1 && byte == 'a');
  auto echo = in.read((std::Buffer){&byte, 1});

  assert(echo.status == std::OK && echo.count == 1);
  echo = in.write((std::Bytes){&byte, 1});
  assert(echo.status == std::OK && echo.count == 1);
  auto r = peer.read((std::Buffer){buf, sizeof buf});

  assert(r.status == std::OK && r.count == 1 && buf[0] == 'b');
}

int main(void) {
  int pair[2];

  assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
  Channel in = {.fd = pair[0]}, peer = {.fd = pair[1]};
  std::Heap heap = {};
  std::Threads<std::Heap> io = {.memory = &heap, .limit = 1};
  int flags = fcntl(in.fd, F_GETFL);

  assert(flags >= 0 && !fcntl(in.fd, F_SETFL, flags | O_NONBLOCK));
  resume(&in, &peer);
  assert(!fcntl(in.fd, F_SETFL, flags));
  transfer(&io, &in, &peer);
  uint8_t saved;
  Output buffered = {.space = {&saved, 1}};
  std::Bytes input = b"x";

  assert(std::write_all(&buffered, &input) == std::OK && !input.len);
  std::Bytes queued = {&saved, 1};

  assert(std::write_all(&peer, &queued) == std::IO_ERROR && peer.error == EPIPE);
  assert(queued.len == 1 && *queued.data == 'x');
  assert(!io.running && !close(in.fd) && !close(peer.fd));
  uint8_t byte;

  assert(in.read((std::Buffer){&byte, 1}).status == std::IO_ERROR && in.error == EBADF);
}
