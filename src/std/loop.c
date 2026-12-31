#define _GNU_SOURCE
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include "fiber.h"
#include "room.h"
#include "wait.h"
#include <errno.h>
#include <pthread.h>
#include <std/loop.h>
#include <std/queue.h>
#if __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
#include <sanitizer/common_interface_defs.h>
#endif
#if __has_feature(thread_sanitizer)
#include <sanitizer/tsan_interface.h>
#endif

namespace std {
  enum {
    HELPERS = 4,
    STACK_SIZE = 256 << 10,
    CHECK_EVERY = 64,
  };

  struct Task {
    Room room;
    Stack stack;
    void* pointer;
    // En la cola de listas o en la lista de las que esperan.
    Task *next, *previous;
    Task* joiner;
    Event event;
    Status outcome;
    bool waiting;
    bool stopped;
    bool done;
#if __has_feature(address_sanitizer)
    void* fake;
    const void* bottom;
    size_t extent;
#endif
#if __has_feature(thread_sanitizer)
    void* fiber;
#endif
  };

  typedef struct Job {
    const Call* call;
    void* result;
    Task* owner;
    struct Job* next;
  } Job;

  // Lo único que ven varios hilos. `lock` protege todo menos `wakeup`.
  typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t work;
    Wakeup wakeup;
    Job *first, *last;
    Job* finished;
    pthread_t threads[HELPERS];
    int count, idle, queued;
    bool closing;
    bool open;
  } Helpers;

  struct LoopState {
    MemoryChunk chunk;
    // Quien usa el bucle desde fuera de una tarea.
    Task root;
    Task* current;
    Task* left;
    Task *ready, *last;
    Task* waiting;
    size_t tasks;
    unsigned turns;
    // Capacidad para todas las tareas, la raíz y el aviso de los auxiliares.
    MemoryChunk polled;
    size_t capacity;
    Stack* spare;
    Helpers helpers;
  };
}

static thread_local std::LoopState* active;

namespace std {
  static void push(LoopState* s, Task* task) {
    task.next = nullptr;
    if (s.ready) {
      s.last.next = task;
    } else {
      s.ready = task;
    }

    s.last = task;
  }

  static void block(LoopState* s, Task* task) {
    task.waiting = true;
    task.previous = nullptr;
    task.next = s.waiting;
    if (s.waiting) {
      s.waiting.previous = task;
    }

    s.waiting = task;
  }

  static void unblock(LoopState* s, Task* task, Status outcome) {
    if (task.previous) {
      task.previous.next = task.next;
    } else {
      s.waiting = task.next;
    }

    if (task.next) {
      task.next.previous = task.previous;
    }

    task.waiting = false;
    task.outcome = outcome;
    push(s, task);
  }

  static void arrive(LoopState* s) {
    (void)s;
#if __has_feature(address_sanitizer)
    __sanitizer_finish_switch_fiber(s.current.fake, &s.left.bottom, &s.left.extent);
#endif
  }

  static void change(LoopState* s, Task* next) {
    Task* task = s.current;
    if (task == next) {
      return;
    }

    s.left = task;
    s.current = next;
    active = s;
#if __has_feature(address_sanitizer)
    __sanitizer_start_switch_fiber(task.done ? nullptr : &task.fake, next.bottom, next.extent);
#endif
#if __has_feature(thread_sanitizer)
    __tsan_switch_to_fiber(next.fiber, 0);
#endif
    stack_switch(&task.pointer, next.pointer);
    arrive(s);
  }

  // Un trabajo terminado despierta a quien lo pidió.
  static void collect(LoopState* s) {
    (void)s.helpers.wakeup.drain();
    pthread_mutex_lock(&s.helpers.lock);
    Job* job = s.helpers.finished;

    s.helpers.finished = nullptr;
    pthread_mutex_unlock(&s.helpers.lock);
    while (job) {
      Job* next = job.next;

      push(s, job.owner);
      job = next;
    }
  }

  // El sistema limita cuántos descriptores admite `poll`.
  static void refuse(LoopState* s) {
    for (Task *t = s.waiting, *next; t; t = next) {
      next = t.next;
      if (t.event.handle >= 0) {
        unblock(s, t, IO_ERROR);
      }
    }
  }

  // Pregunta al sistema quién puede seguir.
  // shortcut: recorre todas las que esperan, cambiar a kqueue y epoll si son miles
  static void check(LoopState* s, bool blocks) {
    struct pollfd* fds = s.polled.data;
    nfds_t count = 1;
    uint64_t deadline = blocks ? UINT64_MAX : 0;

    fds[0] = (struct pollfd){.fd = s.helpers.open ? s.helpers.wakeup.reader : -1, .events = POLLIN};
    for (Task* t = s.waiting; t; t = t.next) {
      if (t.event.handle >= 0) {
        fds[count++] = (struct pollfd){.fd = t.event.handle, .events = t.event.write ? POLLOUT : POLLIN};
      }

      if (t.event.deadline < deadline) {
        deadline = t.event.deadline;
      }
    }

    // `poll` cuesta microsegundos en macOS incluso sin nada que vigilar.
    bool idle = !blocks && count == 1 && fds[0].fd < 0;
    if (!idle && poll(fds, count, poll_timeout(deadline)) < 0) {
      if (errno != EINTR) {
        refuse(s);
      }

      return;
    }

    uint64_t now = after(0);
    nfds_t i = 1;

    for (Task *t = s.waiting, *next; t; t = next) {
      next = t.next;
      if (t.event.handle >= 0 && fds[i++].revents) {
        unblock(s, t, OK);
      } else if (t.event.deadline <= now) {
        unblock(s, t, t.event.handle < 0 ? OK : TIMED_OUT);
      }
    }

    if (fds[0].revents) {
      collect(s);
    }
  }

  // Deja paso a otra tarea y vuelve cuando la actual está otra vez en la cola.
  static void give_way(LoopState* s) {
    if (++s.turns % CHECK_EVERY == 0) {
      check(s, false);
    }

    while (!s.ready) {
      check(s, true);
    }

    Task* next = s.ready;

    s.ready = next.next;
    change(s, next);
  }

  static void enter(void) {
    LoopState* s = active;

    arrive(s);
    Task* task = s.current;

    room_run(&task.room);
    task.done = true;
    if (task.joiner) {
      push(s, task.joiner);
    }

    give_way(s);
    __builtin_unreachable();
  }

  static void state_init(LoopState* s, MemoryChunk chunk) {
    *s = (LoopState){.chunk = chunk};
    s.current = &s.root;
#if __has_feature(thread_sanitizer)
    s.root.fiber = __tsan_get_current_fiber();
#endif
  }

  static bool take_stack(LoopState* s, Stack* stack, size_t size) {
    if (!s.spare) {
      return stack_open(stack, size ? size : STACK_SIZE);
    }

    *stack = *s.spare;
    s.spare = *(Stack**)(s.spare + 1);
    return true;
  }

  // Las pilas libres se encadenan en su propia cima.
  static void keep_stack(LoopState* s, Stack stack) {
#if __has_feature(address_sanitizer)
    ASAN_UNPOISON_MEMORY_REGION(stack.base, stack.size);
#endif
    Stack* node = (Stack*)(void*)(stack.base + stack.size) - 2;

    *node = stack;
    *(Stack**)(node + 1) = s.spare;
    s.spare = node;
  }

  static bool begin(LoopState* s, Task* task, const Room* room, size_t stack_size) {
    *task = (Task){.room = *room};
    if (!take_stack(s, &task.stack, stack_size)) {
      return false;
    }

    task.pointer = stack_enter(task.stack, enter);
#if __has_feature(address_sanitizer)
    task.bottom = task.stack.base;
    task.extent = task.stack.size;
#endif
#if __has_feature(thread_sanitizer)
    task.fiber = __tsan_create_fiber(0);
#endif
    ++s.tasks;
    push(s, task);
    return true;
  }

  static void end(LoopState* s, Task* task, void* result) {
    if (!task.done) {
      task.joiner = s.current;
      give_way(s);
    }

    memcpy(result, task.room.result, task.room.result_size);
#if __has_feature(thread_sanitizer)
    __tsan_destroy_fiber(task.fiber);
#endif
    keep_stack(s, task.stack);
    --s.tasks;
  }

  static void ask_to_stop(LoopState* s, Task* task) {
    task.stopped = true;
    if (task.waiting) {
      unblock(s, task, CANCELLED);
    }
  }

  static Status wait_for(LoopState* s, const Event* event) {
    Task* task = s.current;
    if (task.stopped) {
      return CANCELLED;
    }

    task.outcome = OK;
    if (event.handle < 0 && event.deadline <= after(0)) {
      push(s, task);
    } else {
      task.event = *event;
      block(s, task);
    }

    give_way(s);
    return task.stopped ? CANCELLED : task.outcome;
  }

  static void* help(void* arg) {
    Helpers* h = arg;

    pthread_mutex_lock(&h.lock);
    for (;;) {
      while (!h.first && !h.closing) {
        ++h.idle;
        pthread_cond_wait(&h.work, &h.lock);
        --h.idle;
      }

      Job* job = h.first;
      if (!job) {
        break;
      }

      h.first = job.next;
      --h.queued;
      pthread_mutex_unlock(&h.lock);
      job.call.run(job.call.args.data, job.result);
      pthread_mutex_lock(&h.lock);
      job.next = h.finished;
      h.finished = job;
      (void)h.wakeup.notify();
    }

    pthread_mutex_unlock(&h.lock);
    return nullptr;
  }

  static bool open_helpers(Helpers* h) {
    if (h.open) {
      return true;
    }

    if (h.wakeup.init()) {
      return false;
    }

    if (pthread_mutex_init(&h.lock, nullptr)) {
      (void)h.wakeup.close();
      return false;
    }

    if (pthread_cond_init(&h.work, nullptr)) {
      pthread_mutex_destroy(&h.lock);
      (void)h.wakeup.close();
      return false;
    }

    h.open = true;
    return true;
  }

  static void run_apart(LoopState* s, const Call* call, void* result) {
    Helpers* h = &s.helpers;
    if (!open_helpers(h)) {
      call.run(call.args.data, result);
      return;
    }

    Job job = {.call = call, .result = result, .owner = s.current};

    pthread_mutex_lock(&h.lock);
    if (h.first) {
      h.last.next = &job;
    } else {
      h.first = &job;
    }

    h.last = &job;
    if (++h.queued > h.idle && h.count < HELPERS && !pthread_create(&h.threads[h.count], nullptr, help, h)) {
      ++h.count;
    }

    bool helped = h.count > 0;
    if (!helped) {
      h.first = nullptr;
      h.queued = 0;
    }

    pthread_cond_signal(&h.work);
    pthread_mutex_unlock(&h.lock);
    if (helped) {
      give_way(s);
    } else {
      call.run(call.args.data, result);
    }
  }

  static void release(LoopState* s) {
    Helpers* h = &s.helpers;
    if (h.open) {
      pthread_mutex_lock(&h.lock);
      h.closing = true;
      pthread_cond_broadcast(&h.work);
      pthread_mutex_unlock(&h.lock);
      for (int i = 0; i < h.count; ++i) {
        pthread_join(h.threads[i], nullptr);
      }

      pthread_cond_destroy(&h.work);
      pthread_mutex_destroy(&h.lock);
      (void)h.wakeup.close();
    }

    while (s.spare) {
      Stack stack = *s.spare;

      s.spare = *(Stack**)(s.spare + 1);
      stack_close(stack);
    }
  }

  // Todas las tareas tienen sitio en `poll` antes de existir.
  generic<A: Allocator>
  static bool reserve_poll(LoopState* s, A* memory) {
    size_t needed = s.tasks + 3;
    if (needed <= s.capacity) {
      return true;
    }

    size_t capacity = needed * 2;
    if (capacity > PTRDIFF_MAX / sizeof(struct pollfd)) {
      return false;
    }

    auto chunk = memory.alloc(capacity * sizeof(struct pollfd), alignof(struct pollfd));
    if (!chunk.data) {
      return false;
    }

    if (s.polled.data) {
      memory.free(&s.polled);
    }

    s.polled = chunk;
    s.capacity = capacity;
    return true;
  }

  generic<A: Allocator>
  static LoopState* open_state(Loop<A>* self) {
    if (!self.state) {
      auto chunk = self.memory.alloc(sizeof(LoopState), alignof(LoopState));
      if (!chunk.data) {
        return nullptr;
      }

      state_init(chunk.data, chunk);
      self.state = chunk.data;
    }

    return reserve_poll(self.state, self.memory) ? self.state : nullptr;
  }

  generic<A: Allocator>
  impl Io for Loop<A> {
    Task* start(Self* self, const Call* call) {
      LoopState* s = open_state(self);
      Room room;
      if (!s || !room_open(&room, self.memory, sizeof(Task), call)) {
        return nullptr;
      }

      Task* task = room.chunk.data;
      if (!begin(s, task, &room, self.stack_size)) {
        room_close(room, self.memory);
        return nullptr;
      }

      return task;
    }

    void finish(Self* self, Task* task, void* result) {
      end(self.state, task, result);
      room_close(task.room, self.memory);
    }

    void stop(Self* self, Task* task) {
      ask_to_stop(self.state, task);
    }

    Status wait(Self* self, const Event* event) {
      LoopState* s = self.state;

      return s && s.capacity ? wait_for(s, event) : poll_event(event, -1);
    }

    void offload(Self* self, const Call* call, void* result) {
      LoopState* s = open_state(self);
      if (s) {
        run_apart(s, call, result);
      } else {
        call.run(call.args.data, result);
      }
    }
  }

  generic<A: Allocator>
  impl Loop<A> {
    void close(Self* self) {
      LoopState* s = self.state;
      if (!s) {
        return;
      }

      release(s);
      if (s.polled.data) {
        self.memory.free(&s.polled);
      }

      MemoryChunk chunk = s.chunk;

      self.memory.free(&chunk);
      self.state = nullptr;
    }
  }
}
