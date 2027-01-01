#include "cache.h"
#include "link.h"
#include "wire.h"
#include "clang/CodeGen/CodeGenAction.h"
#include "clang/Driver/Compilation.h"
#include "clang/Driver/Driver.h"
#include "clang/Lex/Preprocessor.h"
#include "clang/Options/Options.h"
#include "clang/Tooling/Tooling.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Analysis/TargetLibraryInfo.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Module.h"
#include "llvm/Linker/Linker.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Parallel.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Threading.h"
#include "llvm/Support/VirtualFileSystem.h"
#include <chrono>
#include <mutex>
#include <queue>
#ifdef CELTA_WITH_LLD
#include "lld/Common/Driver.h"
#ifdef __APPLE__
LLD_HAS_DRIVER(macho)
#else
LLD_HAS_DRIVER(elf)
#endif
#endif

namespace celta {
namespace {
using namespace clang;
using namespace llvm;

// Only consume temporary objects. Other job graphs, side outputs and explicit
// linker selections belong to the normal Clang driver.
bool simple(StringRef arg) {
#ifndef __APPLE__
  if (arg == "-fuse-ld=lld")
    return true;
#endif
  return !arg.starts_with("-") || arg == "-o" || arg == "-fcelta" || arg == "-pthread" ||
         arg == "-isysroot" || arg == "-isystem" || arg == "-arch" || arg == "-include" ||
         arg == "-fno-strict-aliasing" || arg == "-fPIC" || arg == "-fPIE" || arg == "-fwrapv" ||
         arg == "-fno-finite-loops" || arg == "-fdefer-ts" || arg == "-fvisibility=hidden" ||
         arg == "-fno-strict-float-cast-overflow" || arg.starts_with("-fsanitize-trap=") ||
         (arg.starts_with("-fsanitize=") && !arg.contains("address") && !arg.contains("thread") &&
          !arg.contains("memory")) ||
         arg.starts_with("-std=") || arg.starts_with("-O") || arg.starts_with("-I") ||
         arg.starts_with("-D") || arg.starts_with("-U") || arg.starts_with("-L") ||
         arg.starts_with("-l") || arg.starts_with("-march=") || arg.starts_with("-mcpu=") ||
         (arg.starts_with("-W") && !arg.starts_with("-Wl,") && !arg.starts_with("-Wp,") &&
          !arg.starts_with("-Wa,"));
}

// One immutable copy of each header per build, including the bytes used for its digest.
struct Snapshot {
  struct Entry {
    std::once_flag once;
    ErrorOr<vfs::Status> info = std::errc::no_such_file_or_directory;
    std::unique_ptr<MemoryBuffer> bytes;
    std::string key;

    void read(StringRef path) {
      auto fs = vfs::getRealFileSystem();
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

  std::mutex mutex;
  std::map<std::string, Entry> files;

  const Entry &get(const std::string &path) {
    std::unique_lock lock(mutex);
    auto &entry = files[path];
    lock.unlock();
    std::call_once(entry.once, [&] { entry.read(path); });
    return entry;
  }
};

// Empty callers are roots, including escaped addresses and references from data.
struct Summary {
  std::vector<std::string> candidates;
  std::vector<std::pair<std::string, std::string>> edges;
  uint8_t opaque = 0;

  void collect(const llvm::Module &ir) {
    opaque = ir.hasModuleInlineAsm() || !ir.alias_empty() || !ir.ifunc_empty();
    auto label = [&](StringRef name) {
      if (!name.consume_front("\01"))
        return false;
      // Darwin headers use explicit assembler labels even for libc declarations.
      if (char prefix = ir.getDataLayout().getGlobalPrefix(); prefix && name.starts_with(prefix))
        name = name.drop_front();
      edges.emplace_back("", name.str());
      return true;
    };
    for (auto &global : ir.globals()) {
      label(global.getName());
      if (global.getName().starts_with("celta.embedded"))
        opaque = true;
    }
    TargetLibraryInfoImpl libraries(ir.getTargetTriple());
    for (auto &fn : ir) {
      auto name = fn.getName();
      for (auto &block : fn)
        for (auto &inst : block)
          if (auto *call = dyn_cast<CallBase>(&inst); call && call->isInlineAsm())
            opaque = true;
      if (fn.hasLocalLinkage() || fn.isIntrinsic())
        continue;
      if (label(name)) {
        edges.emplace_back("", name.str());
        continue;
      }
      LibFunc builtin;
      if (!fn.isDeclaration()) {
        if (fn.hasExternalLinkage() && fn.hasHiddenVisibility() && !fn.hasSection() &&
            !fn.hasComdat() && name != "main" && !name.starts_with("_") &&
            !libraries.getLibFunc(name, builtin))
          candidates.push_back(name.str());
        else
          edges.emplace_back("", name.str());
      }
      for (auto &use : fn.uses()) {
        auto *call = dyn_cast<CallBase>(use.getUser());
        if (!call || !call->isCallee(&use) || call->getFunction()->hasLocalLinkage()) {
          edges.emplace_back("", name.str());
          break;
        }
        edges.emplace_back(call->getFunction()->getName().str(), name.str());
      }
    }
  }
};

struct Manifest {
  std::vector<std::string> objects, removed;
  uint64_t micros = 0;
  Summary summary;

  template <class IO> void fields(IO &io) {
    io(micros, objects, removed, summary.opaque, summary.candidates, summary.edges);
  }
};

// A newly created header earlier on the search path invalidates the old answer too.
class Inputs final : public vfs::ProxyFileSystem {
  Snapshot &snapshot;
  std::map<std::string, const Snapshot::Entry *> files;

  const Snapshot::Entry &observe(const Twine &path) {
    auto [it, fresh] = files.try_emplace(path.str());
    if (fresh) {
      it->second = &snapshot.get(it->first);
      if (it->second->key.empty())
        reusable = false;
    }
    return *it->second;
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
    reusable = false;
    return ProxyFileSystem::dir_begin(dir, error);
  }

  bool lookup(StringRef file, Manifest &manifest) {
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

  void store(StringRef file, Manifest manifest) {
    if (!reusable || files.empty())
      return;
    Writer write;
    for (auto &object : manifest.objects)
      object = sys::path::filename(object).str();
    write(manifest);
    for (auto &[path, entry] : files)
      write(path, entry->key);
    // The IR cache already owns the objects if the manifest cannot be saved.
    replaceFile(file, digest(write.data) + write.data);
  }
};

struct Group {
  std::vector<std::shared_ptr<CompilerInvocation>> sources;
  uint64_t bytes = 0;
  size_t pending = 0;
  std::string file;
  Manifest manifest;
  IntrusiveRefCntPtr<Inputs> inputs;
  std::unique_ptr<LLVMContext> context;
  std::unique_ptr<llvm::Module> program;
  std::unique_ptr<CompilerInstance> compiler;

  void lookup(StringRef cache, StringRef key, Snapshot &snapshot, bool closed) {
    inputs = makeIntrusiveRefCnt<Inputs>(snapshot);
    Writer command;
    SmallString<256> cwd;
    if (sys::fs::current_path(cwd))
      inputs->reusable = false;
    command(key.str(), cwd.str().str(), closed);
    for (auto &invocation : sources) {
      invocation->getFrontendOpts().OutputFile.clear();
      command(invocation->getCC1CommandLine());
    }
    file = (cache + "/llvmcache-" + digest(command.data) + ".inputs").str();
    if (inputs->reusable)
      inputs->lookup(file, manifest);
  }

  bool parse(const Session &base) {
    context = std::make_unique<LLVMContext>();
    for (auto &invocation : sources) {
      compiler = std::make_unique<CompilerInstance>(invocation);
      compiler->createVirtualFileSystem(inputs);
      compiler->createDiagnostics();
      compiler->getFrontendOpts().ProgramAction = frontend::EmitLLVMOnly;
      compiler->getCodeGenOpts().DisableLLVMPasses = true;
      auto action = std::make_unique<EmitLLVMOnlyAction>(context.get());
      auto &code = *action;
      auto session = base;
      std::unique_ptr<FrontendAction> frontend = std::move(action);
      if (compiler->getLangOpts().Celta)
        frontend = withDialect(std::move(frontend), &session);
      if (!compiler->ExecuteAction(*frontend))
        return false;
      if (compiler->getDiagnostics().getNumWarnings() ||
          compiler->getPreprocessor().SawDateOrTime())
        inputs->reusable = false;
      auto ir = code.takeModule();
      if (!ir)
        return false;
      if (compiler->getLangOpts().Celta)
        session.finish(*ir);
      if (!program)
        program = std::move(ir);
      else if (Linker::linkModules(*program, std::move(ir)))
        return false;
    }
    compiler->getCodeGenOpts().DisableLLVMPasses = false;
    return true;
  }

  bool emit(const Session &base, StringRef cache, StringRef key, const StringSet<> &dead) {
    std::vector<std::string> removed;
    for (auto &name : manifest.summary.candidates)
      if (dead.contains(name))
        removed.push_back(name);
    if (!program) {
      if (removed == manifest.removed)
        return true;
      // Another group changed its callers while this group's sources stayed identical.
      if (!parse(base))
        return false;
    }
    for (auto &name : removed) {
      auto *fn = program->getFunction(name);
      if (!fn) {
        errs() << "celta: inconsistent cached definition of " << name << "\n";
        return false;
      }
      fn->deleteBody();
    }
    manifest.removed = std::move(removed);
    manifest.objects.clear();
    auto start = std::chrono::steady_clock::now();
    if (!emitParts(*compiler, *program, cache, key, manifest.objects))
      return false;
    auto elapsed = std::chrono::steady_clock::now() - start;
    manifest.micros = std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
    if (!compiler->getDiagnostics().getNumWarnings())
      inputs->store(file, manifest);
    compiler.reset();
    program.reset();
    context.reset();
    return true;
  }
};

// Liveness only grows. Start LLVM as soon as every candidate in a group is live.
// A negative answer must wait until all summaries, including cache hits, are in.
struct Reachability {
  struct Symbol {
    Group *owner = nullptr;
    SmallVector<StringRef, 2> calls;
    bool live = false;
  };
  StringMap<Symbol> symbols;
  bool opaque = false;

  SmallVector<Group *> add(Group &group) {
    auto &summary = group.manifest.summary;
    opaque |= summary.opaque;
    if (opaque)
      return {&group};
    SmallVector<Group *> ready;
    SmallVector<StringRef> work;
    for (auto &name : summary.candidates) {
      auto &symbol = symbols[name];
      if (symbol.owner) {
        work.push_back(name); // Keep duplicate definitions for the linker's diagnostic.
      } else {
        symbol.owner = &group;
        if (!symbol.live)
          ++group.pending;
      }
    }
    if (!group.pending)
      ready.push_back(&group);
    for (auto &[caller, callee] : summary.edges) {
      if (caller.empty() || symbols[caller].live)
        work.push_back(callee);
      else
        symbols[caller].calls.push_back(callee);
    }
    while (!work.empty()) {
      auto &symbol = symbols[work.pop_back_val()];
      if (symbol.live)
        continue;
      symbol.live = true;
      llvm::append_range(work, symbol.calls);
      if (symbol.owner && !--symbol.owner->pending)
        ready.push_back(symbol.owner);
    }
    return ready;
  }

  StringSet<> unreachable() const {
    StringSet<> dead;
    if (!opaque)
      for (auto &entry : symbols)
        if (entry.second.owner && !entry.second.live)
          dead.insert(entry.getKey());
    return dead;
  }
};

// A single summary may unblock many expensive backends. Return them to the
// same queue as the frontends, keeping their original positions in the link.
bool schedule(MutableArrayRef<Group> groups, unsigned workers, bool closed, const Session &base,
              StringRef cache, StringRef key) {
  Reachability graph;
  std::mutex mutex;
  std::priority_queue<std::pair<uint64_t, Group *>> work;
  auto enqueue = [&](Group &group) {
    auto micros = group.manifest.micros;
    work.emplace(micros ? micros : group.bytes, &group);
  };
  auto ready = [&](Group &group) {
    for (auto *job : graph.add(group))
      enqueue(*job);
  };
  for (auto &group : groups) {
    if (group.manifest.objects.empty())
      enqueue(group);
    else if (closed)
      ready(group);
  }

  std::atomic<bool> failed = false;
  StringSet<> dead;
  parallelFor(0, std::min<size_t>(workers, groups.size()), [&](size_t) {
    while (!failed) {
      std::unique_lock lock(mutex);
      if (work.empty())
        return;
      auto &group = *work.top().second;
      work.pop();
      lock.unlock();
      if (!group.program && group.manifest.objects.empty()) {
        if (!group.parse(base)) {
          failed = true;
          return;
        }
        if (closed) {
          group.manifest.summary.collect(*group.program);
          lock.lock();
          ready(group);
          continue;
        }
      }
      if (!group.emit(base, cache, key, dead))
        failed = true;
    }
  });
  if (!failed && llvm::any_of(groups, [](Group &g) { return g.pending; })) {
    dead = graph.unreachable();
    parallelForEach(groups, [&](Group &group) {
      if (group.pending && !group.emit(base, cache, key, dead))
        failed = true;
    });
  }
  return !failed;
}

int linkProgram(clang::driver::Compilation &jobs, clang::driver::Command &link) {
#ifdef CELTA_WITH_LLD
#ifdef __APPLE__
  SmallVector<const char *> args{"ld64.lld"};
  lld::DriverDef native{lld::Darwin, &lld::macho::link};
#else
  SmallVector<const char *> args{"ld.lld"};
  lld::DriverDef native{lld::Gnu, &lld::elf::link};
#endif
  llvm::append_range(args, link.getArguments());
  auto result = lld::lldMain(args, outs(), errs(), {native});
  if (!result.canRunAgain)
    std::_Exit(1);
  return result.retCode;
#else
  const clang::driver::Command *failed = nullptr;
  return jobs.ExecuteCommand(link, failed);
#endif
}
} // namespace

std::optional<int> buildProgram(clang::driver::Compilation &jobs, Prepare prepare,
                                ArrayRef<const char *> commandLine, const Session &base) {
  auto &commands = jobs.getJobs().getJobs();
  if (commands.empty() || !isa<clang::driver::LinkJobAction>(commands.back()->getSource()) ||
      !base.indexed.empty() || !llvm::all_of(commandLine, simple))
    return std::nullopt;
  auto &link = *commands.back();
  auto args = link.getArguments();
  std::vector<std::shared_ptr<CompilerInvocation>> sources;
  size_t first = 0;
  for (auto &job : ArrayRef(commands).drop_back()) {
    auto &flags = job->getArguments();
    if (flags.empty() || StringRef(flags.front()) != "-cc1" ||
        !llvm::is_contained(flags, StringRef("-emit-obj")) || job->getOutputFilenames().size() != 1)
      return std::nullopt;
    auto &file = job->getOutputFilenames().front();
    if (sources.empty())
      first = llvm::find(args, file) - args.begin();
    size_t index = first + sources.size();
    if (index >= args.size() || file != args[index])
      return std::nullopt;
    auto &diags = jobs.getDriver().getDiags();
    std::shared_ptr<CompilerInvocation> invocation(
        tooling::newInvocation(&diags, flags, commandLine.front()));
    if (!invocation || diags.hasErrorOccurred())
      return 1;
    auto &inputs = invocation->getFrontendOpts().Inputs;
    if (inputs.size() != 1 || inputs.front().getKind().getLanguage() != Language::C ||
        invocation->getCodeGenOpts().OptimizationLevel == 0)
      return std::nullopt;
    sources.push_back(std::move(invocation));
  }

  if (!sources.empty()) {
    std::string error;
    auto cache = cacheDirectory(error);
    auto key = compilerStamp();
    if (!cache || !sys::fs::can_write(*cache) || key.empty())
      return std::nullopt;
    for (auto &option : base.options)
      key += "\n" + option;
    unsigned workers = std::max(1u, llvm::hardware_concurrency().compute_thread_count());
    // Bound the IR invalidated by an edit and keep large sources off the critical path.
    std::vector<Group> groups;
    for (auto &source : sources) {
      uint64_t bytes = 0;
      sys::fs::file_size(source->getFrontendOpts().Inputs[0].getFile(), bytes);
      if (groups.empty() || groups.back().sources.size() == 3 ||
          (sources.size() > workers && groups.back().bytes + bytes > 32 * 1024))
        groups.emplace_back();
      groups.back().bytes += bytes;
      groups.back().sources.push_back(std::move(source));
    }
    // A native object or library can refer to any hidden definition.
    auto &flags = jobs.getArgs();
    bool closed = flags.getAllArgValues(clang::options::OPT_INPUT).size() == sources.size() &&
                  !flags.hasArg(clang::options::OPT_L) &&
                  llvm::all_of(flags.getAllArgValues(clang::options::OPT_l),
                               [](StringRef name) { return name == "m" || name == "c"; });
    Snapshot snapshot;
    parallelForEach(groups, [&](Group &group) { group.lookup(*cache, key, snapshot, closed); });
    if (!schedule(groups, workers, closed, base, *cache, key))
      return 1;
    SmallVector<const char *> objects;
    for (auto &group : groups)
      for (auto &object : group.manifest.objects)
        objects.push_back(jobs.getArgs().MakeArgString(object));
    args.erase(args.begin() + first, args.begin() + first + sources.size());
    args.insert(args.begin() + first, objects.begin(), objects.end());
    link.replaceArguments(args);
  }
  if (!addInstances(jobs, link, prepare))
    return 1;
  return linkProgram(jobs, link) != 0;
}
} // namespace celta
