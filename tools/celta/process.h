#pragma once
#include "wire.h"
#include <llvm/ADT/ArrayRef.h>
#include <deque>
#include <functional>
#include <optional>
#include <sys/types.h>

// Processes that share the memory of the server when they start, and talk to it in messages.
// The one that starts them must have a single thread.
struct Message {
  uint32_t kind = 0, job = 0;
  std::string data;
};

// One end of a two-way connection. Nothing here waits.
class Channel {
  int fd = -1;
  std::string input, output;
  size_t sent = 0;

public:
  explicit Channel(int fd);
  Channel(Channel &&);
  Channel &operator=(Channel &&) = delete;
  ~Channel();

  int descriptor() const { return fd; }
  bool writing() const { return sent < output.size(); }
  void send(uint32_t kind, uint32_t job, llvm::StringRef data = {});
  void flush();
  // Ends this process once the other end has everything.
  [[noreturn]] void finish();
  // Takes what has arrived. False when the other end is gone.
  bool receive(std::deque<Message> &messages);
  // Closes the descriptors of every channel of this process but one.
  static void keepOnly(int fd);
};

// Waits until one can be read, or written if it has something to write, or the time ends.
// The input is one more descriptor to read.
void waitFor(llvm::ArrayRef<Channel *> channels, int milliseconds, int input = -1);

class Process {
  pid_t id;

public:
  Channel channel;

  // Copies this process. The copy goes on with its end of the connection in self.
  // The group makes it and the ones it starts end together.
  static std::optional<Process> split(std::optional<Channel> &self, bool group);
  // Runs the function in a new process, and ends it.
  static std::optional<Process> start(const std::function<void(Channel &)> &run);
  Process(pid_t id, int fd) : id(id), channel(fd) {}
  Process(Process &&other) : id(std::exchange(other.id, -1)), channel(std::move(other.channel)) {}
  ~Process();
};
