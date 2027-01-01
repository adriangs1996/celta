#pragma once
#include <llvm/ADT/StringRef.h>
#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

// Values that travel between two processes of the same compiler, or to its cache.
namespace celta {
template <class T>
concept Plain = std::is_trivially_copyable_v<T> && !std::is_pointer_v<T>;

struct Writer {
  std::string data;

  template <class... T> void operator()(const T &...values) { (put(values), ...); }

private:
  void put(llvm::StringRef text) {
    put(uint32_t(text.size()));
    data.append(text.data(), text.size());
  }
  void put(const std::string &text) { put(llvm::StringRef(text)); }
  template <Plain T> void put(const T &value) {
    data.append(reinterpret_cast<const char *>(&value), sizeof(T));
  }
  template <class T> void put(const std::vector<T> &list) {
    put(uint32_t(list.size()));
    if constexpr (Plain<T>)
      data.append(reinterpret_cast<const char *>(list.data()), list.size() * sizeof(T));
    else
      for (auto &item : list)
        put(item);
  }
  template <class T> void put(const std::set<T> &list) {
    put(uint32_t(list.size()));
    for (auto &item : list)
      put(item);
  }
  template <class A, class B> void put(const std::pair<A, B> &both) {
    put(both.first);
    put(both.second);
  }
  template <class T> void put(const T &value) { const_cast<T &>(value).fields(*this); }
};

// Whatever it reads, it stays inside the data. A truncated value leaves ok unset.
struct Reader {
  llvm::StringRef data;
  bool ok = true;

  template <class... T> bool operator()(T &...values) {
    (get(values), ...);
    return ok;
  }

private:
  llvm::StringRef take(size_t size) {
    ok &= size <= data.size();
    auto taken = data.take_front(ok ? size : 0);
    data = data.drop_front(taken.size());
    return taken;
  }
  // Each item takes at least one byte, so a wrong count cannot reserve too much.
  uint32_t count(size_t item = 1) {
    uint32_t n = 0;
    get(n);
    ok &= n <= data.size() / item;
    return ok ? n : 0;
  }
  void get(std::string &text) { text = take(count()).str(); }
  template <Plain T> void get(T &value) {
    auto bytes = take(sizeof(T));
    if (ok)
      std::memcpy(static_cast<void *>(&value), bytes.data(), sizeof(T));
  }
  template <class T> void get(std::vector<T> &list) {
    if constexpr (Plain<T>) {
      list.resize(count(sizeof(T)));
      auto bytes = take(list.size() * sizeof(T));
      if (!list.empty())
        std::memcpy(static_cast<void *>(list.data()), bytes.data(), bytes.size());
    } else {
      list.resize(count());
      for (auto &item : list)
        get(item);
    }
  }
  template <class T> void get(std::set<T> &list) {
    for (auto n = count(); n--;) {
      T item;
      get(item);
      list.insert(std::move(item));
    }
  }
  template <class A, class B> void get(std::pair<A, B> &both) {
    get(both.first);
    get(both.second);
  }
  template <class T> void get(T &value) { value.fields(*this); }
};
} // namespace celta
