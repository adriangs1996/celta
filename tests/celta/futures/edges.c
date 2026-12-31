#undef NDEBUG
#include <assert.h>
#include <std/task.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

// Holds one call until someone collects it.
namespace std {
  struct Task {
    Call call;
    bool stopped;
    unsigned char room[256];
  };
}

typedef struct {
  std::Task task;
  bool busy;
  size_t started, offloaded;
} Later;

impl std::Io for Later {
  std::Task* start(Self* self, const std::Call* call) {
    if (self.busy || call.args.len > sizeof self.task.room) {
      return nullptr;
    }

    assert(call.alignment <= alignof(max_align_t));
    self.busy = true;
    ++self.started;
    self.task = (std::Task){.call = *call};
    memcpy(self.task.room, call.args.data, call.args.len);
    return &self.task;
  }

  void finish(Self* self, std::Task* task, void* result) {
    assert(self.busy && task == &self.task);
    task.call.run(task.room, result);
    self.busy = false;
  }

  void stop(Self* self, std::Task* task) {
    assert(self.busy);
    task.stopped = true;
  }

  std::Status wait(Self* self, const std::Event* event) {
    return self.task.stopped && event.handle < 0 ? std::CANCELLED : std::OK;
  }

  void offload(Self* self, const std::Call* call, void* result) {
    ++self.offloaded;
    call.run(call.args.data, result);
  }
}

static int plus(int a, int b) {
  return a + b;
}

static int five(void) {
  return 5;
}

static double half(double x) {
  return x / 2;
}

typedef struct {
  long parts[4];
} Wide;

static Wide scale(Wide w, long by) {
  for (int i = 0; i < 4; ++i) {
    w.parts[i] *= by;
  }

  return w;
}

static int total(int count, ...) {
  va_list list;
  int sum = 0;

  va_start(list, count);
  for (int i = 0; i < count; ++i) {
    sum += (int)va_arg(list, double);
  }

  va_end(list);
  return sum;
}

static int first(int items[4]) {
  return items[0];
}

generic<T>
T larger(T a, T b) {
  return a > b ? a : b;
}

namespace shop {
  static int price(const char* name) {
    return (int)strlen(name);
  }

  generic<T>
  T same(T value) {
    return value;
  }
}

interface Shape {
  int area(const Self* self);
}

typedef struct {
  int side;
  int (*custom)(int, int);
} Square;

impl Shape for Square {
  int area(const Self* self) {
    return self.side * self.side;
  }
}

impl Square {
  std::Status grow(Self* self, int by) {
    self.side += by;
    return std::OK;
  }
}

generic<T>
typedef struct {
  T value;
} Box;

generic<T>
impl Box<T> {
  T swap(Self* self, T next) {
    T old = self.value;

    self.value = next;
    return old;
  }

  T keep(T value) {
    return value;
  }
}

generic<T>
static T kept_later(std::Io* io, T value) {
  auto job = io.async(Box<T>::keep, value);

  return job.await();
}

static std::Status patient(std::Io* io) {
  return std::sleep(io, 0);
}

// The executor is only known when someone calls this.
generic<S: Shape>
static int measure(std::Io* io, S* shape) {
  auto job = io.async(shape.area);

  defer {
    (void)job.cancel();
  }

  int direct = io.blocking(shape.area);

  return job.await() + direct;
}

static int on(std::Io* io) {
  Square square = {.side = 3, .custom = plus};
  Box<int> box = {7};
  int (*pointer)(int, int) = plus;
  int items[4] = {9};
  int calls = 0;

  auto sum = io.async(plus, ++calls, 'a');

  assert(sum.await() == 'a' + 1 && sum.await() == 'a' + 1 && calls == 1);
  assert(sum.cancel() == 'a' + 1);
  auto none = io.async(five);

  assert(none.await() == 5);
  auto converted = io.async(half, 5);

  assert(converted.await() == 2.5);
  auto wide = io.async(scale, (Wide){{1, 2, 3, 4}}, 3);

  assert(wide.await().parts[3] == 12);
  auto many = io.async(total, 2, 1.5f, 4.0);

  assert(many.await() == 5);
  auto array = io.async(first, items);

  items[0] = 10;
  assert(array.await() >= 9);
  auto deduced = io.async(larger, 2.5, 1.5);

  assert(deduced.await() == 2.5);
  auto named = io.async(shop::price, "four");

  assert(named.await() == 4);
  auto both = io.async(shop::same, 'x');

  assert(both.await() == 'x');
  auto indirect = io.async(pointer, 2, 3);

  assert(indirect.await() == 5);
  auto field = io.async(square.custom, 4, 5);

  assert(field.await() == 9);
  auto method = io.async(square.grow, 1);

  assert(method.await() == std::OK && square.side == 4);
  auto swapped = io.async(box.swap, 8);

  assert(swapped.await() == 7 && box.value == 8);
  auto typed = io.async(Box<int>::keep, 6);

  assert(typed.await() == 6 && kept_later(io, 2.5) == 2.5);
  auto library = io.async(abs, -3);

  assert(library.await() == 3);
  auto nested = io.async(plus, io.blocking(five), io.blocking(plus, 1, 2));

  assert(nested.await() == 8);
  return measure(io, &square);
}

int main(void) {
  Later later = {};
  std::Direct direct = {};

  assert(on(&direct) == 32);
  assert(on(&later) == 32);
  assert(later.started == 18 && later.offloaded == 3 && !later.busy);

  std::Future<int, Later> kept;

  assert(later.concurrent(&kept, plus, 1, 2) == std::OK);
  auto waiting = later.async(plus, 3, 4);

  assert(waiting.await() == 7 && later.busy);
  std::Future<int, Later> refused;

  assert(later.concurrent(&refused, plus, 1, 2) == std::FULL);
  assert(kept.await() == 3 && !later.busy);
  std::Future<int, std::Direct> never;

  assert(direct.concurrent(&never, plus, 1, 2) == std::FULL);

  auto stopped = later.async(patient, &later);

  assert(stopped.cancel() == std::CANCELLED);
}
