#include <std/descriptor.h>
#include <std/hash_map.h>
#include <std/io.h>
#include <std/task.h>
#include <std/vector.h>

int add(int, int);

void invalid_task(std::Direct* io) {
  (void)io.async(add, 1, (std::Bytes){}); // expected-error {{incompatible type}}
  (void)io.async(add, 1);                 // expected-error {{too few arguments}}
}

typedef struct {
  int value;
} Fake;

int test(Fake* f, std::Vector<int>* v, std::HashMap<uint32_t, int>* m) {
  v.reserve(f, 1); // expected-error {{does not implement std::Allocator required by reserve}}
  m.put(f, 1, 2);  // expected-error {{does not implement std::Allocator required by put}}
  std::HashMap<Fake, int> keys = {};

  keys.clear(); // expected-error {{does not implement std::Key required by clear}}
  return 0;
}

void discard_write(std::Writer* writer) {
  writer.write((std::Bytes){}); // expected-warning {{ignoring return value}}
}

void discard(std::Descriptor* out, std::Heap* heap, std::Vector<int>* v) {
  v.push(heap, 1); // expected-warning {{ignoring return value}}
  discard_write(out);
}

void reset(std::Allocator* a) {
  a.reset(); // expected-error {{is not an operation of the declared interfaces}}
}

impl std::Reader for Fake {
  std::IOResult read(Self* self, std::Bytes data) { // expected-error {{signature mismatch for std::Reader.read}}
    return (std::IOResult){};
  }
}

impl std::Writer for Fake {
  std::IOResult write(Self* self, std::Buffer data) { // expected-error {{signature mismatch for std::Writer.write}}
    return (std::IOResult){};
  }
}

impl std::Allocator for Fake {
  std::MemoryChunk alloc(Self* self, size_t n, size_t a) {
    return (std::MemoryChunk){};
  }

  bool resize(Self* self, std::MemoryChunk chunk, size_t n) { // expected-error {{signature mismatch for std::Allocator.resize}}
    return false;
  }
}

impl std::Allocator for Fake {
  void free(Self* self, std::MemoryChunk chunk) {} // expected-error {{signature mismatch for std::Allocator.free}}
}

impl std::Io for Fake {
  void start(Self* self, const std::Call* call) {} // expected-error {{signature mismatch for std::Io.start}}
}

impl std::Io for Fake {
  void wait(Self* self, const std::Event* event) {} // expected-error {{signature mismatch for std::Io.wait}}
}

impl std::Io for Fake {
  int stop(Self* self, std::Task* task) { // expected-error {{signature mismatch for std::Io.stop}}
    return 0;
  }
}
