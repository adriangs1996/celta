#pragma once
#include <std/memory.h>
#include <std/task.h>
#include <stdckdint.h>
#include <string.h>

namespace std {
  /// The memory of a started call: the task that contains this, the copied
  /// arguments and the result.
  typedef struct {
    void (*run)(const void* args, void* result);
    void* args;
    void* result;
    size_t result_size;
    MemoryChunk chunk;
  } Room;

  static inline bool room_add(size_t* offset, size_t alignment, size_t size, size_t* total) {
    size_t start;
    if (ckd_add(&start, *total, alignment - 1)) {
      return false;
    }

    *offset = start & ~(alignment - 1);
    return !ckd_add(total, *offset, size);
  }

  /// Reserves `header` bytes for the task and fills `room`, which the caller
  /// then stores in it. Returns false without memory.
  static bool room_open(Room* room, Allocator* memory, size_t header, const Call* call) {
    size_t alignment = call.alignment > alignof(max_align_t) ? call.alignment : alignof(max_align_t);
    size_t total = header, args, result;
    if (!room_add(&args, alignment, call.args.len, &total) || !room_add(&result, alignment, call.result_size, &total)) {
      return false;
    }

    auto chunk = memory.alloc(total, alignment);
    if (!chunk.data) {
      return false;
    }

    unsigned char* base = chunk.data;

    *room = (Room){call.run, base + args, base + result, call.result_size, chunk};
    if (call.args.len) {
      memcpy(room.args, call.args.data, call.args.len);
    }

    return true;
  }

  static inline void room_run(const Room* room) {
    room.run(room.args, room.result);
  }

  static void room_close(Room room, Allocator* memory) {
    memory.free(&room.chunk);
  }
}
