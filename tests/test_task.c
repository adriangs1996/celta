#define _DEFAULT_SOURCE
#undef NDEBUG
#include <assert.h>
#include <fcntl.h>
#include <std/descriptor.h>
#include <std/loop.h>
#include <std/queue.h>
#include <std/task.h>
#include <std/threads.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>
#ifdef CELTA_TEST_FAILURES
#include <std/testing.h>
#endif

typedef struct {
  std::Descriptor in, out;
  int feed, drain;
} Pipes;

static Pipes open_pipes(void) {
  int a[2], b[2];

  assert(!pipe(a) && !pipe(b));
  Pipes p = {{.fd = a[0]}, {.fd = b[1]}, a[1], b[0]};

  assert(p.in.prepare() == std::OK && p.out.prepare() == std::OK);
  return p;
}

static void close_pipes(Pipes* p) {
  assert(!close(p.in.fd) && !close(p.out.fd) && !close(p.feed) && !close(p.drain));
}

// No sabe qué es Io.
static std::Status copy(std::Reader* in, std::Writer* out, size_t count) {
  uint8_t bytes[8];

  assert(count <= sizeof bytes);
  std::Buffer space = {bytes, count};
  auto status = std::read_all(in, &space);
  if (status != std::OK) {
    return status;
  }

  std::Bytes data = {bytes, count};

  return std::write_all(out, &data);
}

typedef struct {
  alignas(128) long value;
} Aligned;

static Aligned add_one(Aligned x) {
  assert((uintptr_t)&x % 128 == 0);
  return (Aligned){x.value + 1};
}

// Insiste aunque le digan que pare.
static int stubborn(std::Io* io) {
  int stops = 0;

  for (int i = 0; i < 3; ++i) {
    stops += std::sleep(io, UINT64_MAX) == std::CANCELLED;
  }

  return stops;
}

static std::Status endless(std::Reader* in) {
  for (;;) {
    uint8_t byte;
    auto got = in.read((std::Buffer){&byte, 1});
    if (got.status != std::OK) {
      return got.status;
    }
  }
}

typedef struct {
  int fd;
} Zeros;

impl std::Reader for Zeros {
  std::IOResult read(Self* self, std::Buffer dst) {
    (void)self;
    memset(dst.data, 0, dst.len);
    return (std::IOResult){dst.len, std::OK};
  }
}

impl std::Pollable for Zeros {
  int handle(const Self* self) {
    return self.fd;
  }
}

static std::Status meet(std::Io* io, std::Wakeup* mine, const std::Wakeup* other) {
  assert(!other.notify());
  return std::readable(io, mine);
}

static void in_place(std::Io* io) {
  Pipes p = open_pipes();
  auto from = std::stream(io, &p.in);
  auto to = std::stream(io, &p.out);
  char got[4];

  assert(write(p.feed, "abcd", 4) == 4);
  auto job = io.async(copy, &from, &to, 4);

  assert(job.await() == std::OK && job.await() == std::OK);
  assert(read(p.drain, got, 4) == 4 && !memcmp(got, "abcd", 4));

  auto aligned = io.async(add_one, (Aligned){41});

  assert(aligned.await().value == 42);

  // El disco no tiene descriptor que esperar.
  char path[] = "/tmp/celta-task-XXXXXX";
  std::Descriptor file = {.fd = mkstemp(path)};

  assert(file.fd >= 0 && !unlink(path) && file.prepare() == std::OK && file.disk && file.handle() == -1);
  assert(std::readable(io, &file) == std::OK);
  auto disk = std::stream(io, &file);
  std::Bytes text = b"disk";

  assert(std::write_all(&disk, &text) == std::OK && !lseek(file.fd, 0, SEEK_SET));
  assert(copy(&disk, &to, 4) == std::OK);
  assert(read(p.drain, got, 4) == 4 && !memcmp(got, "disk", 4));
  assert(!close(file.fd));

  // Un Io que pone límite a otro.
  auto limited = (std::Deadline<typeof(*io)>){.io = io, .at = std::after(5000000)};
  auto slow = std::stream(&limited, &p.in);

  assert(copy(&slow, &to, 4) == std::TIMED_OUT);
  assert(std::sleep(&limited, 0) == std::TIMED_OUT);
  assert(write(p.feed, "late", 4) == 4 && copy(&from, &to, 4) == std::OK);
  close_pipes(&p);
}

static void concurrent(std::Io* io) {
  Pipes p = open_pipes();
  auto from = std::stream(io, &p.in);
  auto to = std::stream(io, &p.out);
  char got[4];
  auto job = io.async(copy, &from, &to, 4);

  assert(std::sleep(io, 1000000) == std::OK && write(p.feed, "ab", 2) == 2);
  assert(std::sleep(io, 1000000) == std::OK && write(p.feed, "cd", 2) == 2);
  assert(job.await() == std::OK && read(p.drain, got, 4) == 4 && !memcmp(got, "abcd", 4));

  auto blocked = io.async(copy, &from, &to, 4);

  assert(std::sleep(io, 1000000) == std::OK && blocked.cancel() == std::CANCELLED);
  auto repeated = io.async(stubborn, io);

  assert(repeated.cancel() == 3);

  // Los datos que no se acaban también dejan parar.
  Zeros zeros = {p.in.fd};
  auto forever = std::stream(io, &zeros);
  auto reading = io.async(endless, &forever);

  assert(std::sleep(io, 1000000) == std::OK && reading.cancel() == std::CANCELLED);

  std::Wakeup left, right;

  assert(!left.init() && !right.init());
  std::Future<std::Status, typeof(*io)> first, second;

  assert(io.concurrent(&first, meet, io, &left, &right) == std::OK);
  assert(io.concurrent(&second, meet, io, &right, &left) == std::OK);
  assert(first.await() == std::OK && second.await() == std::OK);
  assert(!left.close() && !right.close());
  close_pipes(&p);
}

static int slow(int ms) {
  usleep((useconds_t)ms * 1000);
  return ms;
}

static int slow_task(std::Io* io, int ms) {
  return io.blocking(slow, ms);
}

static int ticks(std::Io* io, const bool* stop) {
  int count = 0;

  while (!*stop) {
    assert(std::sleep(io, 1000000) == std::OK);
    ++count;
  }

  return count;
}

static int depth(int n) {
  volatile char page[512];

  page[0] = (char)n;
  return n ? depth(n - 1) + (page[0] == (char)n) : 0;
}

static int family(std::Io* io, int n) {
  if (!n) {
    return 1;
  }

  auto left = io.async(family, io, n - 1);
  auto right = io.async(family, io, n - 1);

  return left.await() + right.await();
}

static void looping(std::Loop<std::Heap>* io) {
  // Una llamada que bloquea no para a las demás.
  bool stop = false;
  auto clock = io.async(ticks, io, &stop);
  std::Future<int, std::Loop<std::Heap>> jobs[6];
  uint64_t begin = std::after(0);

  for (int i = 0; i < 6; ++i) {
    assert(io.concurrent(&jobs[i], slow_task, io, 40) == std::OK);
  }

  for (int i = 0; i < 6; ++i) {
    assert(jobs[i].await() == 40);
  }

  // Cuatro auxiliares hacen seis esperas en dos tandas.
  assert(std::after(0) - begin < 200000000);
  stop = true;
  assert(clock.await() >= 5);

  // Linux rechaza más descriptores que el límite del proceso. Ninguna tarea se cuelga.
  struct rlimit limit;

  assert(!getrlimit(RLIMIT_NOFILE, &limit));
  assert(!setrlimit(RLIMIT_NOFILE, &(struct rlimit){32, limit.rlim_max}));
  int ends[2];

  assert(!pipe(ends));
  std::Descriptor quiet = {.fd = ends[0]};

  assert(quiet.prepare() == std::OK);
  std::Future<std::Status, std::Loop<std::Heap>> crowd[40];

  for (int i = 0; i < 40; ++i) {
    crowd[i] = io.async(std::readable, io, &quiet);
  }

  assert(std::sleep(io, 1000000) == std::OK && write(ends[1], "x", 1) == 1);
  for (int i = 0; i < 40; ++i) {
    auto status = crowd[i].await();

    assert(status == std::OK || status == std::IO_ERROR);
  }

  assert(!setrlimit(RLIMIT_NOFILE, &limit) && !close(ends[0]) && !close(ends[1]));

  auto deep = io.async(depth, 300);

  assert(deep.await() == 300);
  assert(family(io, 8) == 256);
}

static int ten(void) {
  return 10;
}

int main(void) {
  std::Heap heap = {};
  std::Direct direct = {};
  std::Threads<std::Heap> threads = {.memory = &heap, .limit = 4};

  std::Loop<std::Heap> loop = {.memory = &heap};

  assert(std::sleep(&loop, 1000) == std::OK);
  for (int i = 0; i < 2; ++i) {
    in_place(&loop);
    concurrent(&loop);
    looping(&loop);
    loop.close();
  }

  in_place(&direct);
  in_place(&threads);
  concurrent(&threads);
  assert(!threads.running);

  std::Threads<std::Heap> none = {.memory = &heap};
  std::Future<int, std::Threads<std::Heap>> job;

  assert(none.concurrent(&job, ten) == std::FULL && !none.running);
  auto fallback = none.async(ten);

  assert(fallback.await() == 10);

#ifdef CELTA_TEST_FAILURES
  std::Failing<std::Heap> failing;

  failing.init(&heap, 0);
  std::Threads<std::Failing<std::Heap>> poor = {.memory = &failing, .limit = 4};
  auto saved = poor.async(ten);

  assert(saved.await() == 10 && failing.attempts == 1 && !poor.running);

  std::Tracking<std::Heap> tracking = {.backing = &heap};
  std::Failing<std::Tracking<std::Heap>> scarce;

  for (size_t i = 0; i < 4; ++i) {
    scarce.init(&tracking, i);
    std::Loop<std::Failing<std::Tracking<std::Heap>>> tight = {.memory = &scarce};
    auto kept = tight.async(ten);

    assert(std::sleep(&tight, 0) == std::OK && tight.blocking(ten) == 10 && kept.await() == 10);
    tight.close();
    assert(tracking.check() == std::OK);
  }

  tracking.reset();

  // Parar copy en cada una de sus esperas.
  Pipes p = open_pipes();
  std::Interrupting<std::Direct> cut;

  cut.init(&direct, 0);
  auto from = std::stream(&cut, &p.in);
  auto to = std::stream(&cut, &p.out);

  assert(copy(&from, &to, 4) == std::CANCELLED && cut.waits == 1);
  cut.init(&direct, SIZE_MAX);
  assert(write(p.feed, "abcd", 4) == 4 && copy(&from, &to, 4) == std::OK && !cut.waits);
  close_pipes(&p);
#endif
}
