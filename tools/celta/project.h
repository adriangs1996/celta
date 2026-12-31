#pragma once
#include "analysis.h"
#include "index.h"
#include <atomic>
#include <chrono>
#include <deque>
#include <list>
#include <unordered_map>
#include <unordered_set>

using Clock = std::chrono::steady_clock;

// What every file of the project declares and uses, from the cache or from processes that
// analyze it. The server never waits for it.
class ProjectIndex {
public:
  struct File {
    // From the root.
    std::string path;
    // Null for a header.
    const clang::tooling::CompileCommand *command = nullptr;
    std::string commandKey, key;
    llvm::sys::TimePoint<> modified;
    uint64_t size = 0;
    celta::FileIndex data;
    // What the editor has, if the file is open.
    std::optional<celta::FileIndex> live;
    std::set<File *> users;
    // The data is not that of the key.
    bool needed = false;
    bool queued = false, checking = false;
    // The key that was analyzed again without a better result.
    std::string tried;
    // When its content changed.
    Clock::time_point changed;

    const celta::FileIndex &view() const { return live ? *live : data; }
  };

private:
  struct Worker {
    Process process;
    File *busy = nullptr;
    unsigned generation;
  };

  Project &project;
  std::string root, cache;
  std::map<std::string, File, std::less<>> files;
  // How many files declare each symbol.
  std::unordered_map<uint64_t, uint32_t> declared;
  // The names of what several files declare.
  std::unordered_map<uint64_t, std::set<uint64_t>> same;
  std::deque<File *> checks, jobs;
  std::list<Worker> workers;
  // Headers that some process analyzes already. A collision only repeats work.
  std::atomic<uint64_t> *claims;
  // Workers from before a change have old files in memory.
  unsigned generation = 0;
  // Where the search for symbols that nobody declares is. Empty when it ended.
  std::optional<std::string> verified;
  Clock::time_point retried = Clock::now();
  // The last file that was tried again.
  std::string turn;
  size_t finished = 0;

  void check(File &);
  void adopt(File &, celta::FileIndex);
  void count(const celta::FileIndex &, int change);
  bool dangling(const celta::FileIndex &) const;
  void enqueue(File &);
  void request(File &);
  bool resolve();
  bool verify();
  void dispatch();
  void work(Channel &);
  void remove(File &);
  void retry(File &);

public:
  ProjectIndex(Project &);
  ProjectIndex(const ProjectIndex &) = delete;

  const std::string &folder() const { return root; }
  // Takes the sources of the project again.
  void sync();
  // Looks for changes in the disk.
  void poll();
  // Goes on until the time. True if there is more to do now.
  bool step(Clock::time_point end);
  void receive();
  void channels(std::vector<Channel *> &) const;
  bool ready() const;
  // The sources analyzed and all those that have to be.
  std::pair<size_t, size_t> progress() const;

  void open(const std::string &path, celta::FileIndex);
  void close(const std::string &path);
  std::string absolute(const File &file) const { return root + "/" + file.path; }
  const std::map<std::string, File, std::less<>> &all() const { return files; }
  // Every name of the same symbol.
  std::set<uint64_t> group(uint64_t id) const;
  // The content is what the index knows.
  bool current(const File &, llvm::StringRef content) const;
};
