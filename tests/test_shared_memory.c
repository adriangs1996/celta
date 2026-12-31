#define _GNU_SOURCE
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <std/io.h>
#include <std/shared_memory.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void) {
  std::System system = {};
  uint64_t nonce;

  assert(system.fill((std::Buffer){(uint8_t*)&nonce, 8}) == std::OK);
  std::SharedName name = {};

  snprintf(name.text, sizeof name.text, "/test-%016llx", (unsigned long long)nonce);
  std::SharedMemory shared = {};
  std::SharedName invalid = {"/bad/name"};
  int untouched = -1;

  assert(std::shared_open(invalid, &untouched) == EINVAL && untouched == -1);
  assert(shared.init(invalid, 1) == EINVAL);
  size_t page = (size_t)sysconf(_SC_PAGESIZE);

  assert(shared.init(name, 0) == EINVAL);
  assert(!shared.init(name, 2 * page));
  std::SharedMemory unused = {};

  assert(unused.init(name, 1) == EEXIST && !unused.bytes.data);
  memcpy(shared.bytes.data + page - 1, "abc", 3);
  pid_t pid = fork();

  assert(pid >= 0);
  if (!pid) {
    int fd;
    uint8_t bytes[3];
    std::Buffer out = {bytes, sizeof bytes / sizeof *bytes};

    assert(!std::shared_open(name, &fd));
    assert(fcntl(fd, F_GETFD) & FD_CLOEXEC);
    assert(!std::shared_read(fd, page - 1, out) && !memcmp(bytes, "abc", 3));
    assert(std::shared_read(fd, UINT64_MAX, out));
    assert(std::shared_read(fd, 2 * page - 1, out));
    assert(!close(fd));
    _exit(0);
  }

  int status;

  assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
  std::SharedName taken = shared.take_name();

  assert(!strcmp(taken.text, name.text) && !shared.take_name().text[0]);
  assert(!shared.close());
  int fd;

  assert(!std::shared_open(taken, &fd) && !close(fd));
  assert(!shm_unlink(taken.text));
  assert(!shared.init(name, page));
  assert(!shared.close());
  assert(std::shared_open(name, &fd) == ENOENT);

  char path[] = "/tmp/celta-shm-XXXXXX";

  fd = mkstemp(path);
  assert(fd >= 0 && !unlink(path) && !ftruncate(fd, (off_t)page));
  uint8_t byte;

  assert(!std::shared_read(fd, 0, (std::Buffer){&byte, 1}));
  assert(!ftruncate(fd, 0));
  assert(std::shared_read(fd, 0, (std::Buffer){&byte, 1}) == EIO);
  assert(!close(fd));
}
