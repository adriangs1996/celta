#pragma once
#include "process.h"
#include "symbols.h"
#include "clang/Frontend/FrontendAction.h"
#include "clang/Tooling/CompilationDatabase.h"
#include "llvm/Support/Chrono.h"

// What the editor asks about one document, computed apart from the server.
struct Item {
  std::string name;
  llvm::lsp::CompletionItemKind kind;
  std::string detail;
  void fields(auto &archive) { archive(name, kind, detail); }
};

struct TextEdit {
  llvm::lsp::Range range;
  std::string text;
  void fields(auto &archive) { archive(range, text); }
};

struct Fix {
  // Where the editor offers it.
  llvm::lsp::Range block;
  std::string title;
  std::vector<TextEdit> edits;
  void fields(auto &archive) { archive(block, title, edits); }
};

struct Problem {
  struct Note {
    std::string file;
    llvm::lsp::Range range;
    std::string message;
    void fields(auto &archive) { archive(file, range, message); }
  };
  llvm::lsp::Range range;
  llvm::lsp::DiagnosticSeverity severity;
  std::string message, code;
  std::vector<Note> notes;
  void fields(auto &archive) { archive(range, severity, message, code, notes); }
};

// What follows a namespace, a type or a variable.
struct Listing {
  std::string name;
  llvm::lsp::Position place;
  std::vector<Item> items;
  void fields(auto &archive) { archive(name, place, items); }
};

struct Hint {
  llvm::lsp::Position place;
  llvm::lsp::InlayHintKind kind;
  std::string text;
  void fields(auto &archive) { archive(place, kind, text); }
};

struct Analysis {
  celta::SymbolTable table;
  std::vector<Problem> problems;
  std::vector<Fix> fixes;
  std::vector<Listing> spaces, types, variables;
  std::vector<Hint> hints;
  std::set<std::string> dependencies;
  // An include that was not found can appear later.
  bool missing = false;
  void fields(auto &archive) {
    archive(table, problems, fixes, spaces, types, variables, hints, dependencies, missing);
  }
};


struct Completion {
  std::vector<Item> items;
  std::vector<std::string> signatures;
  // Where each parameter is inside its signature, in UTF-16 units.
  std::vector<std::vector<llvm::lsp::Range>> parameters;
  uint32_t active = 0;
  void fields(auto &archive) { archive(items, signatures, parameters, active); }
};

// How a project compiles each file.
class Project {
  std::unique_ptr<clang::tooling::CompilationDatabase> database;
  // The sources that the project compiles as Celta, those with the longest commands first.
  std::vector<clang::tooling::CompileCommand> sources;
  // The source that lends its command to a header.
  std::map<std::string, std::string> lenders;
  llvm::sys::TimePoint<> loaded;
  // The root of each folder, as the commands write it and without symbolic links.
  std::map<std::string, std::pair<std::string, std::string>> roots;

  // Makes the command use real paths.
  const std::string &resolve(clang::tooling::CompileCommand &command);
  std::string lender(const std::string &path);
  std::vector<clang::tooling::CompileCommand> commandsOf(const std::string &path);

public:
  std::string directory, include;
  // The folder that has most of the sources, and the sources that are not Celta.
  std::string root;
  std::vector<std::string> others;

  Project(llvm::StringRef include, llvm::StringRef directory)
      : directory(directory), include(include) {}
  // The compiler of the project knows its own std. Another version reports errors of its own.
  std::string otherCompiler() const;
  // Reads the commands if they changed. The previous ones serve while a build writes them.
  // Without a folder it looks for them in the current one until they appear.
  bool load(std::string &error, bool &changed);
  llvm::ArrayRef<clang::tooling::CompileCommand> celtaCommands() const { return sources; }
  // Nothing if the project does not know the file, unless the editor says that it is Celta.
  bool hasCommands() const { return database != nullptr; }
  std::optional<clang::tooling::CompileCommand> command(const std::string &path, bool celta);
};

using Texts = std::map<std::string, llvm::StringRef>;
void compile(const Project &, const clang::tooling::CompileCommand &, const std::string &path,
             const Texts &, clang::DiagnosticConsumer &,
             llvm::function_ref<std::unique_ptr<clang::FrontendAction>()>,
             llvm::ArrayRef<std::string> options = {},
             llvm::IntrusiveRefCntPtr<llvm::vfs::FileSystem> files = nullptr);

// A process that analyzes the headers of a document once, and what follows them for each text.
namespace host {
enum Kind : uint32_t {
  // From the server. A cancelled job has no answer.
  Analyze,
  Complete,
  Cancel,
  // To the server. An empty answer means that the analysis crashed.
  Answer,
  // The point was not reached. The data is the last one that can be used and what was wrong.
  Unreached
};
struct Request {
  std::string text;
  // For a completion, where it is and what is written of the name.
  uint32_t offset = 0;
  std::string prefix;
  void fields(auto &archive) { archive(text, offset, prefix); }
};
struct Setup {
  const Project &project;
  clang::tooling::CompileCommand command;
  std::string path, root;
  const Texts &texts;
  // Up to here the text of every request is the same.
  uint32_t point;
  size_t capacity;
};
// After the last include that comes before any code.
uint32_t pointOf(llvm::StringRef text);
void run(const Setup &, Channel &server);
} // namespace host
