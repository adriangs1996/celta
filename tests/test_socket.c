#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <std/descriptor.h>
#include <sys/socket.h>
#include <unistd.h>

static void check(std::Descriptor* ch, int peer) {
  uid_t uid;

  assert(!ch.peer(&uid) && uid == geteuid());
  uint8_t byte = 0;
  std::Buffer dst = {&byte, 1};

  assert(ch.read(dst).status == std::WOULD_BLOCK);
  assert(ch.error == EAGAIN || ch.error == EWOULDBLOCK);
  assert(write(peer, "a", 1) == 1 && !close(peer));
  auto r = ch.read(dst);

  assert(r.status == std::OK && r.count == 1 && byte == 'a');
  assert(ch.read(dst).status == std::EOF_REACHED);
  auto w = ch.write((std::Bytes){&byte, 1});

  assert(w.status == std::IO_ERROR && !w.count && (ch.error == EPIPE || ch.error == ECONNRESET));
}

int main(void) {
  int pair[2];

  assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
  std::Descriptor ch = {.fd = pair[0], .socket = true};

  assert(ch.prepare() == std::OK);
  check(&ch, pair[1]);
  assert(!close(ch.fd));
  uid_t uid = 71;

  assert(ch.peer(&uid) == EBADF && uid == 71);
}
