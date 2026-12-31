#include "room.h"
#include "wait.h"
#include <pthread.h>
#include <std/queue.h>
#include <std/threads.h>

namespace std {
  struct Task {
    Room room;
    pthread_t thread;
    // Nadie lo vacía. Así la petición de parar no caduca.
    Wakeup stopped;
  };
}

static thread_local std::Task* running;

namespace std {
  static void* enter(void* arg) {
    running = arg;
    room_run(&running.room);
    return nullptr;
  }

  static bool launch(Task* task) {
    if (task.stopped.init()) {
      return false;
    }

    if (pthread_create(&task.thread, nullptr, enter, task)) {
      (void)task.stopped.close();
      return false;
    }

    return true;
  }

  static void join(Task* task, void* result) {
    pthread_join(task.thread, nullptr);
    (void)task.stopped.close();
    memcpy(result, task.room.result, task.room.result_size);
  }

  static void notify(Task* task) {
    (void)task.stopped.notify();
  }

  static Status wait_here(const Event* event) {
    return poll_event(event, running ? running.stopped.reader : -1);
  }

  generic<A: Allocator>
  impl Io for Threads<A> {
    Task* start(Self* self, const Call* call) {
      Room room;

      if (atomic_fetch_add(&self.running, 1) < self.limit && room_open(&room, self.memory, sizeof(Task), call)) {
        Task* task = room.chunk.data;

        *task = (Task){.room = room};
        if (launch(task)) {
          return task;
        }

        room_close(room, self.memory);
      }

      atomic_fetch_sub(&self.running, 1);
      return nullptr;
    }

    void finish(Self* self, Task* task, void* result) {
      join(task, result);
      room_close(task.room, self.memory);
      atomic_fetch_sub(&self.running, 1);
    }

    void stop(Self* self, Task* task) {
      (void)self;
      notify(task);
    }

    Status wait(Self* self, const Event* event) {
      (void)self;
      return wait_here(event);
    }

    void offload(Self* self, const Call* call, void* result) {
      (void)self;
      call.run(call.args.data, result);
    }
  }
}
