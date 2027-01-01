#include "build.h"
#include "snapshot.h"
#include "clang/Lex/Preprocessor.h"
#include "consumers.h"
#include "cache.h"
#include "link.h"
#include "clang/Basic/Version.h"
#include "clang/CodeGen/CodeGenAction.h"
#include "clang/Driver/Compilation.h"
#include "clang/Driver/Driver.h"
#include "clang/Options/Options.h"
#include "clang/Frontend/CompilerInstance.h"
#include "clang/Frontend/FrontendActions.h"
#include "clang/Tooling/Tooling.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/CrashRecoveryContext.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/Signals.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/Support/ThreadPool.h"
#include "llvm/Support/VirtualFileSystem.h"
#include "llvm/Support/VCSRevision.h"
#include "llvm/TargetParser/Host.h"
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>

using namespace clang;

int languageServer(StringRef, StringRef);

static void initNativeTarget() {
  static const bool initialized = [] {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();
    return true;
  }();
  (void)initialized;
}

static std::unique_ptr<FrontendAction> frontendAction(frontend::ActionKind kind) {
  switch (kind) {
  case frontend::ParseSyntaxOnly: return std::make_unique<SyntaxOnlyAction>();
  case frontend::PrintPreprocessedInput: return std::make_unique<PrintPreprocessedAction>();
  case frontend::RunPreprocessorOnly: return std::make_unique<PreprocessOnlyAction>();
  case frontend::GeneratePCH: return std::make_unique<GeneratePCHAction>();
  case frontend::VerifyPCH: return std::make_unique<VerifyPCHAction>();
  case frontend::GenerateModule: return std::make_unique<GenerateModuleFromModuleMapAction>();
  case frontend::ASTDump: return std::make_unique<ASTDumpAction>();
  case frontend::ASTPrint: return std::make_unique<ASTPrintAction>();
  case frontend::DumpTokens: return std::make_unique<DumpTokensAction>();
  case frontend::DumpRawTokens: return std::make_unique<DumpRawTokensAction>();
  case frontend::EmitAssembly: return std::make_unique<EmitAssemblyAction>();
  case frontend::EmitBC: return std::make_unique<EmitBCAction>();
  case frontend::EmitLLVM: return std::make_unique<EmitLLVMAction>();
  case frontend::EmitLLVMOnly: return std::make_unique<EmitLLVMOnlyAction>();
  case frontend::EmitCodeGenOnly: return std::make_unique<EmitCodeGenOnlyAction>();
  case frontend::EmitObj: return std::make_unique<EmitObjAction>();
  default:
    llvm::errs() << "celta: unsupported frontend action\n";
    return nullptr;
  }
}

static std::string sdkRoot(StringRef include) {
  llvm::SmallString<256> root;
  if (auto *env = std::getenv("CELTA_LLVM_ROOT")) {
    if (llvm::sys::fs::real_path(env, root))
      return {};
  } else if (llvm::sys::fs::real_path(include + "/../share/celta/llvm", root)) {
    auto clang = llvm::sys::findProgramByName("clang");
    if (!clang || llvm::sys::fs::real_path(*clang, root))
      return {};
    llvm::sys::path::remove_filename(root);
    llvm::sys::path::remove_filename(root);
  }
  auto rev =
      llvm::MemoryBuffer::getFile(root + "/include/llvm/Support/VCSRevision.h");
  if (!rev || !(*rev)->getBuffer().contains(LLVM_REVISION) ||
      !llvm::sys::fs::is_regular_file(root + "/lib/clang/" CLANG_VERSION_MAJOR_STRING
                                            "/include/stddef.h"))
    return {};
  return root.str().str();
}

// Each link runs after the objects it reads exist.
static void prepareLinks(driver::Compilation &jobs, celta::Prepare generate) {
  if (jobs.getArgs().hasArg(options::OPT__HASH_HASH_HASH))
    return;
  std::vector<driver::Command *> all;
  for (auto &job : jobs.getJobs())
    all.push_back(&job);
  auto prepare = [&jobs, generate](driver::Command &job) {
    if (isa<driver::LinkJobAction>(job.getSource()) && !celta::addInstances(jobs, job, generate))
      job.replaceExecutable("/usr/bin/false");
  };
  if (all.empty())
    return;
  prepare(*all.front());
  jobs.setPostCallback([all, prepare, next = size_t{1}](const driver::Command &, int status) mutable {
    if (!status && next < all.size())
      prepare(*all[next++]);
  });
}

static int runInvocation(const std::string &sdk,
                         const std::string &include, const std::string &triple,
                         llvm::IntrusiveRefCntPtr<llvm::vfs::FileSystem> vfs,
                         bool hasSpanHeader, ArrayRef<std::string> rawArgs,
                         celta::InstanceModule *module = nullptr, bool worker = false, bool *reusable = nullptr) {
  if (rawArgs.empty())
    return 2;
  StringRef command = rawArgs.front();
  if (worker && command != "cc") {
    llvm::errs() << "celta: parallel batch expects independent cc -c commands\n";
    return 1;
  }
  std::optional<frontend::ActionKind> action;
  std::vector<std::string> args{include + "/../bin/celta", "-O3"};
  if (command == "check") {
    action = frontend::ParseSyntaxOnly;
    args.emplace_back("-fsyntax-only");
  } else if (command == "compile") {
    action = frontend::EmitObj;
    args.emplace_back("-c");
  } else if (command == "emit-llvm") {
    action = frontend::EmitLLVM;
    args.insert(args.end(), {"-S", "-emit-llvm"});
  }
  if ((!action && command != "cc") || rawArgs.size() < 2) {
    llvm::errs()
        << "Uso: celta {check|compile|emit-llvm} archivo.c [opciones]\n"
           "     celta cc [-fcelta [-fcelta-index]] [opciones]\n"
           "     celta {build|test} [--release] [-jN] [--target nombre] [--triple=destino]\n"
           "     celta build [-jN] [--shared-native [--keep-thin=archivo.a]] [--pch=cabecera] directorio-de-compilación\n"
           "     celta batch [-jN] < comandos.txt\n"
           "     celta lsp [directorio-de-compilación]\n"
           "     celta format [--check] archivo... | -\n"
           "     celta --version\n";
    return command == "--help" ? 0 : 2;
  }
  // The linker of the system reads neither bitcode nor the coverage of the instances. An option of
  // the person comes later and wins.
  auto stops = [](StringRef arg) {
    return llvm::is_contained({"-c", "-S", "-E", "-M", "-MM", "-fsyntax-only"}, arg);
  };
  if (!action && llvm::Triple(triple).isOSBinFormatELF() && llvm::none_of(rawArgs, stops))
    args.emplace_back("-fuse-ld=lld");
  args.insert(args.end(), rawArgs.begin() + (action ? 2 : 1), rawArgs.end());
  if (action) {
    args.insert(args.end(), std::begin(celta::dialectFlags), std::end(celta::dialectFlags));
    args.insert(args.end(), {"-I", include, "-x", "c", rawArgs[1]});
  }
  DiagnosticOptions opts;
  auto diagnostics = CompilerInstance::createDiagnostics(*vfs, opts);
  driver::Driver driver(args.front(), triple, *diagnostics, "Celta", vfs);
  driver.Dir = sdk + "/bin";
  driver.ResourceDir = sdk + "/lib/clang/" CLANG_VERSION_MAJOR_STRING;
  SmallVector<const char *> commandLine;
  commandLine.reserve(args.size() + 4);
  for (auto &arg : args)
    commandLine.push_back(arg.c_str());
  llvm::BumpPtrAllocator storage;
  if (auto error = driver::expandResponseFiles(commandLine, false, storage)) {
    llvm::logAllUnhandledErrors(std::move(error), llvm::errs(), "celta: ");
    return 1;
  }
  // The coordinator owns stdin and stdout. Indexing installs process-wide crash handlers.
  if (worker && llvm::any_of(commandLine, [](StringRef arg) {
        return arg == "-" || arg == "-fcelta-index" || arg == "-###";
      })) {
    llvm::errs() << "celta: incompatible option for parallel compilation\n";
    return 1;
  }
  celta::Session base;
  auto compile = [&](ArrayRef<const char *> args) -> int {
    std::shared_ptr<CompilerInvocation> invocation(
        tooling::newInvocation(diagnostics.get(), args, commandLine.front()));
    if (!invocation || diagnostics->hasErrorOccurred())
      return 1;
    auto &fopts = invocation->getFrontendOpts();
    // Celta sends .s files to the system assembler, which may not accept LLVM's .prefalign.
    if (fopts.ProgramAction == frontend::EmitAssembly && llvm::Triple(triple).isOSBinFormatELF())
      invocation->getCodeGenOpts().DisableIntegratedAS = true;
    if (worker) {
      auto &deps = invocation->getDependencyOutputOpts();
      bool output = fopts.ProgramAction == frontend::EmitObj ||
                    fopts.ProgramAction == frontend::EmitBC ||
                    fopts.ProgramAction == frontend::GeneratePCH;
      if (!output || fopts.Inputs.size() != 1 || fopts.OutputFile.empty() ||
          fopts.OutputFile == "-" || invocation->getCodeGenOpts().TimePasses ||
          deps.OutputFile == "-" || deps.ShowIncludesDest == ShowIncludesDestination::Stdout ||
          fopts.ShowHelp || fopts.ShowVersion || fopts.ShowStats) {
        llvm::errs() << "celta: expected a single object or precompiled header on disk\n";
        return 1;
      }
    }
    if (action && (fopts.ProgramAction != *action || fopts.Inputs.size() != 1)) {
      llvm::errs() << "celta: incompatible action or multiple inputs\n";
      return 1;
    }
    auto cc1 = frontendAction(fopts.ProgramAction);
    if (!cc1)
      return 1;
    if (fopts.ProgramAction != frontend::ParseSyntaxOnly &&
        fopts.ProgramAction != frontend::PrintPreprocessedInput)
      initNativeTarget();
    auto compiler = std::make_unique<CompilerInstance>(invocation);
    compiler->createVirtualFileSystem(vfs);
    compiler->createDiagnostics();
    if (module) {
      module->compiler = std::move(compiler);
      return !module->prepare();
    }
    auto session = base;
    if (compiler->getLangOpts().Celta) {
      bool ir = !fopts.Inputs.empty() &&
                fopts.Inputs.front().getKind().getLanguage() == Language::LLVM_IR;
      cc1 = celta::withDialect(std::move(cc1), ir ? nullptr : &session);
    }
    bool ok = compiler->ExecuteAction(*cc1);
    if (reusable && (compiler->getDiagnostics().getNumWarnings() ||
                     (compiler->hasPreprocessor() && compiler->getPreprocessor().SawDateOrTime())))
      *reusable = false;
    return !ok;
  };
  bool dialect =
      !action && llvm::is_contained(commandLine, StringRef("-fcelta"));
  if ((action || dialect) && !hasSpanHeader) {
    llvm::errs() << "celta: missing std/span.h under " << include << '\n';
    return 1;
  }
  if (dialect) {
    if (llvm::is_contained(commandLine, StringRef("-fcelta-index"))) {
      base.indexed.assign(rawArgs.begin(), rawArgs.end());
      llvm::CrashRecoveryContext::Enable();
    }
    // The build number only makes a build system compile again with another celta.
    llvm::erase_if(commandLine, [](StringRef arg) {
      return arg == "-fcelta" || arg == "-fcelta-index" || arg.starts_with("-fcelta-build=");
    });
    commandLine.append({"-I", include.c_str()});
    commandLine.append(std::begin(celta::dialectFlags), std::end(celta::dialectFlags));
  }
  auto cc1Main = [&](SmallVectorImpl<const char *> &job) {
    return compile(ArrayRef<const char *>(job).drop_front());
  };
  driver.CC1Main = cc1Main;
  std::unique_ptr<driver::Compilation> jobs(
      driver.BuildCompilation(commandLine));
  if (!jobs || diagnostics->hasErrorOccurred())
    return 1;
  base.options = celta::moduleOptions(jobs->getArgs());
  if (worker && (jobs->getJobs().size() != 1 || !jobs->getArgs().hasArg(options::OPT_c))) {
    llvm::errs() << "celta: expected one compilation per command\n";
    return 1;
  }
  if (!action && !module && !worker) {
    auto generate = [&](celta::InstanceModule &instance, StringRef text) {
      auto &session = instance.session;
      auto path = "/celta-" + celta::digest(session.unit) + ".i";
      auto files = llvm::makeIntrusiveRefCnt<llvm::vfs::InMemoryFileSystem>();
      files->addFile(path, 0, llvm::MemoryBuffer::getMemBuffer(text, path));
      auto overlay = llvm::makeIntrusiveRefCnt<llvm::vfs::OverlayFileSystem>(vfs);
      overlay->pushOverlay(files);
      std::vector<std::string> flags{"cc", "-fcelta"};
      llvm::append_range(flags, session.options);
      flags.insert(flags.end(), {"-w", "-fno-strict-aliasing", "-Qunused-arguments", "-c",
                                 "-x", "cpp-output", path, "-o", "-"});
      return !runInvocation(sdk, include, triple, overlay, hasSpanHeader, flags, &instance);
    };
    initNativeTarget();
    if (auto result = celta::buildProgram(*jobs, generate, commandLine, base))
      return *result;
    prepareLinks(*jobs, generate);
    SmallVector<std::pair<int, const driver::Command *>> failures;
    int status = driver.ExecuteCompilation(*jobs, failures);
    return status || !failures.empty() || diagnostics->hasErrorOccurred();
  }
  auto *cc1 = tooling::getCC1Arguments(diagnostics.get(), jobs.get());
  if (!cc1 || diagnostics->hasErrorOccurred())
    return 1;
  return compile(*cc1);
}

std::vector<std::string> celta::commandArgs(StringRef line) {
  llvm::BumpPtrAllocator alloc;
  llvm::StringSaver saver(alloc);
  SmallVector<const char *> parsed;
  llvm::cl::TokenizeGNUCommandLine(line, saver, parsed);
  return {parsed.begin(), parsed.end()};
}

int main(int argc, char **argv) {
  StringRef command = argc > 1 ? argv[1] : "";
  unsigned workers = 0;
  StringRef directory, header;
  bool sharedNative = false, release = false;
  StringRef product, targetTriple;
  SmallVector<StringRef> keepThin;
  auto validOptions = [&] {
    for (int i = 2; i < argc; ++i) {
      StringRef option = argv[i];
      if (!workers && option.consume_front("-j")) {
        if (option.getAsInteger(10, workers) || !workers)
          return false;
      } else if (command != "batch" && option == "--release" && !release) {
        release = true;
      } else if (command != "batch" && option == "--target" && product.empty() && i+1 < argc) {
        product = argv[++i];
        if (product.empty()) return false;
      } else if (command != "batch" && targetTriple.empty() && option.consume_front("--triple=") && !option.empty()) {
        targetTriple = option;
      } else if (command == "build" && option == "--shared-native" && !sharedNative) {
        sharedNative = true;
      } else if (command == "build" && option.consume_front("--keep-thin=")) {
        if (!option.ends_with(".a"))
          return false;
        keepThin.push_back(option);
      } else if (command == "build" && header.empty() && option.consume_front("--pch=")) {
        if (option.empty())
          return false;
        header = option;
      } else if (command == "build" && !option.starts_with("-") && !option.empty() && directory.empty())
        directory = option;
      else
        return false;
    }
    if (directory.empty()) return !sharedNative && header.empty() && keepThin.empty();
    return !release && product.empty() && targetTriple.empty() && (keepThin.empty() || sharedNative);
  };
  if ((command != "check" && command != "compile" && command != "emit-llvm" &&
       command != "cc" && command != "lsp" && command != "batch" && command != "build" && command != "test") ||
      (command == "lsp"     ? argc > 3
       : command == "batch" || command == "build" || command == "test" ? !validOptions()
                            : argc < 3)) {
    llvm::errs()
        << "Uso: celta {check|compile|emit-llvm} archivo.c [opciones]\n"
           "     celta cc [-fcelta [-fcelta-index]] [opciones]\n"
           "     celta {build|test} [--release] [-jN] [--target nombre] [--triple=destino]\n"
           "     celta build [-jN] [--shared-native [--keep-thin=archivo.a]] [--pch=cabecera] directorio-de-compilación\n"
           "     celta batch [-jN] < comandos.txt\n"
           "     celta lsp [directorio-de-compilación]\n"
           "     celta format [--check] archivo... | -\n"
           "     celta --version\n";
    return command == "--help" ? 0 : 2;
  }
  llvm::sys::PrintStackTraceOnErrorSignal(argv[0]);
  llvm::SmallString<256> includeBuf(
      llvm::sys::fs::getMainExecutable(argv[0], (void *)&main));
  llvm::sys::path::remove_filename(includeBuf);
  llvm::sys::path::append(includeBuf, "..", "include");
  std::string include = includeBuf.str().str();
#ifdef __APPLE__
  // Without it Clang does not find the headers of the system.
  if (!std::getenv("SDKROOT") && !llvm::is_contained(ArrayRef(argv, argc), StringRef("-isysroot")))
    if (auto *output = popen("xcrun --show-sdk-path </dev/null 2>/dev/null", "r")) {
      char path[PATH_MAX];
      if (std::fgets(path, sizeof path, output))
        setenv("SDKROOT", StringRef(path).rtrim().str().c_str(), 1);
      pclose(output);
    }
#endif
  if (command == "lsp")
    return languageServer(include, argc == 3 ? argv[2] : "");
  std::string sdk = sdkRoot(include);
  if (sdk.empty()) {
    llvm::errs()
        << "celta: set CELTA_LLVM_ROOT to LLVM Clang " CLANG_VERSION_STRING
           " (" LLVM_REVISION ")\n";
    return 1;
  }
  auto vfs = llvm::vfs::getRealFileSystem();
  std::string triple = llvm::sys::getDefaultTargetTriple();
  bool hasSpanHeader = llvm::sys::fs::is_regular_file(include + "/std/span.h");
  auto compile = [&](ArrayRef<std::string> args) {
    return runInvocation(sdk, include, triple, llvm::vfs::createPhysicalFileSystem(), hasSpanHeader,
                         args, nullptr, true);
  };
  if (command == "build" || command == "test") {
    initNativeTarget();
    if (directory.empty()) {
      auto tracked = [&](ArrayRef<std::string> flags, celta::tracking::Inputs &files) {
        return runInvocation(sdk, include, triple, &files, hasSpanHeader, flags,
                             nullptr, true, &files.reusable);
      };
      return celta::nativeProject(sdk, workers, release, command == "test", product,
                                  targetTriple, tracked);
    }
    return celta::buildProject(directory, include + "/../bin/celta", header, workers,
                               sharedNative, keepThin, compile);
  }
  if (command == "batch") {
    std::string line;
    int status = 0;
    size_t number = 0;
    std::mutex report;
    std::optional<llvm::DefaultThreadPool> pool;
    if (workers) {
      initNativeTarget();
      std::cin.tie(nullptr);
      auto strategy = llvm::hardware_concurrency(workers);
      strategy.Limit = true;
      pool.emplace(strategy);
    }
    while (std::getline(std::cin, line)) {
      StringRef trimmed = StringRef(line).trim();
      if (trimmed.empty() || trimmed.starts_with("#"))
        continue;
      auto jobArgs = celta::commandArgs(trimmed);
      if (jobArgs.empty())
        continue;
      if (pool) {
        pool->async([&, id = ++number, args = std::move(jobArgs)] {
          int rc = compile(args);
          std::lock_guard lock(report);
          if (rc)
            status = rc;
          std::cout << id << ' ' << rc << std::endl;
        });
      } else if (int rc = runInvocation(sdk, include, triple, vfs, hasSpanHeader, jobArgs))
        status = rc;
    }
    if (pool)
      pool->wait();
    return status;
  }
  std::vector<std::string> rawArgs;
  rawArgs.reserve(static_cast<size_t>(argc - 1));
  for (int i = 1; i < argc; ++i)
    rawArgs.emplace_back(argv[i]);
  return runInvocation(sdk, include, triple, vfs, hasSpanHeader, rawArgs);
}
