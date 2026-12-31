#pragma once
#include "wire.h"
#include "clang/Lex/PPCallbacks.h"
#include "clang/Lex/Preprocessor.h"
#include "clang/Sema/Celta.h"
#include "llvm/Support/LSP/Protocol.h"
#include <memory>

// The names that a file writes and what each one refers to.
namespace celta {
struct Symbol {
  enum Kind : uint8_t {
    TypeName,
    Interface,
    Method,
    TypeParameter,
    Function,
    Parameter,
    Variable,
    Property,
    EnumMember,
    Macro
  };
  enum Role : uint8_t {
    Declaration = 1,
    // It has the body or the value, so it is the place to go.
    Definition = 2,
    Implementation = 4,
    Call = 8,
    // Nothing outside its function can name it.
    Local = 16,
    // The body of a macro writes the name, and the macro is used here.
    Expanded = 32,
    // A file of the project declares it.
    Inside = 64
  };
  static constexpr uint32_t none = ~0u;

  llvm::lsp::Range use, target, type;
  // Positions in SymbolTable::files.
  uint32_t targetFile = none, typeFile = none;
  // A position in SymbolTable::hovers.
  uint32_t hover = none;
  Kind kind = TypeName;
  uint8_t roles = 0;
  // The same in every unit and in every version of the files, or zero.
  // The owner is the operation of the interface that a method implements.
  uint64_t id = 0, owner = 0, container = 0;
  std::string name, detail;

  bool is(Role role) const { return roles & role; }
  bool inOutline() const {
    return is(Implementation) || (is(Declaration) && kind != Parameter && kind != TypeParameter &&
                                  !(kind == Variable && is(Local)));
  }
  std::string label() const { return is(Implementation) ? "impl " + name : name; }
  void fields(auto &archive) {
    archive(use, target, type, targetFile, typeFile, hover, kind, roles, id, owner, container, name,
            detail);
  }
};

struct SymbolTable {
  std::vector<std::string> files, hovers;
  std::vector<Symbol> symbols;
  // Several files declare the same thing, and each one alone gives it its own name.
  std::set<std::pair<uint64_t, uint64_t>> same;
  void fields(auto &archive) { archive(files, hovers, symbols, same); }
};

struct MacroUse {
  clang::SourceLocation use;
  const clang::MacroInfo *macro;
};
std::unique_ptr<clang::PPCallbacks> recordMacros(clang::SourceManager &, std::vector<MacroUse> &);

// LSP counts UTF-16 units.
int utf16Width(llvm::StringRef text);
llvm::lsp::Position position(const clang::SourceManager &, clang::SourceLocation);
std::string absolutePath(llvm::StringRef name);
// The folder that the names of the files start from, so that a copy of the project has the same
// ones. Empty if nothing marks it.
std::string projectRoot(llvm::StringRef file);
// The path inside the root, or the whole one.
llvm::StringRef insideRoot(llvm::StringRef root, llvm::StringRef path);
// Hidden folders have tools and caches, not sources of the project.
bool isProjectFile(llvm::StringRef root, llvm::StringRef path);
// Where the file writes a token, also as an argument of a macro.
clang::SourceLocation writtenLocation(const clang::SourceManager &, clang::SourceLocation);
std::string declarator(clang::QualType, llvm::StringRef name, const clang::PrintingPolicy &);
void visitOperationBodies(const Unit &, llvm::function_ref<void(clang::FunctionDecl *)>);
std::string signature(const clang::FunctionDecl *, llvm::StringRef name,
                      const clang::PrintingPolicy &);

struct SymbolRequest {
  std::string root;
  // Texts for a person. An index does without them.
  bool details = false;
  llvm::DenseMap<clang::FileID, SymbolTable *> files;
};
void collectSymbols(clang::ASTContext &, Unit &, llvm::ArrayRef<MacroUse>,
                    llvm::ArrayRef<Reference>, const SymbolRequest &);
} // namespace celta
