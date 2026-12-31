#undef NDEBUG
#include "../src/std/entropy.h"
#include <assert.h>
#include <std/io.h>
#include <string.h>

static std::IOResult echo_one(std::Reader* reader, std::Writer* writer) {
  uint8_t byte;
  auto r = reader.read((std::Buffer){&byte, 1});
  if (r.status != std::OK) {
    return r;
  }

  assert(r.count == 1);
  return writer.write((std::Bytes){&byte, 1});
}

typedef struct {
  uint8_t byte;
  bool done;
  std::Status end;
} Source;

typedef struct {
  uint8_t byte;
  bool full;
} Sink;

impl std::Reader for Source {
  std::IOResult read(Self* in, std::Buffer dst) {
    if (!dst.len) {
      return (std::IOResult){0, std::OK};
    }

    if (in.done) {
      return (std::IOResult){0, in.end};
    }

    *dst.data = in.byte;
    in.done = true;
    return (std::IOResult){1, std::OK};
  }
}

impl std::Writer for Sink {
  std::IOResult write(Self* out, std::Bytes src) {
    if (!src.len) {
      return (std::IOResult){0, std::OK};
    }

    if (out.full) {
      return (std::IOResult){0, std::FULL};
    }

    out.byte = *src.data;
    out.full = true;
    return (std::IOResult){1, std::OK};
  }
}

typedef struct {
  Source in;
  Sink out;
} Channel;

impl std::Reader for Channel {
  std::IOResult read(Self* channel, std::Buffer dst) {
    return channel.in.read(dst);
  }
}

impl std::Writer for Channel {
  std::IOResult write(Self* channel, std::Bytes src) {
    return channel.out.write(src);
  }
}

typedef struct {
  uint8_t bytes[2];
  size_t pending;
  bool failed;
} Deferred;

impl std::Writer for Deferred {
  std::IOResult write(Self* out, std::Bytes src) {
    if (!src.len) {
      return (std::IOResult){0, std::OK};
    }

    if (out.failed) {
      return (std::IOResult){0, std::IO_ERROR};
    }

    if (out.pending) {
      return (std::IOResult){0, std::WOULD_BLOCK};
    }

    out.pending = src.len < sizeof out.bytes ? src.len : sizeof out.bytes;
    memcpy(out.bytes, src.data, out.pending);
    return (std::IOResult){out.pending, std::OK};
  }
}

static std::Status drain(Deferred* out, std::Buffer* space) {
  if (out.failed || space.len < out.pending) {
    out.failed = true;
    return std::IO_ERROR;
  }

  if (out.pending) {
    memcpy(space.data, out.bytes, out.pending);
    assert(space.slice(out.pending, space.len - out.pending, space) == std::OK);
    out.pending = 0;
  }

  return std::OK;
}

typedef struct {
  size_t calls;
  bool invalid;
  std::IOResult result;
} Probe;

impl std::Reader for Probe {
  std::IOResult read(Self* self, std::Buffer b) {
    ++self.calls;
    *b.data = 3;
    return self.invalid && b.len == 1 ? self.result : (std::IOResult){1, std::OK};
  }
}

impl std::Writer for Probe {
  std::IOResult write(Self* self, std::Bytes b) {
    ++self.calls;
    assert(*b.data == 3);
    return self.invalid && b.len == 1 ? self.result : (std::IOResult){1, std::OK};
  }
}

static void test_complete(void) {
  uint8_t bytes[2] = {};
  std::Buffer dst = {bytes, sizeof bytes};
  std::Bytes src = {bytes, sizeof bytes};
  Source in = {.byte = 7, .done = true, .end = std::WOULD_BLOCK};

  assert(std::read_all(&in, &dst) == std::WOULD_BLOCK && dst.data == bytes && dst.len == 2);
  in.done = false;
  assert(std::read_all(&in, &dst) == std::WOULD_BLOCK && dst.data == bytes + 1 && dst.len == 1);
  in.end = std::EOF_REACHED;
  assert(std::read_all(&in, &dst) == std::EOF_REACHED && dst.data == bytes + 1 && dst.len == 1);
  in = (Source){.byte = 8, .end = std::IO_ERROR};
  assert(std::read_all(&in, &dst) == std::OK && dst.data == bytes + 2 && !dst.len);
  assert(bytes[0] == 7 && bytes[1] == 8);
  Sink sink = {};

  assert(std::write_all(&sink, &src) == std::FULL && src.data == bytes + 1 && src.len == 1);
  assert(sink.byte == 7);

  Probe reader = {}, writer = {};

  dst = (std::Buffer){bytes, sizeof bytes};
  src = (std::Bytes){bytes, sizeof bytes};
  assert(std::read_all(&reader, &dst) == std::OK && !dst.len && dst.data == bytes + 2);
  assert(std::write_all(&writer, &src) == std::OK && !src.len && src.data == bytes + 2);
  assert(std::read_all(&reader, &dst) == std::OK && reader.calls == 2);
  assert(std::write_all(&writer, &src) == std::OK && writer.calls == 2);

  src = (std::Bytes){bytes, sizeof bytes};
  assert(std::advance_io(&src, writer.write(src)) == std::OK && src.data == bytes + 1);
  assert(std::advance_io(&src, (std::IOResult){0, std::WOULD_BLOCK}) == std::WOULD_BLOCK && src.len == 1);

  std::IOResult invalid[] = {{0, std::OK}, {SIZE_MAX, std::OK}, {1, std::EOF_REACHED}};

  for (size_t i = 0; i < sizeof invalid / sizeof *invalid; ++i) {
    Probe bad_in = {.invalid = true, .result = invalid[i]}, bad_out = bad_in;

    dst = (std::Buffer){bytes, sizeof bytes};
    src = (std::Bytes){bytes, sizeof bytes};
    assert(std::read_all(&bad_in, &dst) == std::IO_ERROR && dst.data == bytes + 1 && dst.len == 1);
    assert(std::write_all(&bad_out, &src) == std::IO_ERROR && src.data == bytes + 1 && src.len == 1);
  }
}

static void test_requests(std::Reader* reader, std::Writer* writer) {
  auto r = reader.read((std::Buffer){0});

  assert(r.status == std::OK && !r.count);
  r = writer.write((std::Bytes){0});
  assert(r.status == std::OK && !r.count);
  uint8_t bytes[2] = {0, 99};

  r = reader.read((std::Buffer){bytes, sizeof bytes});
  assert(r.status == std::OK && r.count == 1 && bytes[0] == 42 && bytes[1] == 99);
  r = reader.read((std::Buffer){bytes, sizeof bytes});
  assert(r.status == std::EOF_REACHED && !r.count);
}

static void test_deferred(void) {
  Deferred queue = {0};
  uint8_t input[] = {1, 2, 3};
  uint8_t output[3] = {0};
  std::Bytes rest = {input, sizeof input};
  std::Buffer space = {output, sizeof output};

  assert(std::write_all(&queue, &rest) == std::WOULD_BLOCK && rest.data == input + 2 && rest.len == 1);
  input[0] = 9;
  assert(std::write_all(&queue, &rest) == std::WOULD_BLOCK && rest.len == 1);
  assert(!output[0] && drain(&queue, &space) == std::OK);
  assert(std::write_all(&queue, &rest) == std::OK && !rest.len);
  input[2] = 9;
  assert(drain(&queue, &space) == std::OK && !space.len);
  assert(memcmp(output, (uint8_t[]){1, 2, 3}, sizeof output) == 0);

  rest = (std::Bytes){input, sizeof input};
  assert(std::write_all(&queue, &rest) == std::WOULD_BLOCK && rest.data == input + 2 && rest.len == 1);
  assert(drain(&queue, &space) == std::IO_ERROR && queue.pending == 2);
  std::Bytes empty = {0};

  assert(std::write_all(&queue, &empty) == std::OK);
  assert(std::write_all(&queue, &rest) == std::IO_ERROR && rest.len == 1);
}

typedef struct {
  uint64_t tick;
  int64_t wall;
} Fake;

impl std::Clock for Fake {
  std::Status monotonic_ns(Self* f, uint64_t* ns) {
    *ns = ++f.tick;
    return std::OK;
  }

  std::Status wall_ms(Self* f, int64_t* ms) {
    *ms = --f.wall;
    return std::OK;
  }
}

impl std::Random for Fake {
  std::Status fill(Self* f, std::Buffer dst) {
    memset(dst.data, (int)f.tick, dst.len);
    return std::OK;
  }
}

static bool expired(std::Clock* clock, uint64_t deadline, int64_t* wall) {
  uint64_t tick;

  assert(clock.monotonic_ns(&tick) == std::OK && clock.wall_ms(wall) == std::OK);
  return tick >= deadline;
}

static size_t step;

static ssize_t partial(void* data, size_t n) {
  if (!step++) {
    errno = EINTR;
    return -1;
  }

  if (step < 4) {
    assert(n && n <= 256);
    *(unsigned char*)data = 42;
    return 1;
  }

  if (step == 4) {
    return 0;
  }

  errno = EACCES;
  return -1;
}

static void random_bytes(std::Random* random, std::Buffer dst) {
  assert(random.fill(dst) == std::OK);
}

static void system_effects(void) {
  Fake fake = {0, 10};
  std::System system = {};
  int64_t a, b;

  assert(!expired(&fake, 2, &a) && expired(&fake, 2, &b) && b < a);
  assert(expired(&system, 0, &a));
  uint8_t bytes[257];
  std::Buffer dst = {bytes, sizeof bytes};

  random_bytes(&system, dst);
  random_bytes(&fake, dst);
  assert(bytes[0] == 2 && bytes[256] == 2);
  assert(std::fill_random(&system, (std::Buffer){bytes, 2}, partial) == std::OK);
  assert(bytes[0] == 42 && bytes[1] == 42);
  assert(std::fill_random(&system, dst, partial) == std::IO_ERROR && system.error == EIO);
  assert(std::fill_random(&system, dst, partial) == std::IO_ERROR && system.error == EACCES);
}

int main(void) {
  system_effects();
  test_deferred();
  test_complete();
  Source source = {.byte = 42, .end = std::EOF_REACHED};
  Sink sink = {0};

  test_requests(&source, &sink);
  assert(!sink.full);
  source.done = false;
  auto r = echo_one(&source, &sink);

  assert(r.status == std::OK && r.count == 1 && sink.byte == 42);
  r = echo_one(&source, &sink);
  assert(r.status == std::EOF_REACHED && !r.count);

  Channel channel = {.in = {.byte = 17, .end = std::IO_ERROR}};

  r = echo_one(&channel, &channel);
  assert(r.status == std::OK && r.count == 1 && channel.out.byte == 17);
  r = echo_one(&channel, &channel);
  assert(r.status == std::IO_ERROR && !r.count);
  source = (Source){.byte = 23, .end = std::EOF_REACHED};
  r = echo_one(&source, &channel);
  assert(r.status == std::FULL && !r.count && channel.out.byte == 17);
}
