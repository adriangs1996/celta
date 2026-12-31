#pragma once
#include "symbols.h"
#include <clang/Frontend/FrontendAction.h>
#include <optional>

// What each file of a project declares and uses, kept in the cache by the content of the file.
namespace celta {
struct FileIndex {
  struct Name {
    uint64_t id, owner;
    std::string text, scope;
    Symbol::Kind kind;
    // A file of the project declares it.
    bool inside;
    void fields(auto &archive) { archive(id, owner, text, scope, kind, inside); }
  };
  struct Use {
    // Positions in names. The container can be Symbol::none.
    uint32_t name, container;
    uint32_t line;
    uint16_t column, width;
    uint8_t roles;
    uint8_t unused[3] = {};
    llvm::lsp::Range range() const { return {{int(line), column}, {int(line), column + width}}; }
  };

  // The compiler found errors, so names can be missing.
  bool broken = false;
  std::vector<Name> names;
  std::vector<Use> uses;
  // For a source, the files of the project that it includes, from the root.
  std::vector<std::string> includes;
  std::set<std::pair<uint64_t, uint64_t>> same;
  void fields(auto &archive) { archive(broken, names, uses, includes, same); }

  explicit FileIndex(const SymbolTable &);
  FileIndex() = default;
};

// The part of a command that changes what the names mean, for any copy of the project.
std::string commandKey(llvm::StringRef root, llvm::ArrayRef<std::string> arguments,
                       llvm::StringRef directory);
// A header has no command.
std::string indexKey(llvm::StringRef path, llvm::StringRef content, llvm::StringRef command = {});

// The folder of the index, or empty if it cannot be used.
std::string indexDirectory();
// Copies of a project can disagree about the same file, so there is more than one.
std::vector<FileIndex> loadIndex(llvm::StringRef directory, llvm::StringRef key);
bool hasIndex(llvm::StringRef directory, llvm::StringRef key);
void storeIndex(llvm::StringRef directory, llvm::StringRef key, const FileIndex &);
void pruneIndex(llvm::StringRef directory);

struct IndexRequest {
  std::string root;
  std::string command;
  // Whether this process indexes the header with that key.
  std::function<bool(llvm::StringRef key)> claim;
  // Do not analyze the bodies in the headers that are not claimed.
  bool skipBodies = false;
  // The path from the root, its key and what it has.
  std::function<void(llvm::StringRef path, llvm::StringRef key, FileIndex)> done;
};
std::unique_ptr<clang::ASTConsumer> indexFiles(clang::CompilerInstance &, IndexRequest);
// Leaves in the cache what the compilation of a source knows. It never fails.
std::unique_ptr<clang::ASTConsumer> writeIndex(clang::CompilerInstance &, llvm::StringRef file,
                                               llvm::ArrayRef<std::string> arguments);
} // namespace celta
