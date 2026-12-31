#include <std/hash_map.h>
#include <std/io.h>
#include <std/text.h>
#include <std/vector.h>

// Adds up "name amount" lines and writes the names of the big ones.
namespace ledger {
  typedef struct {
    std::Bytes name;
    int64_t total;
  } Account;

  typedef struct {
    std::Vector<Account> accounts;
    [[celta::internal]] std::HashMap<std::Bytes, size_t> index;
  } Book;

  // A generic function deduces T, and works for any array.
  generic<T>
  size_t count_if(std::Span<const T> items, bool (*wanted)(const T*)) {
    size_t count = 0;

    for (size_t i = 0; i < items.len; ++i) {
      count += wanted(items.at(i));
    }

    return count;
  }

  impl Account {
    // Without a Self* parameter it belongs to the type: Account::parse(...).
    std::Status parse(std::Bytes line, Self* out) {
      size_t at = 0;
      std::Bytes name, amount;
      Self account = {};
      if (!std::text_split(line, b" ", &at, &name) ||
          !std::text_split(line, b" ", &at, &amount) ||
          !std::parse_int(amount, INT32_MIN, INT32_MAX, &account.total)) {
        return std::INVALID_ARGUMENT;
      }

      account.name = name;
      *out = account;
      return std::OK;
    }

    bool big(const Self* self) {
      return self.total >= 100;
    }
  }

  impl Book {
    std::Status add(Self* self, std::Allocator* memory, Account entry) {
      const size_t* known = self.index.find(entry.name);
      if (known) {
        self.accounts.at(*known).total += entry.total;
        return std::OK;
      }

      auto status = self.accounts.push(memory, entry);
      if (status == std::OK) {
        status = self.index.put(memory, entry.name, self.accounts.len - 1);
        if (status != std::OK) {
          (void)self.accounts.truncate(self.accounts.len - 1);
        }
      }

      return status;
    }

    void close(Self* self, std::Allocator* memory) {
      self.index.close(memory);
      self.accounts.close(memory);
    }
  }

  // The caller chooses the memory and the destination. Both calls are direct.
  std::Status report(std::Allocator* memory, std::Writer* writer, std::Bytes text) {
    Book book = {};

    defer {
      book.close(memory);
    }

    std::Bytes line;

    for (size_t at = 0; std::text_split(text, b"\n", &at, &line);) {
      Account entry;
      auto status = Account::parse(line, &entry);
      if (status == std::OK) {
        status = book.add(memory, entry);
      }

      if (status != std::OK) {
        return status;
      }
    }

    for (size_t i = 0; i < book.accounts.len; ++i) {
      std::Bytes name = book.accounts.at(i).name;
      auto status = book.accounts.at(i).big() ? std::write_all(writer, &name) : std::OK;
      if (status != std::OK) {
        return status;
      }
    }

    return std::OK;
  }
}

// Any type can be a destination.
typedef struct {
  std::Buffer space;
  size_t len;
} Screen;

impl std::Writer for Screen {
  std::IOResult write(Self* self, std::Bytes src) {
    uint8_t* slot = self.space.at(self.len);
    if (!src.len || !slot) {
      return (std::IOResult){0, src.len ? std::FULL : std::OK};
    }

    *slot = *src.at(0);
    ++self.len;
    return (std::IOResult){1, std::OK};
  }
}

static bool even(const int* value) {
  return *value % 2 == 0;
}

int main(void) {
  auto text = b"ada 60\nbob 20\nada 50";
  uint8_t bytes[8];
  Screen screen = {.space = {bytes, sizeof(bytes)}};
  std::Heap heap = {};
  auto status = ledger::report(&heap, &screen, text);
  std::Bytes shown = {bytes, screen.len}, expected = b"ada";

  const int numbers[] = {1, 2, 4};
  std::Span<const int> all = {numbers, 3};

  return status != std::OK || !std::text_equal(shown, expected) || ledger::count_if(all, even) != 2;
}
