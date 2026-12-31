#undef NDEBUG
#include "contexts.h"
#include <assert.h>
#include <fcntl.h>
#include <std/binary.h>
#include <std/descriptor.h>
#include <std/queue.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct {
  uint8_t bytes[2];
} Packet;

typedef struct {
  std::Queue<Packet> queue;
  std::Wakeup wake;
  Packet slot;
} Mailbox;

static std::Status produce(std::System* random, Mailbox* mail) {
  Packet packet;
  auto status = random.fill((std::Buffer){packet.bytes, sizeof packet.bytes});
  if (status != std::OK) {
    return status;
  }

  if (!mail.queue.push(packet)) {
    return std::FULL;
  }

  memset(&packet, 0, sizeof packet);
  return mail.wake.notify() ? std::IO_ERROR : std::OK;
}

typedef struct {
  std::Descriptor socket;
  uint8_t bytes[2];
  std::Buffer input;
  std::Bytes output;
  size_t available;
} Session;

impl std::Writer for Session {
  std::IOResult write(Self* s, std::Bytes part) {
    if (part.len && !s.available) {
      return (std::IOResult){0, std::WOULD_BLOCK};
    }

    if (part.len > s.available) {
      part.len = s.available;
    }

    auto r = s.socket.write(part);

    s.available -= r.count;
    return r;
  }
}

static std::Status receive(std::Descriptor* reader, Session* s, uint64_t* field) {
  if (!s.input.len) {
    s.input = (std::Buffer){s.bytes, sizeof s.bytes};
  }

  auto status = std::read_all(reader, &s.input);
  if (status != std::OK) {
    return status;
  }

  std::Bytes complete = {s.bytes, sizeof s.bytes};

  return std::read_le(&complete, 2, field) ? std::OK : std::IO_ERROR;
}

generic<I: std::Io>
static void run(I* io, std::Clock* clock) {
  int pair[2];

  assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, pair));
  Session s = {.socket = {.fd = pair[0], .socket = true}};

  assert(s.socket.prepare() == std::OK);
  uid_t uid;

  assert(!s.socket.peer(&uid) && uid == geteuid());

  uint64_t value = 99;

  assert(write(pair[1], "\x34", 1) == 1);
  assert(receive(&s.socket, &s, &value) == std::WOULD_BLOCK && value == 99);
  assert(s.input.len == 1 && s.bytes[0] == 0x34);
  assert(write(pair[1], "\x12\x78\x56", 3) == 3);
  assert(receive(&s.socket, &s, &value) == std::OK && value == 0x1234);

  Mailbox mail;
  std::Span<Packet> storage = {&mail.slot, 1};

  assert(mail.queue.init(storage) == std::OK);
  assert(!mail.wake.init());
  std::System system = {};
  Packet reply;

  assert(!mail.queue.pop(&reply));

  uint64_t start, now;

  assert(clock.monotonic_ns(&start) == std::OK);
  std::Future<std::Status, I> job;

  assert(io.concurrent(&job, produce, &system, &mail) == std::OK);
  std::Deadline<I> limited = {.io = io, .at = std::after(2000000000)};

  assert(std::readable(&limited, &mail.wake) == std::OK);
  assert(!mail.wake.drain() && mail.queue.pop(&reply));
  assert(job.await() == std::OK);
  assert(clock.monotonic_ns(&now) == std::OK && now >= start);
  memcpy(s.bytes, reply.bytes, sizeof reply.bytes);
  s.output = (std::Bytes){s.bytes, sizeof s.bytes};
  assert(std::write_all(&s, &s.output) == std::WOULD_BLOCK && s.output.len == 2);
  s.available = 1;
  assert(std::write_all(&s, &s.output) == std::WOULD_BLOCK && s.output.len == 1);
  assert(*s.output.data == reply.bytes[1]);
  s.available = 1;
  assert(std::write_all(&s, &s.output) == std::OK && !s.output.len);

  uint64_t next = 0;
  auto read_next = io.async(receive, &s.socket, &s, &next);

  assert(read_next.await() == std::OK);
  assert(value == 0x1234 && next == 0x5678);
  assert(!shutdown(pair[0], SHUT_WR));
  uint8_t answer[2];

  assert(recv(pair[1], answer, 2, MSG_WAITALL) == 2 && !memcmp(answer, reply.bytes, 2));
  assert(!read(pair[1], answer, 2));
  assert(!close(pair[1]));
  assert(receive(&s.socket, &s, &value) == std::EOF_REACHED);
  assert(!mail.wake.close());
  assert(!close(pair[0]));
}

static int descriptors(void) {
  int count = 0;

  for (int i = 0; i < 4096; ++i) {
    count += fcntl(i, F_GETFD) >= 0;
  }

  return count;
}

int main(void) {
  std::Heap heap = {};
  std::Threads<std::Heap> io = {.memory = &heap, .limit = 2};
  std::System clock = {};
  int before = descriptors();

  for (int i = 0; i < 5; ++i) {
    run(&io, &clock);
    assert(descriptors() == before && !io.running);
  }
}
