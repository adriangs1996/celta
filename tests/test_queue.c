#undef NDEBUG
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <std/queue.h>

typedef std::Queue<uint32_t> Numbers;

enum {
  count = 1000000,
};

static void* send_values(void* arg) {
  Numbers* q = arg;

  for (uint32_t i = 0; i < count; ++i) {
    while (!q.push(i)) {
      sched_yield();
    }
  }

  return NULL;
}

int main(void) {
  static_assert(alignof(Numbers) == 64);
  static_assert(offsetof(Numbers, read) == 64 && offsetof(Numbers, slots) == 128);
  Numbers queue;
  uint32_t space[256];

  assert(queue.init((std::Span<uint32_t>){}) == std::INVALID_ARGUMENT);
  assert(queue.init((std::Span<uint32_t>){space, 0}) == std::INVALID_ARGUMENT);
  assert(queue.init((std::Span<uint32_t>){space, 3}) == std::INVALID_ARGUMENT);
  assert(queue.init((std::Span<uint32_t>){space, (size_t)1 << 32}) == std::TOO_LARGE);
  assert(queue.init((std::Span<uint32_t>){space, 1}) == std::OK);
  uint32_t n = 0;

  assert(queue.push(7) && !queue.push(8));
  assert(queue.pop(&n) && n == 7);
  assert(!queue.pop(&n));
  assert(queue.init((std::Span<uint32_t>){space, 256}) == std::OK);
  queue.read = UINT32_MAX - 100;
  queue.written = UINT32_MAX - 100;
  pthread_t writer;

  assert(!pthread_create(&writer, nullptr, send_values, &queue));
  for (uint32_t i = 0; i < count; ++i) {
    while (!queue.pop(&n)) {
      sched_yield();
    }

    assert(n == i);
  }

  assert(!pthread_join(writer, nullptr));
  assert(!queue.pop(&n));
}
