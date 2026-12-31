#undef NDEBUG
#include <assert.h>
#include <std/memory.h>
#include <string.h>
#ifdef CELTA_TEST_FAILURES
#include <std/testing.h>

static int expired_chunk(const char* mode) {
  std::Heap heap = {};
  std::Tracking<std::Heap> tracking = {.backing = &heap};
  bool resize = !strcmp(mode, "resize-read");
  auto chunk = tracking.alloc(resize ? 9 : 1, 1);

  assert(chunk.data);
  volatile unsigned char* p = chunk.data;

  if (resize) {
    assert(tracking.resize(&chunk, 32));
    p += 8;
  }

  tracking.free(&chunk);
  assert(tracking.check() == std::OK);
  if (!strcmp(mode, "free-write")) {
    *p = 1;
  } else {
    (void)*p;
  }

  tracking.reset();
  return 0;
}
#endif

int main(int argc, char** argv) {
  assert(argc == 2);
#ifdef CELTA_TEST_FAILURES
  if (!strncmp(argv[1], "free-", 5) || !strcmp(argv[1], "resize-read")) {
    return expired_chunk(argv[1]);
  }
#endif
  std::VirtualArena arena = {};

  assert(arena.init(4096) == std::OK);
  auto mark = arena.mark();
  auto chunk = arena.alloc(24, 8);

  assert(chunk.data);
  volatile unsigned char* p = chunk.data;

  if (!strcmp(argv[1], "rewind")) {
    assert(arena.rewind(mark) == std::OK);
  } else if (!strcmp(argv[1], "reset")) {
    arena.reset();
  } else {
    assert(!strcmp(argv[1], "shrink"));
    assert(arena.resize(&chunk, 5));
    p += 8;
  }

  return *p;
}
