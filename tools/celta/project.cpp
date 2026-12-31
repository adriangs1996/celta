#include "project.h"
#include "cache.h"
#include "clang/Basic/Diagnostic.h"
#include "clang/Frontend/CompilerInstance.h"
#include "clang/Frontend/FrontendActions.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/VirtualFileSystem.h"
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

using namespace clang;
using celta::FileIndex;
using celta::Symbol;
namespace fs = llvm::sys::fs;

namespace {
constexpr size_t slots = 1 << 18;
enum Kind : uint32_t { Job, Result, Done };

struct Found {
  std::string path, key;
  FileIndex data;
  void fields(auto &archive) { archive(path, key, data); }
};

// Every source includes the same headers, so it reads each file once.
class SharedFiles : public llvm::vfs::ProxyFileSystem {
  struct Entry {
    llvm::ErrorOr<llvm::vfs::Status> status = std::error_code();
    std::shared_ptr<llvm::MemoryBuffer> content;
  };
  llvm::StringMap<Entry> known;

  struct Open : llvm::vfs::File {
    const Entry &entry;
    explicit Open(const Entry &entry) : entry(entry) {}
    llvm::ErrorOr<llvm::vfs::Status> status() override { return entry.status; }
    llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>>
    getBuffer(const Twine &name, int64_t, bool, bool) override {
      return llvm::MemoryBuffer::getMemBuffer(entry.content->getBuffer(), name.str());
    }
    std::error_code close() override { return {}; }
  };

  Entry &find(const Twine &path) {
    SmallString<256> full;
    path.toVector(full);
    (void)makeAbsolute(full);
    auto [it, fresh] = known.try_emplace(full);
    if (fresh)
      it->second.status = ProxyFileSystem::status(full);
    return it->second;
  }

public:
  SharedFiles() : ProxyFileSystem(llvm::vfs::createPhysicalFileSystem()) {}

  llvm::ErrorOr<llvm::vfs::Status> status(const Twine &path) override {
    auto &entry = find(path);
    if (!entry.status)
      return entry.status;
    return llvm::vfs::Status::copyWithNewName(*entry.status, path);
  }
  bool exists(const Twine &path) override { return bool(find(path).status); }
  llvm::ErrorOr<std::unique_ptr<llvm::vfs::File>> openFileForRead(const Twine &path) override {
    auto &entry = find(path);
    if (!entry.status)
      return entry.status.getError();
    if (!entry.content) {
      auto file = ProxyFileSystem::openFileForRead(path);
      if (!file)
        return file.getError();
      auto buffer = (*file)->getBuffer(path, entry.status->getSize());
      if (!buffer)
        return buffer.getError();
      entry.content = std::move(*buffer);
    }
    return std::make_unique<Open>(entry);
  }
};

struct IndexAction : SyntaxOnlyAction {
  const celta::IndexRequest &request;
  explicit IndexAction(const celta::IndexRequest &request) : request(request) {}
  std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance &compiler, StringRef) override {
    return celta::indexFiles(compiler, request);
  }
};

uint64_t slotKey(StringRef key) {
  uint64_t number = 0;
  key.take_front(16).getAsInteger(16, number);
  return number | 1;
}
} // namespace

ProjectIndex::ProjectIndex(Project &project) : project(project), cache(celta::indexDirectory()) {
  auto *memory = mmap(nullptr, slots * sizeof(*claims), PROT_READ | PROT_WRITE,
                      MAP_SHARED | MAP_ANON, -1, 0);
  claims = memory == MAP_FAILED ? new std::atomic<uint64_t>[slots]()
                                : static_cast<std::atomic<uint64_t> *>(memory);
}

void ProjectIndex::sync() {
  ++generation;
  auto commands = project.celtaCommands();
  if (root.empty())
    root = project.root;
  std::set<std::string> present;
  for (auto &command : commands) {
    if (!celta::isProjectFile(root, command.Filename))
      continue;
    auto path = celta::insideRoot(root, command.Filename).str();
    if (!present.insert(path).second)
      continue;
    auto &file = files[path];
    file.path = path;
    file.command = &command;
    file.commandKey.clear();
    enqueue(file);
  }
  for (auto &[path, file] : files)
    if (file.command && !present.contains(path)) {
      file.command = nullptr;
      if (file.users.empty())
        remove(file);
    }
}

void ProjectIndex::enqueue(File &file) {
  if (!std::exchange(file.checking, true))
    checks.push_back(&file);
}

void ProjectIndex::poll() {
  auto now = Clock::now();
  for (auto &[path, file] : files)
    if (file.command || !file.users.empty())
      enqueue(file);
  if (now - retried < std::chrono::seconds(30))
    return;
  // A header that was not found can be there now. Each time it is the turn of a few files.
  retried = now;
  int retries = 10;
  auto it = files.upper_bound(turn);
  for (; it != files.end() && retries > 0; ++it)
    if (auto &file = it->second; file.command && file.data.broken && !file.needed) {
      --retries;
      retry(file);
    }
  turn = it == files.end() ? "" : std::prev(it)->first;
}

void ProjectIndex::retry(File &file) {
  ++generation;
  file.needed = true;
  file.tried.clear();
}

void ProjectIndex::remove(File &file) {
  file.key.clear();
  file.needed = false;
  file.modified = {};
  adopt(file, {});
}

void ProjectIndex::check(File &file) {
  file.checking = false;
  auto path = absolute(file);
  fs::file_status status;
  if (fs::status(path, status) || !fs::is_regular_file(status))
    return file.key.empty() ? void() : remove(file);
  auto modified = status.getLastModificationTime();
  bool same = file.modified == modified && file.size == status.getSize() && !file.key.empty();
  if (same && (!file.command || !file.commandKey.empty()))
    return;
  auto text = llvm::MemoryBuffer::getFile(path, false, false);
  if (!text)
    return;
  file.modified = modified;
  file.size = status.getSize();
  if (file.command && file.commandKey.empty())
    file.commandKey =
        celta::commandKey(root, file.command->CommandLine, file.command->Directory);
  auto key = celta::indexKey(file.path, (*text)->getBuffer(), file.commandKey);
  if (key == file.key)
    return;
  bool first = file.key.empty();
  file.key = key;
  // A compiler that is running can write the entry soon.
  if (!first)
    file.changed = Clock::now();
  if (auto found = celta::loadIndex(cache, key); !found.empty())
    return adopt(file, std::move(found.front()));
  file.needed = true;
  if (!first) {
    ++generation;
    // What did not compile can be right now.
    for (auto *user : file.users)
      if (user->data.broken)
        retry(*user);
  }
}

void ProjectIndex::count(const FileIndex &data, int change) {
  for (auto &use : data.uses)
    if (use.roles & Symbol::Declaration)
      if (auto it = declared.try_emplace(data.names[use.name].id).first; !(it->second += change))
        declared.erase(it);
}

void ProjectIndex::adopt(File &file, FileIndex data) {
  count(file.data, -1);
  count(data, 1);
  auto old = std::move(file.data.includes);
  for (auto &path : old)
    if (auto it = files.find(path); it != files.end())
      it->second.users.erase(&file);
  file.data = std::move(data);
  // Names from before a change stay, because nobody asks for them.
  for (auto [a, b] : file.data.same) {
    same[a].insert(b);
    same[b].insert(a);
  }
  for (auto &path : file.data.includes) {
    auto &header = files[path];
    header.path = path;
    header.users.insert(&file);
    if (header.key.empty())
      enqueue(header);
  }
  file.needed = false;
  verified = "";
  // Nobody checks what is not part of the project any more.
  for (auto &path : old)
    if (auto it = files.find(path); it != files.end() && !it->second.command &&
                                    it->second.users.empty() && !it->second.key.empty())
      remove(it->second);
}

bool ProjectIndex::dangling(const FileIndex &data) const {
  return llvm::any_of(data.names, [&](auto &name) {
    return name.inside && !declared.contains(name.id) &&
           llvm::none_of(group(name.id), [&](auto id) { return declared.contains(id); });
  });
}

std::set<uint64_t> ProjectIndex::group(uint64_t id) const {
  std::set<uint64_t> found{id};
  for (std::vector<uint64_t> next{id}; !next.empty();) {
    auto it = same.find(next.back());
    next.pop_back();
    if (it != same.end())
      for (auto other : it->second)
        if (found.insert(other).second)
          next.push_back(other);
  }
  return found;
}

// Analyzes the file, or a source that includes it.
void ProjectIndex::request(File &file) {
  claims[slotKey(file.key) % slots] = 0;
  auto *source = &file;
  if (!file.command) {
    if (file.users.empty())
      return;
    source = *file.users.begin();
    for (auto *user : file.users)
      if (user->queued || (source->data.broken && !source->queued && !user->data.broken))
        source = user;
  }
  if (!std::exchange(source->queued, true))
    jobs.push_back(source);
}

// Looks for what is missing once everything else is quiet. True if it found something to do.
bool ProjectIndex::resolve() {
  auto now = Clock::now();
  for (auto &[path, file] : files) {
    if (!file.needed || now - file.changed < std::chrono::milliseconds(1500))
      continue;
    if (auto found = celta::loadIndex(cache, file.key); !found.empty())
      adopt(file, std::move(found.front()));
    else if (file.tried != file.key)
      request(file);
    else
      file.needed = false;
    file.tried = file.key;
  }
  return !jobs.empty() || !checks.empty();
}

// Another file can have moved or removed what this one uses. True if it has to go on.
bool ProjectIndex::verify() {
  if (!verified)
    return false;
  auto it = files.upper_bound(*verified);
  for (int i = 0; i < 50 && it != files.end(); ++i, ++it) {
    auto &file = it->second;
    // A source with errors can be the one that analyzed the header.
    bool partial = !file.command && file.data.broken;
    if (file.needed || file.tried == file.key || (!partial && !dangling(file.data)))
      continue;
    file.tried = file.key;
    auto found = celta::loadIndex(cache, file.key);
    auto fits = llvm::find_if(found, [&](auto &data) { return !dangling(data); });
    if (fits != found.end()) {
      auto place = file.path;
      adopt(file, std::move(*fits));
      verified = place;
      return true;
    }
    request(file);
  }
  if (it == files.end())
    verified.reset();
  else
    verified = std::prev(it)->first;
  return true;
}

void ProjectIndex::dispatch() {
  workers.remove_if([&](Worker &worker) {
    return !worker.busy && (jobs.empty() || worker.generation != generation);
  });
  static const size_t limit = std::max(1u, std::thread::hardware_concurrency());
  while (!jobs.empty()) {
    auto idle = llvm::find_if(workers, [](auto &worker) { return !worker.busy; });
    if (idle == workers.end()) {
      if (workers.size() >= limit)
        return;
      auto process = Process::start([&](Channel &channel) { work(channel); });
      if (!process)
        return;
      workers.push_back({std::move(*process), nullptr, generation});
      idle = std::prev(workers.end());
    }
    idle->busy = jobs.front();
    jobs.pop_front();
    idle->process.channel.send(Job, 0, idle->busy->path);
  }
}

void ProjectIndex::work(Channel &server) {
  static_cast<void>(nice(10));
  if (!cache.empty())
    celta::pruneIndex(cache);
  llvm::IntrusiveRefCntPtr<SharedFiles> shared(new SharedFiles);
  std::deque<Message> messages;
  while (true) {
    waitFor(&server, -1);
    if (!server.receive(messages))
      _exit(0);
    for (; !messages.empty(); messages.pop_front()) {
      auto &file = files.find(messages.front().data)->second;
      celta::IndexRequest request;
      request.root = root;
      request.command = file.commandKey;
      request.skipBodies = true;
      request.claim = [&](StringRef key) {
        auto number = slotKey(key);
        return claims[number % slots].exchange(number) != number;
      };
      request.done = [&](StringRef path, StringRef key, FileIndex data) {
        Found found{path.str(), key.str(), std::move(data)};
        // Another source can do better.
        if (found.data.broken)
          claims[slotKey(key) % slots] = 0;
        if (!cache.empty() && !found.data.broken)
          celta::storeIndex(cache, key, found.data);
        celta::Writer write;
        write(found);
        server.send(Result, 0, write.data);
      };
      IgnoringDiagConsumer quiet;
      compile(project, *file.command, absolute(file), {}, quiet,
              [&] { return std::make_unique<IndexAction>(request); }, {"-w", "-ferror-limit=0"},
              shared);
      server.send(Done, 0);
    }
  }
}

void ProjectIndex::receive() {
  for (auto it = workers.begin(); it != workers.end();) {
    std::deque<Message> messages;
    bool alive = it->process.channel.receive(messages);
    for (auto &message : messages) {
      if (message.kind == Done) {
        it->busy->queued = false;
        it->busy = nullptr;
        ++finished;
        continue;
      }
      Found found;
      if (!celta::Reader{message.data}(found))
        continue;
      auto place = files.find(found.path);
      // The project can have dropped it since.
      if (place == files.end() || (!place->second.command && place->second.users.empty()))
        continue;
      auto &file = place->second;
      bool whole = !file.key.empty() && !file.needed && !file.data.broken;
      if (file.key.empty())
        file.key = found.key;
      if (file.key == found.key && !(whole && found.data.broken))
        adopt(file, std::move(found.data));
      if (file.modified == llvm::sys::TimePoint<>())
        enqueue(file);
    }
    if (alive) {
      ++it;
      continue;
    }
    // What it was analyzing makes the compiler fail.
    if (it->busy) {
      it->busy->queued = it->busy->needed = false;
      it->busy->data.broken = true;
    }
    it = workers.erase(it);
  }
}

bool ProjectIndex::step(Clock::time_point end) {
  while (Clock::now() < end) {
    if (!checks.empty()) {
      auto *file = checks.front();
      checks.pop_front();
      check(*file);
      if (file->needed && file->command && file->tried.empty()) {
        file->tried = file->key;
        request(*file);
      }
      continue;
    }
    dispatch();
    if (!jobs.empty() || !workers.empty())
      return false;
    if (!resolve() && !verify())
      return false;
  }
  return true;
}

void ProjectIndex::channels(std::vector<Channel *> &all) const {
  for (auto &worker : workers)
    all.push_back(const_cast<Channel *>(&worker.process.channel));
}

bool ProjectIndex::ready() const {
  return checks.empty() && jobs.empty() && workers.empty() && !verified &&
         llvm::none_of(files, [](auto &file) { return file.second.needed; });
}

std::pair<size_t, size_t> ProjectIndex::progress() const {
  return {finished, finished + jobs.size() + workers.size()};
}

void ProjectIndex::open(const std::string &path, FileIndex data) {
  if (!celta::isProjectFile(root, path))
    return;
  auto inside = celta::insideRoot(root, path).str();
  auto &file = files[inside];
  file.path = inside;
  file.live = std::move(data);
}

void ProjectIndex::close(const std::string &path) {
  if (auto it = files.find(celta::insideRoot(root, path)); it != files.end())
    it->second.live.reset();
}

bool ProjectIndex::current(const File &file, StringRef content) const {
  return file.key == celta::indexKey(file.path, content, file.commandKey);
}
