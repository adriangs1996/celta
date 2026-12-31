#include "index.h"
#include "cache.h"
#include "clang/Frontend/CompilerInstance.h"
#include "clang/Sema/Sema.h"
#include "clang/Sema/SemaConsumer.h"
#include "llvm/Support/CachePruning.h"
#include "llvm/Support/CrashRecoveryContext.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"

namespace celta {
using namespace clang;
namespace path = llvm::sys::path;
namespace fs = llvm::sys::fs;

FileIndex::FileIndex(const SymbolTable &table) : same(table.same) {
  llvm::DenseMap<uint64_t, uint32_t> positions;
  for (auto &symbol : table.symbols) {
    if (!symbol.id || symbol.is(Symbol::Local))
      continue;
    auto [it, fresh] = positions.try_emplace(symbol.id, names.size());
    if (fresh)
      names.push_back({symbol.id, symbol.owner, symbol.name, symbol.detail, symbol.kind,
                       symbol.is(Symbol::Inside)});
    auto &range = symbol.use;
    uses.push_back({it->second, Symbol::none, uint32_t(range.start.line),
                    uint16_t(range.start.character),
                    uint16_t(range.end.character - range.start.character), symbol.roles});
  }
  auto use = uses.begin();
  for (auto &symbol : table.symbols)
    if (symbol.id && !symbol.is(Symbol::Local)) {
      if (auto it = positions.find(symbol.container); it != positions.end())
        use->container = it->second;
      ++use;
    }
}

std::string commandKey(StringRef root, ArrayRef<std::string> arguments, StringRef directory) {
  static constexpr StringRef separate[] = {"-D",       "-U",       "-I",      "-isystem",
                                           "-iquote",  "-include", "-x",      "-target",
                                           "-arch",    "-isysroot", "-idirafter"};
  static constexpr StringRef joined[] = {"-D",   "-U",       "-I",         "-isystem", "-iquote",
                                         "-std", "--target", "--sysroot=", "-idirafter"};
  auto prefix = (root + "/").str();
  std::string key;
  auto add = [&](StringRef text) {
    key += llvm::join(llvm::split(text, prefix), "");
    key += '\0';
  };
  // The folder of the build only matters for the paths that start from it.
  auto addPath = [&](StringRef flag, StringRef value) {
    llvm::SmallString<256> file(value);
    if (flag != "-D" && flag != "-U" && flag != "-x" && flag != "-target" && flag != "-arch") {
      path::make_absolute(directory, file);
      path::remove_dots(file, true);
    }
    add(flag);
    add(file);
  };
  for (size_t i = 0; i < arguments.size(); ++i) {
    StringRef arg = arguments[i];
    if (llvm::is_contained(separate, arg) && i + 1 < arguments.size()) {
      addPath(arg, arguments[++i]);
      continue;
    }
    for (auto flag : joined)
      if (arg.starts_with(flag)) {
        bool folder = flag.starts_with("-I") || flag.starts_with("-i");
        folder ? addPath(flag, arg.drop_front(flag.size())) : add(arg);
        break;
      }
  }
  return digest(key);
}

std::string indexKey(StringRef path, StringRef content, StringRef command) {
  static const std::string stamp = compilerStamp();
  return digest((stamp + "\n" + path + "\n" + command + "\n" + digest(content)).str());
}

std::string indexDirectory() {
  std::string error;
  auto cache = cacheDirectory(error);
  if (!cache || compilerStamp().empty())
    return {};
  *cache += "/index";
  return fs::create_directories(*cache) ? std::string() : *cache;
}

static constexpr int variants = 4;
static std::string entry(StringRef directory, StringRef key, int variant) {
  // The name that the pruning of LLVM looks for.
  return (directory + "/llvmcache-" + key + "-" + Twine(variant)).str();
}

std::vector<FileIndex> loadIndex(StringRef directory, StringRef key) {
  std::vector<FileIndex> found;
  for (int i = 0; i < variants; ++i) {
    auto file = llvm::MemoryBuffer::getFile(entry(directory, key, i), false, false);
    if (!file)
      break;
    auto [data, sum] = StringRef((*file)->getBuffer()).rsplit('\n');
    FileIndex index;
    if (Reader read{data}; digest(data) == sum && read(index))
      found.push_back(std::move(index));
  }
  return found;
}

bool hasIndex(StringRef directory, StringRef key) {
  return fs::exists(entry(directory, key, 0));
}

void storeIndex(StringRef directory, StringRef key, const FileIndex &index) {
  Writer write;
  write(index);
  write.data += "\n" + digest(write.data);
  int free = 0;
  for (int i = 0; i < variants; ++i) {
    auto file = llvm::MemoryBuffer::getFile(entry(directory, key, i), false, false);
    if (!file) {
      free = i;
      break;
    }
    if ((*file)->getBuffer() == write.data)
      return;
  }
  // Without the entry, the server analyzes the file.
  (void)replaceFile(entry(directory, key, free), write.data);
}

void pruneIndex(StringRef directory) {
  llvm::CachePruningPolicy policy;
  policy.Expiration = std::chrono::hours(24 * 30);
  policy.MaxSizeBytes = uint64_t(2) << 30;
  llvm::consumeError(llvm::pruneCache(directory, policy).takeError());
}

namespace {
struct Indexer : SemaConsumer {
  CompilerInstance &compiler;
  IndexRequest request;
  struct File {
    std::string path, key;
    SymbolTable table;
  };
  std::map<FileID, File> files;
  llvm::DenseSet<FileID> known;
  std::vector<MacroUse> macros;
  SmallVector<Reference> references;
  Unit *unit = nullptr;

  Indexer(CompilerInstance &compiler, IndexRequest request)
      : compiler(compiler), request(std::move(request)) {
    compiler.getPreprocessor().addPPCallbacks(recordMacros(compiler.getSourceManager(), macros));
  }

  void InitializeSema(Sema &S) override {
    unit = &celta::unit(S);
    unit->references = &references;
    if (request.skipBodies)
      unit->skipBody = [this](SourceLocation loc) {
        auto &sm = compiler.getSourceManager();
        return !wanted(sm.getFileID(sm.getExpansionLoc(loc)));
      };
  }

  // Decides once for each file, when something first needs it.
  bool wanted(FileID id) {
    if (!known.insert(id).second)
      return files.contains(id);
    auto &sm = compiler.getSourceManager();
    auto entry = sm.getFileEntryRefForID(id);
    auto path = entry ? absolutePath(entry->getName()) : std::string();
    if (!isProjectFile(request.root, path))
      return false;
    auto inside = insideRoot(request.root, path);
    bool main = id == sm.getMainFileID();
    auto key = indexKey(inside, sm.getBufferData(id), main ? request.command : "");
    if (!main && !request.claim(key))
      return false;
    files[id] = {inside.str(), key, {}};
    return true;
  }

  void HandleTranslationUnit(ASTContext &ctx) override {
    // A failure here cannot cost the object that somebody compiles.
    llvm::CrashRecoveryContext().RunSafely([&] { collect(ctx); });
  }

  void collect(ASTContext &ctx) {
    auto &sm = ctx.getSourceManager();
    std::set<std::string> includes;
    for (unsigned i = 0; i < sm.local_sloc_entry_size(); ++i) {
      auto &entry = sm.getLocalSLocEntry(i);
      if (!entry.isFile() || entry.getFile().getIncludeLoc().isInvalid())
        continue;
      auto id = sm.getFileID(SourceLocation::getFromRawEncoding(entry.getOffset()));
      wanted(id);
      if (auto file = sm.getFileEntryRefForID(id))
        if (auto path = absolutePath(file->getName()); isProjectFile(request.root, path))
          includes.insert(insideRoot(request.root, path).str());
    }
    wanted(sm.getMainFileID());
    SymbolRequest symbols;
    symbols.root = request.root;
    for (auto &[id, file] : files)
      symbols.files[id] = &file.table;
    collectSymbols(ctx, *unit, macros, references, symbols);
    for (auto &[id, file] : files) {
      FileIndex index(file.table);
      index.broken = compiler.getDiagnostics().hasErrorOccurred();
      if (id == sm.getMainFileID())
        index.includes.assign(includes.begin(), includes.end());
      request.done(file.path, file.key, std::move(index));
    }
  }
};
} // namespace

std::unique_ptr<ASTConsumer> indexFiles(CompilerInstance &compiler, IndexRequest request) {
  return std::make_unique<Indexer>(compiler, std::move(request));
}

std::unique_ptr<ASTConsumer> writeIndex(CompilerInstance &compiler, StringRef file,
                                        ArrayRef<std::string> arguments) {
  auto directory = indexDirectory();
  llvm::SmallString<256> folder;
  if (directory.empty() || fs::current_path(folder))
    return nullptr;
  pruneIndex(directory);
  IndexRequest request;
  request.root = projectRoot(absolutePath(file));
  request.command = commandKey(request.root, arguments, folder);
  request.claim = [=](StringRef key) { return !hasIndex(directory, key); };
  request.done = [=](StringRef, StringRef key, FileIndex index) {
    if (!index.broken)
      storeIndex(directory, key, index);
  };
  return indexFiles(compiler, std::move(request));
}
} // namespace celta
