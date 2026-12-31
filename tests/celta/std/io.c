#undef NDEBUG
#include <assert.h>
#include <std/binary.h>
#include <std/descriptor.h>
#include <std/memory.h>
#include <std/queue.h>
#include <std/shared_memory.h>
#include <std/text.h>
#include <std/utf8.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct {
  size_t count;
} Broken;

impl std::Writer for Broken {
  std::IOResult write(Self* self, std::Bytes bytes) {
    (void)bytes;
    return (std::IOResult){self.count, std::OK};
  }
}

static void io(void) {
  int pair[2];

  assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
  std::Descriptor in = {.fd = pair[0], .socket = true};
  std::Descriptor out = {.fd = pair[1], .socket = true};

  assert(in.prepare() == std::OK && out.prepare() == std::OK);
  uid_t uid;

  assert(!in.peer(&uid) && uid == geteuid());
  uint8_t bytes[] = {7, 42}, result[2] = {};
  std::Bytes pending = {bytes, 1};
  std::Buffer dst = {result, 2};
  Broken broken = {};

  assert(std::write_all(&broken, &pending) == std::IO_ERROR);
  broken.count = 2;
  assert(std::write_all(&broken, &pending) == std::IO_ERROR && pending.len == 1);
  assert(std::write_all(&out, &pending) == std::OK && !pending.len);
  assert(std::read_all(&in, &dst) == std::WOULD_BLOCK && dst.len == 1);
  assert(result[0] == 7 && dst.data == &result[1]);
  pending = (std::Bytes){&bytes[1], 1};
  assert(std::write_all(&out, &pending) == std::OK);
  assert(std::read_all(&in, &dst) == std::OK && !dst.len && result[1] == 42);
  assert(!close(pair[0]) && !close(pair[1]));
}

static void data(void) {
  uint8_t input[] = {'4', '2', ':', 0xc3, 0xa9};
  std::Bytes all = {input, 5}, part = {}, delimiter = {&input[2], 1};
  size_t cursor = 0, at = 0;

  assert(std::text_find(all, delimiter, &at) && at == 2);
  assert(std::text_split(all, delimiter, &cursor, &part));
  uint64_t n;
  int64_t i;

  assert(std::parse_uint(part, 10, 42, &n) && n == 42);
  assert(std::parse_int(part, -42, 42, &i) && i == 42);
  assert(std::text_split(all, delimiter, &cursor, &part) && cursor == SIZE_MAX);
  assert(std::utf8_valid(part));
  std::Bytes prefix;

  assert(std::utf8_prefix(all, 4, &prefix) == std::FULL && prefix.len == 3);
  assert(std::read_le(&prefix, 2, &n) && n == 0x3234);
  assert(std::text_equal(prefix, delimiter));
  assert(!std::take_bytes(&prefix, 2, &all) && prefix.len == 1 && all.len == 5);
  uint32_t cp;

  assert(std::utf8_next(&part, &cp) && cp == 0xe9 && !part.len);
  std::memory_erase(input, sizeof(input));
  assert(!input[0] && !input[4]);
}

static void resources(void) {
  std::System sys = {};
  uint64_t ns, nonce;
  int64_t wall;

  assert(sys.monotonic_ns(&ns) == std::OK && sys.wall_ms(&wall) == std::OK);
  std::Buffer random = {(uint8_t*)&nonce, sizeof(nonce)};

  assert(sys.fill(random) == std::OK);
  std::SharedName name = {};
  int n = snprintf(name.text, sizeof(name.text), "/celta-%016llx", (unsigned long long)nonce);

  assert(n == 23);
  std::SharedMemory shared = {};

  assert(!shared.init(name, 16));
  *shared.bytes.at(0) = 42;
  int fd;

  assert(!std::shared_open(name, &fd));
  uint8_t value;

  assert(!std::shared_read(fd, 0, (std::Buffer){&value, 1}) && value == 42);
  assert(!close(fd) && !shared.close());

  std::Queue<int> q = {};
  int slots[2], item;
  std::Span<int> ring = {slots, 2};

  assert(q.init(ring) == std::OK);
  std::Wakeup wake = {};

  assert(!wake.init());
  assert(q.push(1) && q.push(2) && !q.push(3));
  assert(!wake.notify() && !wake.drain());
  assert(q.pop(&item) && item == 1 && q.pop(&item) && item == 2 && !q.pop(&item));
  assert(!wake.close());
}

int main(void) {
  data();
  io();
  resources();
}
