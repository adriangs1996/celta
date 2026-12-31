#include "wait.h"

namespace std {
  impl Io for Direct {
    Task* start(Self* self, const Call* call) {
      (void)self;
      (void)call;
      return nullptr;
    }

    void finish(Self* self, Task* task, void* result) {
      (void)self;
      (void)task;
      (void)result;
    }

    void stop(Self* self, Task* task) {
      (void)self;
      (void)task;
    }

    Status wait(Self* self, const Event* event) {
      (void)self;
      return poll_event(event, -1);
    }

    void offload(Self* self, const Call* call, void* result) {
      (void)self;
      call.run(call.args.data, result);
    }
  }
}
