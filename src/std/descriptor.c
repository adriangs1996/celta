#define _GNU_SOURCE
#include "prepare.h"
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace std {
  static IOResult progress(Descriptor* d, DescriptorStep step, ssize_t n) {
    if (n > 0) {
      return (IOResult){(size_t)n, OK};
    }

    if (!n && step == READ) {
      return (IOResult){0, EOF_REACHED};
    }

    d.step = step;
    d.error = n ? errno : EIO;
    bool wait = d.error == EAGAIN || d.error == EWOULDBLOCK;

    return (IOResult){0, wait ? WOULD_BLOCK : IO_ERROR};
  }

  impl Descriptor {
    Status prepare(Self* self) {
      Status status = prepare_with(self, fcntl);
      if (status != OK) {
        return status;
      }

      struct stat info;
      if (fstat(self.fd, &info)) {
        self.step = INSPECT;
        self.error = errno;
        return IO_ERROR;
      }

      self.disk = S_ISREG(info.st_mode) || S_ISBLK(info.st_mode);
      return OK;
    }

    int peer(const Self* self, uid_t* user) {
#ifdef __APPLE__
      uid_t uid;
      gid_t gid;
      if (getpeereid(self.fd, &uid, &gid)) {
        return errno;
      }

      *user = uid;
#else
      struct ucred peer;
      socklen_t len = sizeof peer;
      if (getsockopt(self.fd, SOL_SOCKET, SO_PEERCRED, &peer, &len)) {
        return errno;
      }

      if (len != sizeof peer || peer.uid == (uid_t)-1) {
        return EIO;
      }

      *user = peer.uid;
#endif
      return 0;
    }
  }

  impl Reader for Descriptor {
    IOResult read(Self* self, Buffer dst) {
      if (!dst.len) {
        return (IOResult){};
      }

      return progress(self, READ, read(self.fd, dst.data, dst.len));
    }
  }

  impl Writer for Descriptor {
    IOResult write(Self* self, Bytes src) {
      if (!src.len) {
        return (IOResult){};
      }

      ssize_t n = self.socket ? send(self.fd, src.data, src.len, MSG_NOSIGNAL)
                              : write(self.fd, src.data, src.len);

      return progress(self, WRITE, n);
    }
  }

  impl Pollable for Descriptor {
    int handle(const Self* self) {
      return self.disk ? -1 : self.fd;
    }
  }
}
