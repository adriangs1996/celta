#pragma once
#include <limits.h>
#include <poll.h>
#include <std/task.h>

namespace std {
  /// The timeout for `poll`, rounded up so that it never wakes early.
  static inline int poll_timeout(uint64_t deadline) {
    if (deadline == UINT64_MAX) {
      return -1;
    }

    uint64_t now = after(0);
    uint64_t left = deadline > now ? deadline - now : 0;
    uint64_t ms = left / 1000000 + (left % 1000000 != 0);

    return ms > INT_MAX ? INT_MAX : (int)ms;
  }

  /// Blocks the thread until the event or until `stop` is readable.
  /// A `stop` of -1 never fires.
  static inline Status poll_event(const Event* event, int stop) {
    struct pollfd fds[2] = {
        {.fd = stop, .events = POLLIN},
        {.fd = event.handle, .events = event.write ? POLLOUT : POLLIN},
    };

    for (;;) {
      int ready = poll(fds, 2, poll_timeout(event.deadline));
      if (ready > 0) {
        return fds[0].revents ? CANCELLED : OK;
      }

      if (event.deadline != UINT64_MAX && after(0) >= event.deadline) {
        return event.handle < 0 ? OK : TIMED_OUT;
      }
    }
  }
}
