#include "process.h"
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static std::set<int> descriptors;

Channel::Channel(int fd) : fd(fd) {
  descriptors.insert(fd);
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
}
Channel::Channel(Channel &&other)
    : fd(std::exchange(other.fd, -1)), input(std::move(other.input)),
      output(std::move(other.output)), sent(other.sent) {}
Channel::~Channel() {
  if (fd >= 0 && descriptors.erase(fd))
    close(fd);
}

void Channel::keepOnly(int fd) {
  for (int other : descriptors)
    if (other != fd)
      close(other);
  descriptors = {fd};
}

void Channel::send(uint32_t kind, uint32_t job, llvm::StringRef data) {
  uint32_t header[] = {uint32_t(data.size()), kind, job};
  output.append(reinterpret_cast<const char *>(header), sizeof(header));
  output += data;
  flush();
}

void Channel::flush() {
  while (writing()) {
    auto n = write(fd, output.data() + sent, output.size() - sent);
    if (n < 0 && errno == EINTR)
      continue;
    if (n < 0 && errno == EAGAIN)
      return;
    // The reader learns that the other end is gone.
    if (n < 0)
      break;
    sent += n;
  }
  output.clear();
  sent = 0;
}

bool Channel::receive(std::deque<Message> &messages) {
  bool more = true;
  char block[1 << 16];
  while (true) {
    auto n = read(fd, block, sizeof(block));
    if (n > 0) {
      input.append(block, n);
      continue;
    }
    if (n < 0 && errno == EINTR)
      continue;
    more = n < 0 && errno == EAGAIN;
    break;
  }
  size_t start = 0;
  uint32_t header[3];
  while (input.size() - start >= sizeof(header)) {
    std::memcpy(header, input.data() + start, sizeof(header));
    if (input.size() - start - sizeof(header) < header[0])
      break;
    messages.push_back({header[1], header[2], input.substr(start + sizeof(header), header[0])});
    start += sizeof(header) + header[0];
  }
  input.erase(0, start);
  return more;
}

void waitFor(llvm::ArrayRef<Channel *> channels, int milliseconds, int input) {
  std::vector<pollfd> wanted;
  for (auto *channel : channels)
    wanted.push_back({channel->descriptor(), short(POLLIN | (channel->writing() ? POLLOUT : 0)), 0});
  if (input >= 0)
    wanted.push_back({input, POLLIN, 0});
  if (poll(wanted.data(), wanted.size(), milliseconds) <= 0)
    return;
  for (size_t i = 0; i < channels.size(); ++i)
    if (wanted[i].revents & POLLOUT)
      channels[i]->flush();
}

void Channel::finish() {
  while (writing())
    waitFor(this, -1);
  _exit(0);
}

std::optional<Process> Process::split(std::optional<Channel> &self, bool group) {
  int ends[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, ends))
    return std::nullopt;
  auto id = fork();
  if (id) {
    close(ends[1]);
    // Both sides do it, so that it is done whoever runs first.
    if (id > 0 && group)
      setpgid(id, id);
    if (id > 0)
      return Process(id, ends[0]);
    close(ends[0]);
    return std::nullopt;
  }
  if (group) {
    setpgid(0, 0);
    // The editor waits for the end of the output of the server.
    int none = open("/dev/null", O_RDWR);
    dup2(none, STDIN_FILENO);
    dup2(none, STDOUT_FILENO);
    close(none);
  }
  close(ends[0]);
  self.emplace(ends[1]);
  Channel::keepOnly(ends[1]);
  signal(SIGPIPE, SIG_IGN);
  return std::nullopt;
}

std::optional<Process> Process::start(const std::function<void(Channel &)> &run) {
  std::optional<Channel> self;
  auto process = split(self, true);
  if (self) {
    run(*self);
    self->finish();
  }
  return process;
}

Process::~Process() {
  if (id <= 0)
    return;
  if (kill(-id, SIGKILL))
    kill(id, SIGKILL);
  while (waitpid(id, nullptr, 0) < 0 && errno == EINTR)
    ;
}
