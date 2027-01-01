#include "link.h"
#include "bundle.h"
#include "cache.h"
#include "consumers.h"
#include "clang/Driver/Compilation.h"
#include "clang/Driver/ToolChain.h"
#include "clang/Options/Options.h"
#include "llvm/ADT/ScopeExit.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/BinaryFormat/Magic.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/LegacyPassManager.h"
#include "llvm/IR/Module.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Object/Archive.h"
#include "llvm/Object/IRObjectFile.h"
#include "llvm/Object/ArchiveWriter.h"
#include "llvm/Object/MachO.h"
#include "llvm/Object/MachOUniversal.h"
#include "llvm/Object/ObjectFile.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Process.h"
#include "llvm/Support/Parallel.h"
#include "llvm/Target/TargetMachine.h"
#include "llvm/Target/TargetOptions.h"
#include <fcntl.h>
#include <map>
#include <set>
#include <sys/file.h>
#include <unistd.h>

namespace celta {
using namespace llvm;
namespace driver = clang::driver;
namespace path = sys::path;
namespace fs = sys::fs;
namespace opt = clang::options;

namespace {
bool complain(const Twine &text) {
  errs() << "celta: " << text << "\n";
  return false;
}

// Generating code follows the link: a debug program gets debug generics.
bool generatesCode(const llvm::opt::Arg &arg) {
  auto &option = arg.getOption();
  for (unsigned id : {opt::OPT_O_Group, opt::OPT_g_Group, opt::OPT_m_Group, opt::OPT_target,
                      opt::OPT_arch, opt::OPT_isysroot, opt::OPT__sysroot_EQ})
    if (option.matches(id))
      return true;
  StringRef name = arg.getSpelling();
  // It is in the group of what GCC does not have. The rest of that group, as coverage, counts each
  // instance twice.
  if (name.starts_with("-fsanitize") || name.starts_with("-fno-sanitize"))
    return true;
  if (!option.matches(opt::OPT_f_Group) || !name.consume_front("-f"))
    return false;
  name.consume_front("no-");
  for (StringRef prefix : {"lto", "omit-frame-pointer", "PI", "pi", "profile",
                           "coverage", "cs-profile", "stack-", "function-sections",
                           "data-sections", "unwind", "asynchronous-unwind"})
    if (name.starts_with(prefix))
      return true;
  return false;
}

std::vector<std::string> render(const llvm::opt::ArgList &args,
                                function_ref<bool(const llvm::opt::Arg &)> wanted) {
  llvm::opt::ArgStringList out;
  for (auto *arg : args)
    if (wanted(*arg)) {
      arg->claim();
      arg->render(args, out);
    }
  return {out.begin(), out.end()};
}

struct Found {
  Bundle bundle;
  std::string origin, key, results;
  std::unique_ptr<InstanceModule> active;
};

class Link {
  driver::Compilation &compilation;
  driver::Command &command;
  Prepare prepare;
  Triple triple;
  std::string cache, stamp;
  std::vector<std::string> options;
  std::map<std::string, std::unique_ptr<Found>> bundles;
  std::map<std::string, Found *> generics;
  std::vector<std::string> exported;
  std::map<std::string, std::string> done;
  // A request remembers the generics whose code led to it.
  struct Asked : Request {
    std::vector<std::string> origins;
  };
  std::vector<Asked> queue;
  std::vector<std::string> origins;
  std::set<std::string> asked;
  std::map<std::string, std::string> results, resultKeys;

  struct Member {
    std::vector<std::string> needs;
    bool active = false;
  };
  std::vector<Member> members;
  std::map<std::string, size_t> providers;
  std::map<std::string, Request> recipes;
  std::vector<std::string> roots;
  std::set<std::string> loaded;
  bool force = false;
  std::set<std::string> forced;

  // Native references survive optimization. The metadata only describes how to
  // satisfy them, including operations on private types from another module.
  void activate(size_t index) {
    auto &member = members[index];
    if (member.active)
      return;
    member.active = true;
    llvm::append_range(roots, member.needs);
  }

  void resolve() {
    while (!roots.empty()) {
      auto name = std::move(roots.back());
      roots.pop_back();
      if (auto it = providers.find(name); it != providers.end() && !loaded.contains(name))
        activate(it->second);
      if (auto it = recipes.find(name); it != recipes.end() && asked.insert(name).second)
        queue.push_back({it->second, origins});
    }
  }

  void symbols(const object::SymbolicFile &file, bool lazy) {
    members.emplace_back();
    auto index = members.size() - 1;
    for (auto symbol : file.symbols()) {
      using S = object::BasicSymbolRef;
      auto flags = symbol.getFlags();
      if (!flags) {
        consumeError(flags.takeError());
        continue;
      }
      if (!(*flags & S::SF_Global) || (*flags & S::SF_FormatSpecific))
        continue;
      std::string name;
      raw_string_ostream out(name);
      if (auto error = symbol.printName(out)) {
        consumeError(std::move(error));
        continue;
      }
      if (*flags & S::SF_Undefined) {
        if (!(*flags & S::SF_Weak))
          members.back().needs.push_back(name);
      } else if (lazy)
        providers.try_emplace(name, index);
      else
        loaded.insert(name);
    }
  }

  void addRequests(StringRef text) {
    auto index = members.size() - 1;
    bool indexed = false;
    while (!text.empty()) {
      auto [line, rest] = text.split('\n');
      text = rest;
      if (line.consume_front("!")) {
        providers.try_emplace(line.str(), index);
        indexed = true;
        continue;
      }
      auto [generic, shapes] = line.split(' ');
      if (generic.consume_front("=")) {
        auto [it, fresh] = results.try_emplace(generic.str(), shapes.str());
        if (!fresh && it->second != shapes)
          it->second.clear();
        continue;
      }
      if (shapes.empty())
        continue;
      Request request{generic.str(), shapes.str(), {}};
      auto symbol = request.symbol();
      recipes.try_emplace(symbol, request);
      if (generic.starts_with("@")) {
        resultKeys.try_emplace(generic.drop_front().str(), shapes.str());
        members.back().needs.push_back(symbol);
        if (!indexed)
          roots.push_back(symbol); // Older objects lack the deferred symbol index.
        indexed = false;
      }
    }
  }

  bool addBundles(StringRef data, StringRef origin, bool direct) {
    while (!data.empty()) {
      auto whole = data;
      auto found = std::make_unique<Found>();
      if (!Bundle::unpack(data, found->bundle))
        return complain(origin + ": unreadable generic bodies, rebuild it with this celta");
      auto packed = whole.drop_back(data.size());
      auto key = digest(packed);
      if (direct)
        exported.push_back(packed.str());
      if (bundles.contains(key))
        continue;
      found->origin = origin;
      found->key = key;
      for (auto &generic : found->bundle.generics) {
        auto [it, fresh] = generics.try_emplace(generic, found.get());
        if (!fresh)
          return complain("second body for " + generic + " in " + origin + ", the first is in " +
                          it->second->origin);
      }
      bundles.emplace(key, std::move(found));
    }
    return true;
  }

  bool addBitcode(MemoryBufferRef buffer, bool direct, bool lazy) {
    LLVMContext context;
    auto file = object::IRObjectFile::create(buffer, context);
    if (!file) {
      consumeError(file.takeError());
      return true;
    }
    symbols(**file, lazy);
    for (auto &module : (*file)->modules())
      for (auto &global : module.globals()) {
        auto section = global.getSection();
        auto *data = global.hasInitializer() ? dyn_cast<ConstantDataArray>(global.getInitializer())
                                             : nullptr;
        if (!data)
          continue;
        if (section.contains(sectionName(triple, Section::Requests)))
          addRequests(data->getRawDataValues());
        else if (section.contains(sectionName(triple, Section::Bodies)) &&
                 !addBundles(data->getRawDataValues(), buffer.getBufferIdentifier(), direct))
          return false;
      }
    if (!lazy)
      activate(members.size() - 1);
    return true;
  }

  bool addObject(const object::ObjectFile &object, StringRef origin, bool direct, bool lazy) {
    symbols(object, lazy);
    for (auto &section : object.sections()) {
      auto name = section.getName();
      if (!name) {
        consumeError(name.takeError());
        continue;
      }
      bool requests = *name == sectionName(triple, Section::Requests);
      bool bodies = *name == sectionName(triple, Section::Bodies);
      if (!requests && !bodies && *name != sectionName(triple, Section::Exported))
        continue;
      auto data = section.getContents();
      if (!data) {
        consumeError(data.takeError());
        continue;
      }
      if (requests)
        addRequests(*data);
      else if (!addBundles(*data, origin, direct && bodies))
        return false;
    }
    if (!lazy)
      activate(members.size() - 1);
    return true;
  }

  bool addInput(MemoryBufferRef buffer, bool direct, bool lazy = false) {
    auto ignore = [](Error error) {
      // The linker reports what it cannot read.
      consumeError(std::move(error));
      return true;
    };
    switch (identify_magic(buffer.getBuffer())) {
    case file_magic::bitcode:
      return addBitcode(buffer, direct, lazy);
    case file_magic::archive: {
      auto archive = object::Archive::create(buffer);
      if (!archive)
        return ignore(archive.takeError());
      Error error = Error::success();
      for (auto &child : (*archive)->children(error)) {
        auto member = child.getMemoryBufferRef();
        if (!member)
          return ignore(joinErrors(member.takeError(), std::move(error)));
        if (!addInput(*member, false, !force && !forced.contains(buffer.getBufferIdentifier().str()))) {
          consumeError(std::move(error));
          return false;
        }
      }
      return ignore(std::move(error));
    }
    case file_magic::macho_universal_binary: {
      auto universal = object::MachOUniversalBinary::create(buffer);
      if (!universal)
        return ignore(universal.takeError());
      auto arch = triple.getArchName();
      if (auto object = (*universal)->getMachOObjectForArch(arch))
        return addObject(**object, buffer.getBufferIdentifier(), direct, lazy);
      else
        consumeError(object.takeError());
      if (auto archive = (*universal)->getArchiveForArch(arch))
        return addInput((*archive)->getMemoryBufferRef(), false);
      else
        return ignore(archive.takeError());
    }
    case file_magic::elf_relocatable:
    case file_magic::elf_shared_object:
    case file_magic::macho_object:
    case file_magic::macho_dynamically_linked_shared_lib: {
      auto object = object::ObjectFile::createObjectFile(buffer);
      return object ? addObject(**object, buffer.getBufferIdentifier(), direct, lazy)
                    : ignore(object.takeError());
    }
    default:
      return true;
    }
  }

  bool addFile(StringRef file, bool direct) {
    auto buffer = MemoryBuffer::getFile(file, false, false);
    if (!buffer)
      return true;
    return addInput((*buffer)->getMemBufferRef(), direct);
  }

  bool readInputs() {
    std::vector<std::string> directories, libraries;
    auto &args = command.getArguments();
    // With forced loading the native linker can activate an otherwise unused member.
    force = llvm::any_of(args, [](StringRef arg) {
      return arg == "-all_load" || arg == "-ObjC";
    });
    bool whole = false;
    for (size_t i = 0; i < args.size(); ++i) {
      StringRef arg = args[i];
      if (arg == "--whole-archive")
        whole = true;
      else if (arg == "--no-whole-archive")
        whole = false;
      else if (arg == "-force_load" && i + 1 < args.size())
        forced.insert(args[++i]);
      else if (whole)
        forced.insert(arg.str());
    }
    if (!llvm::is_contained(args, StringRef("-shared")) &&
        !llvm::is_contained(args, StringRef("-dylib")))
      roots.push_back(triple.isOSDarwin() ? "_main" : "main");
    std::set<std::string> seen;
    for (size_t i = 0; i < args.size(); ++i) {
      StringRef arg = args[i];
      if ((arg == "-u" || arg == "-e" || arg == "--undefined") && i + 1 < args.size()) {
        roots.push_back(args[++i]);
      } else if (arg.consume_front("--undefined=") || arg.consume_front("--entry=")) {
        roots.push_back(arg.str());
      } else if (arg == "-o" || arg == "-lto_library" || arg == "-object_path_lto") {
        ++i;
      } else if (arg.starts_with("-L")) {
        directories.push_back(arg.drop_front(2).str());
      } else if (arg.starts_with("-l")) {
        libraries.push_back(arg.drop_front(2).str());
      } else if (!arg.starts_with("-") && fs::is_regular_file(arg) &&
                 seen.insert(arg.str()).second && !addFile(arg, true)) {
        return false;
      }
    }
    for (auto &library : libraries)
      for (auto &directory : directories)
        for (StringRef suffix : {".a", ".so", ".dylib"}) {
          SmallString<256> file(directory);
          path::append(file, "lib" + library + suffix);
          if (!fs::is_regular_file(file) || !seen.insert(file.str().str()).second)
            continue;
          if (forced.contains("-l" + library))
            forced.insert(file.str().str());
          if (!addFile(file, false))
            return false;
        }
    return true;
  }

  bool openCache() {
    std::string error;
    auto directory = cacheDirectory(error);
    if (!directory)
      return complain(error);
    cache = *directory;
    stamp = compilerStamp();
    return !stamp.empty() || complain("cannot read " + programPath());
  }

  std::string entry(StringRef key, StringRef suffix) {
    SmallString<256> file(cache);
    path::append(file, "llvmcache-" + key + suffix);
    return file.str().str();
  }

  bool writeFile(const std::string &file, StringRef content) {
    auto error = replaceFile(file, content);
    return !error || complain(file + ": " + error.message());
  }

  bool compile(ArrayRef<Request *> missing) {
    std::map<Found *, std::vector<Request *>> byModule;
    for (auto *request : missing)
      byModule[generics.at(request->generic)].push_back(request);
    std::vector<Found *> modules;
    for (auto &[module, requests] : byModule)
      modules.push_back(module);
    if (modules.size() == 1)
      return generate(modules.front(), byModule.at(modules.front()));
    std::atomic<bool> failed = false;
    parallelForEach(modules, [&](Found *module) {
      if (!generate(module, byModule.at(module)))
        failed = true;
    });
    return !failed;
  }

  bool reuse(Request &request) {
    auto ref = MemoryBuffer::getFile(request.output);
    if (!ref || (*ref)->getBufferSize() != 32 ||
        !llvm::all_of((*ref)->getBuffer(), llvm::isHexDigit))
      return false;
    auto path = entry((*ref)->getBuffer(), ".o");
    if (!fs::exists(path))
      return false;
    request.output = std::move(path);
    return true;
  }

  bool generate(Found *module, ArrayRef<Request *> batch) {
    // Independent links can request the same specializations before either publishes them.
    auto lock = entry(module->key, ".lock");
    int fd = open(lock.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    auto release = scope_exit([&] {
      if (fd >= 0)
        close(fd);
    });
    SmallVector<Request *> requests;
    if (fd >= 0 && !flock(fd, LOCK_EX)) {
      for (auto *request : batch)
        if (!reuse(*request))
          requests.push_back(request);
      if (requests.empty())
        return true;
    } else {
      // Publication is atomic even on filesystems without advisory locks.
      llvm::append_range(requests, batch);
    }
    auto &active = module->active;
    auto &bundle = module->bundle;
    if (!bundle.expand())
      return complain(module->origin + ": unreadable generic bodies");
    auto next = std::make_unique<InstanceModule>();
    auto &session = next->session;
    session.unit = bundle.unit;
    session.results = module->results;
    for (StringRef option : bundle.options) {
      // A linked library cannot load plugins into this process.
      if (!option.starts_with("-fplugin") && !option.starts_with("-fpass-plugin"))
        session.options.push_back(option.str());
    }
    llvm::append_range(session.options, options);
    auto key = stamp + "\n" + llvm::join(session.options, "\n");
    for (auto *request : requests)
      if (!active || !active->contains(*request))
        session.requests.push_back(*request);
      else if (!active->emit(*request, cache, key))
        return false;
    if (session.requests.empty())
      return true;
    if (!prepare(*next, bundle.text))
      return false;
    active = std::move(next);
    for (auto *request : requests)
      if (request->output.ends_with(".ref") && !active->emit(*request, cache, key))
        return false;
    return true;
  }

  // Every specialization of the unit needs the same factory bindings, even
  // when its code is generated in a later batch or read from the cache.
  bool bindResults() {
    for (auto &request : queue) {
      auto owner = generics.find(request.generic);
      if (owner == generics.end()) {
        if (request.generic.starts_with("@"))
          return complain("missing consumer for " + request.generic);
        continue;
      }
      auto found = resultKeys.find(owner->second->bundle.unit);
      if (found == resultKeys.end() || !owner->second->results.empty())
        continue;
      SmallVector<StringRef> keys;
      StringRef(found->second).split(keys, ';');
      std::vector<std::string> bindings;
      for (auto key : keys) {
        // > forwards to a factory, ? supplies its arguments and $ selects one.
        StringRef target = key;
        StringRef arguments;
        std::set<std::pair<StringRef, StringRef>> seen;
        while (true) {
          auto it = results.find(target.str());
          if (it == results.end())
            return complain("missing interface result for " + target);
          if (it->second.empty())
            return complain("conflicting interface results for " + target);
          if (!seen.emplace(target, arguments).second)
            return complain("recursive interface result for " + key);
          target = it->second;
          if (target.consume_front("$")) {
            unsigned index;
            SmallVector<StringRef> params;
            arguments.split(params, ';');
            if (target.getAsInteger(10, index) || index >= params.size() || params[index] == "*")
              return complain("invalid interface result parameter for " + key);
            target = params[index];
          }
          if (target.consume_front("?"))
            std::tie(target, arguments) = target.split(' ');
          else if (!target.consume_front(">"))
            break;
        }
        bindings.push_back(key.str() + "=" + target.str());
      }
      owner->second->results = llvm::join(bindings, ";");
    }
    return true;
  }

  bool generateAll() {
    auto common = stamp;
    for (auto &option : options)
      common += "\n" + option;
    while (!queue.empty()) {
      if (!bindResults())
        return false;
      std::vector<Request *> missing;
      std::vector<Asked> current;
      current.reserve(queue.size());
      for (auto &request : std::exchange(queue, {})) {
        auto owner = generics.find(request.generic);
        // The linker names it if something really calls it.
        if (owner == generics.end())
          continue;
        // Types cannot stop a recursion, so one that keeps changing them is endless.
        if (llvm::count(request.origins, request.generic) == 8)
          return complain("generic " + request.generic +
                          " keeps asking for larger types, last " + request.shapes);
        request.output =
            entry(digest(common + "\n" + owner->second->key + "\n" + owner->second->results + "\n" +
                         request.generic + " " + request.shapes),
                  ".ref");
        current.push_back(request);
        if (!reuse(current.back()))
          missing.push_back(&current.back());
      }
      if (!missing.empty() && !compile(missing))
        return false;
      for (auto &request : current) {
        done[request.symbol()] = request.output;
        origins = std::move(request.origins);
        origins.push_back(request.generic);
        if (!addFile(request.output, false))
          return false;
        resolve();
      }
    }
    return true;
  }

  // An archive, so that the linker only takes what the program reaches.
  std::optional<std::string> archive() {
    std::string names;
    for (auto &[symbol, file] : done)
      names += file + "\n";
    auto output = entry(digest(names), ".a");
    if (fs::exists(output))
      return output;
    std::vector<NewArchiveMember> members;
    for (auto &[symbol, file] : done) {
      auto member = NewArchiveMember::getFile(file, true);
      if (!member) {
        complain(toString(member.takeError()));
        return std::nullopt;
      }
      members.push_back(std::move(*member));
      members.back().MemberName = path::filename(file);
    }
    auto temporary = output + ".tmp" + std::to_string(sys::Process::getProcessId());
    auto kind = triple.isOSDarwin() ? object::Archive::K_DARWIN : object::Archive::K_GNU;
    if (auto error = writeArchive(temporary, members, SymtabWritingMode::NormalSymtab, kind, true,
                                  false)) {
      complain(toString(std::move(error)));
      return std::nullopt;
    }
    if (auto error = fs::rename(temporary, output)) {
      complain(output + ": " + error.message());
      return std::nullopt;
    }
    return output;
  }

  // A dynamic library offers its own bodies to the programs that link it.
  std::optional<std::string> exports() {
    std::string content;
    for (auto &bundle : exported)
      content += bundle;
    auto output = entry(digest(triple.str() + content), ".export.o");
    if (fs::exists(output))
      return output;
    LLVMContext context;
    Module M("celta", context);
    M.setTargetTriple(triple);
    // Only a command that also compiles has registered them.
    InitializeNativeTarget();
    InitializeNativeTargetAsmPrinter();
    std::string message;
    auto *target = TargetRegistry::lookupTarget(triple, message);
    if (!target) {
      complain(message);
      return std::nullopt;
    }
    std::unique_ptr<TargetMachine> machine(target->createTargetMachine(
        triple, "", "", TargetOptions(), Reloc::PIC_));
    M.setDataLayout(machine->createDataLayout());
    embed(M, Section::Exported, content);
    SmallString<0> object;
    raw_svector_ostream out(object);
    legacy::PassManager passes;
    if (machine->addPassesToEmitFile(passes, out, nullptr, CodeGenFileType::ObjectFile))
      return std::nullopt;
    passes.run(M);
    if (!writeFile(output, object))
      return std::nullopt;
    return output;
  }

public:
  Link(driver::Compilation &compilation, driver::Command &command, Prepare prepare)
      : compilation(compilation), command(command), prepare(prepare),
        triple(compilation.getDefaultToolChain().getTriple()),
        options(render(compilation.getArgs(), generatesCode)) {}

  bool run() {
    auto args = command.getArguments();
    auto has = [&](StringRef name) { return llvm::is_contained(args, name); };
    if (!readInputs())
      return false;
    resolve();
    // The final link takes care of a relocatable object that keeps its sections.
    if (has("-r"))
      return !triple.isOSDarwin() || (queue.empty() && generics.empty()) ||
             complain("-r drops generic bodies and requests on this system, use a static library");
    bool library = has("-dylib") || has("-shared");
    if (queue.empty() && (exported.empty() || !library))
      return true;
    if (!openCache() || !generateAll())
      return false;
    auto keep = [&](const std::string &text) { return compilation.getArgs().MakeArgString(text); };
    if (library && !exported.empty()) {
      auto object = exports();
      if (!object)
        return false;
      args.push_back(keep(*object));
    }
    if (!done.empty()) {
      auto instances = archive();
      if (!instances)
        return false;
      if (auto *output = std::getenv("CELTA_INSTANCES_OUTPUT")) {
        auto bytes = MemoryBuffer::getFile(*instances);
        if (!bytes || replaceFile(output, (*bytes)->getBuffer()))
          return complain("cannot publish instance archive");
      }
      if (triple.isOSBinFormatELF()) {
        // Instances and static libraries can need each other, and the linker of GNU does not go back
        // to those of the compiler.
        llvm::opt::ArgStringList archives;
        for (StringRef arg : args)
          if ((arg.ends_with(".a") && fs::is_regular_file(arg)) || arg == "-lgcc" || arg == "-lc")
            archives.push_back(arg.data());
        args.push_back("--start-group");
        args.push_back(keep(*instances));
        llvm::append_range(args, archives);
        args.push_back("--end-group");
      } else {
        args.push_back(keep(*instances));
      }
    }
    command.replaceArguments(args);
    return true;
  }
};
} // namespace

std::vector<std::string> moduleOptions(const llvm::opt::ArgList &args) {
  return render(args, [](const llvm::opt::Arg &arg) {
    auto &option = arg.getOption();
    return generatesCode(arg) || llvm::any_of(
        ArrayRef<unsigned>{opt::OPT_f_Group, opt::OPT_m_Group, opt::OPT_O_Group,
                           opt::OPT_g_Group, opt::OPT_target, opt::OPT_arch, opt::OPT_pthread},
        [&](unsigned id) { return option.matches(id); });
  });
}

bool addInstances(driver::Compilation &compilation, driver::Command &link, Prepare prepare) {
  return Link(compilation, link, prepare).run();
}
} // namespace celta
