#pragma once
#include "cache.h"
#include "wire.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/VirtualFileSystem.h"
#include <array>
#include <bit>
#include <mutex>

namespace celta::tracking {
using namespace llvm;
// One immutable copy of each header per build, including the bytes used for its digest.
struct Snapshot {
  struct Entry {
    std::once_flag once;
    ErrorOr<vfs::Status> info = std::errc::no_such_file_or_directory;
    std::unique_ptr<MemoryBuffer> bytes;
    std::string key;
    StringRef name;

    void read(StringRef path) {
      name = path;
      auto fs = vfs::getRealFileSystem();
      if (path.consume_front(StringRef("\0dir:", 5))) {
        std::error_code ec;
        std::set<std::string> entries;
        for (auto it = fs->dir_begin(path, ec); !ec && it != vfs::directory_iterator();
             it.increment(ec))
          entries.insert(it->path().str());
        if (ec == std::errc::no_such_file_or_directory)
          key = "-";
        if (!ec) {
          Writer state;
          state(entries);
          key = digest(state.data);
        }
        return;
      }
      info = fs->status(path);
      if (!info) {
        if (info.getError() == std::errc::no_such_file_or_directory)
          key = "-";
        return;
      }
      auto id = info->getUniqueID();
      Writer state;
      state(id.getDevice(), id.getFile(), info->getType());
      if (info->isRegularFile()) {
        auto data = fs->getBufferForFile(path);
        if (!data)
          return;
        bytes = std::move(*data);
        state(info->getLastModificationTime().time_since_epoch().count(),
              digest(bytes->getBuffer()));
      } else if (!info->isDirectory())
        return;
      key = digest(state.data);
    }
  };

  struct File final : vfs::File {
    const Entry &entry;
    explicit File(const Entry &entry) : entry(entry) {}
    ErrorOr<vfs::Status> status() override { return entry.info; }
    ErrorOr<std::unique_ptr<MemoryBuffer>> getBuffer(const Twine &name, int64_t, bool nul,
                                                     bool) override {
      return MemoryBuffer::getMemBuffer(entry.bytes->getBuffer(), name.str(), nul);
    }
    std::error_code close() override { return {}; }
  };

  // Most translation units look up the same headers concurrently.
  struct Bucket {
    std::mutex mutex;
    StringMap<Entry> files;
  };
  std::array<Bucket, 64> buckets;

  const Entry &get(StringRef path) {
    auto hash = StringMap<Entry>::hash(path);
    auto &bucket = buckets[std::rotl(hash, 16) % buckets.size()];
    std::unique_lock lock(bucket.mutex);
    auto &item = *bucket.files.try_emplace_with_hash(path, hash).first;
    lock.unlock();
    std::call_once(item.second.once, [&] { item.second.read(item.getKey()); });
    return item.second;
  }
};

// A newly created header earlier on the search path invalidates the old answer too.
class Inputs final : public vfs::ProxyFileSystem {
  Snapshot &snapshot;
  // StringMap keeps the names stable until the build ends, including negative lookups.
  DenseMap<StringRef, const Snapshot::Entry *> files;

  const Snapshot::Entry &observe(const Twine &path) {
    SmallString<256> storage;
    StringRef name = path.toStringRef(storage);
    if (auto *entry = files.lookup(name))
      return *entry;
    auto &entry = snapshot.get(name);
    files.try_emplace(entry.name, &entry);
    if (entry.key.empty())
      reusable = false;
    return entry;
  }

public:
  bool reusable = true;
  explicit Inputs(Snapshot &snapshot)
      : ProxyFileSystem(vfs::getRealFileSystem()), snapshot(snapshot) {}

  ErrorOr<vfs::Status> status(const Twine &path) override { return observe(path).info; }
  bool exists(const Twine &path) override { return bool(status(path)); }
  ErrorOr<std::unique_ptr<vfs::File>> openFileForRead(const Twine &path) override {
    auto &entry = observe(path);
    if (!entry.info)
      return entry.info.getError();
    if (entry.bytes)
      return std::make_unique<Snapshot::File>(entry);
    return ProxyFileSystem::openFileForRead(path);
  }
  vfs::directory_iterator dir_begin(const Twine &dir, std::error_code &error) override {
    observe(std::string("\0dir:", 5) + dir.str());
    return ProxyFileSystem::dir_begin(dir, error);
  }

  void dependencies(Writer &write) const {
    for (auto &[path, entry] : files)
      write(path, entry->key);
  }

  template <class Manifest> bool lookup(StringRef file, Manifest &manifest) {
    auto buffer = MemoryBuffer::getFile(file);
    if (!buffer)
      return false;
    StringRef bytes = (*buffer)->getBuffer();
    if (bytes.size() < 32 || digest(bytes.drop_front(32)) != bytes.take_front(32))
      return false;
    Reader read{bytes.drop_front(32)};
    Manifest saved;
    if (!read(saved) || saved.objects.empty() || read.data.empty())
      return false;
    manifest.micros = saved.micros;
    std::string path, key;
    while (!read.data.empty())
      if (!read(path, key) || key.empty() || snapshot.get(path).key != key)
        return false;
    for (auto &object : saved.objects) {
      if (object != sys::path::filename(object) || !StringRef(object).starts_with("llvmcache-") ||
          !StringRef(object).ends_with(".obj"))
        return false;
      object = (sys::path::parent_path(file) + "/" + object).str();
      if (!sys::fs::exists(object))
        return false;
    }
    manifest = std::move(saved);
    return true;
  }

  template <class Manifest> void store(StringRef file, Manifest manifest) {
    if (!reusable || files.empty())
      return;
    Writer write;
    for (auto &object : manifest.objects)
      object = sys::path::filename(object).str();
    write(manifest);
    dependencies(write);
    // The IR cache already owns the objects if the manifest cannot be saved.
    replaceFile(file, digest(write.data) + write.data);
  }
};

} // namespace celta::tracking
