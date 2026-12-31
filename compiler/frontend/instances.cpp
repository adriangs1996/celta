#include "bundle.h"
#include "consumers.h"
#include "clang/Sema/Celta.h"
#include "clang/AST/GlobalDecl.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/CodeGen/BackendUtil.h"
#include "clang/CodeGen/CodeGenAction.h"
#include "clang/CodeGen/ModuleBuilder.h"
#include "clang/Frontend/Utils.h"
#include "clang/Lex/PreprocessorOptions.h"
#include "clang/Sema/SemaConsumer.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/IR/Module.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Process.h"
#include "llvm/Support/xxhash.h"
#include "llvm/Transforms/Utils/Cloning.h"
#include "llvm/Transforms/Utils/ModuleUtils.h"

namespace celta {
namespace {
// The same source always gets the same name. Like -funique-internal-linkage-names,
// it depends on the path as written and follows -ffile-prefix-map.
std::string unitName(Sema &S) {
  auto &sm = S.getSourceManager();
  auto main = sm.getFileEntryRefForID(sm.getMainFileID());
  std::string text = main ? main->getName().str() : "";
  for (auto &[from, to] : S.getLangOpts().MacroPrefixMap)
    if (StringRef(text).starts_with(from)) {
      text = to + text.substr(from.size());
      break;
    }
  for (auto &[macro, undefined] : S.getPreprocessor().getPreprocessorOpts().Macros)
    text += (undefined ? "\n-U" : "\n-D") + macro;
  return llvm::utohexstr(llvm::xxh3_64bits(text), true, 16);
}

// Everything a separate body reaches inside its own file.
class Reached : public RecursiveASTVisitor<Reached> {
  Unit &U;
  llvm::DenseSet<const Decl *> seen;

public:
  SmallVector<GlobalDecl> priv, pub;
  explicit Reached(Unit &U) : U(U) {}
  bool shouldVisitImplicitCode() const { return true; }
  void body(FunctionDecl *fn) {
    if (fn && seen.insert(fn).second)
      TraverseStmt(fn->getBody());
  }
  bool VisitDeclRefExpr(DeclRefExpr *E) {
    if (auto *var = dyn_cast<VarDecl>(E->getDecl())) {
      auto *definition = var->getDefinition();
      if (!definition)
        definition = var->getActingDefinition();
      if (!definition || !definition->isFileVarDecl() ||
          definition->getFormalLinkage() != Linkage::Internal ||
          !seen.insert(definition).second)
        return true;
      priv.push_back(definition);
      if (definition->hasInit())
        TraverseStmt(definition->getInit());
    } else if (auto *fn = dyn_cast<FunctionDecl>(E->getDecl())) {
      fn = fn->getDefinition();
      if (!fn || seen.contains(fn) || U.imports.contains(fn))
        return true;
      bool abstract = llvm::any_of(U.specialization(fn).types,
                                   [&](QualType type) { return isAbstract(U, type); });
      if (!abstract && !U.thunks.contains(fn))
        (fn->getFormalLinkage() == Linkage::Internal ? priv : pub).push_back(fn);
      body(fn);
    }
    return true;
  }
};

struct Print : PreprocessorFrontendAction {
  raw_ostream &out;
  explicit Print(raw_ostream &out) : out(out) {}
  void ExecuteAction() override {
    PreprocessorOutputOptions options;
    options.ShowCPP = options.ShowLineMarkers = true;
    DoPrintPreprocessedInput(getCompilerInstance().getPreprocessor(), &out, options);
  }
};

std::string preprocess(CompilerInstance &compiler) {
  auto invocation = std::make_shared<CompilerInvocation>(compiler.getInvocation());
  invocation->getFrontendOpts().ProgramAction = frontend::PrintPreprocessedInput;
  invocation->getDependencyOutputOpts() = {};
  CompilerInstance copy(invocation);
  copy.createVirtualFileSystem(compiler.getVirtualFileSystemPtr());
  IgnoringDiagConsumer ignore;
  copy.createDiagnostics(&ignore, false);
  std::string text;
  llvm::raw_string_ostream out(text);
  Print print(out);
  return copy.ExecuteAction(print) ? text : "";
}

// Clang only marks a label to skip the target's prefix, such as _, when there is one.
std::string label(const llvm::Module &M, StringRef symbol) {
  return (M.getDataLayout().getGlobalPrefix() ? "\01" + symbol : symbol + "").str();
}

bool uses(const llvm::Module &M, StringRef symbol) {
  auto *value = M.getNamedValue(label(M, symbol));
  return value && !value->use_empty();
}

std::string requestLines(const llvm::Module &M, const std::map<std::string, std::string> &requests,
                         StringRef results = {}) {
  SmallVector<StringRef> work;
  // Only the producer knows how to request generic operations of a private type.
  auto dependencies = [&](StringRef shapes) {
    SmallVector<StringRef> parts;
    llvm::SplitString(shapes, parts, ",;\n");
    llvm::copy_if(parts, std::back_inserter(work),
                  [](StringRef part) { return part.starts_with("celta.g."); });
  };
  dependencies(results);
  for (auto &[symbol, line] : requests)
    if (uses(M, symbol))
      work.push_back(symbol);
  std::set<StringRef> lines;
  while (!work.empty()) {
    auto it = requests.find(work.pop_back_val().str());
    if (it == requests.end() || !lines.insert(it->second).second)
      continue;
    dependencies(StringRef(it->second).split(' ').second);
  }
  std::string text;
  for (auto line : lines)
    text += line.str() + "\n";
  return text;
}

class Separate final : public SemaConsumer {
  CompilerInstance &compiler;
  Session &session;
  FrontendAction &main;
  Sema *sema = nullptr;
  std::string bundle;
  std::string results;
  // Outlives the AST, which the optimizer runs after.
  std::map<std::string, std::string> requests;

  bool generating() const { return !session.requests.empty(); }

  void share(Unit &U, CodeGenerator &code) {
    Reached reached(U);
    for (auto &[name, generic] : U.generics)
      reached.body(generic.checked);
    for (auto *fn : U.deferred) {
      reached.body(fn);
      auto *value = code.GetAddrOfGlobal(fn, false)->stripPointerCasts();
      session.deferred.push_back(value);
      if (fn->getFormalLinkage() == Linkage::Internal)
        reached.priv.push_back(fn);
    }
    for (auto decl : reached.priv) {
      auto *value = dyn_cast<llvm::GlobalValue>(
          code.GetAddrOfGlobal(decl, false)->stripPointerCasts());
      if (!value)
        continue;
      auto name = value->getName();
      name.consume_front("\01");
      session.shared.push_back(
          {value, label(*value->getParent(), "celta.private." + U.id + "." + name.str())});
    }
    if (generating())
      for (auto decl : reached.pub)
        session.known.push_back(code.GetAddrOfGlobal(decl, false));
  }

  void finish(llvm::Module &M) {
    for (auto &[handle, name] : session.shared)
      if (auto *value = cast_or_null<llvm::GlobalValue>(handle)) {
        value->setLinkage(llvm::GlobalValue::ExternalLinkage);
        value->setVisibility(llvm::GlobalValue::HiddenVisibility);
        value->setDSOLocal(true);
        value->setName(name);
      }
    for (auto &handle : session.deferred)
      if (auto *fn = dyn_cast_or_null<llvm::Function>(handle))
        fn->deleteBody();
    if (auto text = results + requestLines(M, requests, results); !text.empty())
      embed(M, Section::Requests, text);
    if (!bundle.empty())
      embed(M, Section::Bodies, bundle);
  }

public:
  Separate(CompilerInstance &compiler, Session &session, FrontendAction &main)
      : compiler(compiler), session(session), main(main) {
    if (!generating())
      compiler.getCodeGenOpts().PassBuilderCallbacks.push_back(
          [this](llvm::PassBuilder &builder) {
            builder.registerPipelineStartEPCallback(
                [this](llvm::ModulePassManager &passes, llvm::OptimizationLevel) {
                  passes.addPass(Finish{this});
                });
          });
  }
  struct Finish : llvm::PassInfoMixin<Finish> {
    Separate *owner;
    explicit Finish(Separate *owner) : owner(owner) {}
    llvm::PreservedAnalyses run(llvm::Module &M, llvm::ModuleAnalysisManager &) {
      owner->finish(M);
      return llvm::PreservedAnalyses::none();
    }
    static bool isRequired() { return true; }
  };

  void InitializeSema(Sema &S) override {
    sema = &S;
    auto &U = unit(S);
    U.generating = generating();
    U.id = session.unit.empty() ? unitName(S) : session.unit;
    SmallVector<StringRef> bindings;
    StringRef(session.results).split(bindings, ';', -1, false);
    for (auto item : bindings) {
      auto [key, shape] = item.split('=');
      key.consume_front(U.id + "/");
      U.results[key.str()].shape = shape.str();
    }
  }

  void HandleTranslationUnit(ASTContext &) override {
    auto &diagnostics = compiler.getDiagnostics();
    if (!sema || diagnostics.hasErrorOccurred())
      return;
    auto &U = unit(*sema);
    for (auto &request : session.requests)
      if (!request.generic.starts_with("@") && !generate(*sema, request.generic, request.shapes)) {
        llvm::errs() << "celta: cannot generate " << request.generic << " for "
                     << request.shapes << "\n";
        if (!diagnostics.hasErrorOccurred())
          diagnostics.Report(diagnostics.getCustomDiagID(
              DiagnosticsEngine::Error, "invalid generic request"));
        return;
      }
    auto *code = static_cast<CodeGenAction &>(main).getCodeGenerator();
    if (!code)
      return;
    Bundle own{U.id, session.options, {}, {}};
    if (!U.results.empty()) {
      std::vector<std::string> keys;
      for (auto &[key, result] : U.results) {
        if (!result.used)
          continue;
        if (!result.parameter)
          keys.push_back(result.key);
        if (!result.concrete.isNull()) {
          auto shape = resultShape(*sema, result);
          results += "=" + result.key + " " + shape + "\n";
        } else if (!result.source.empty()) {
          results += "=" + result.key + " " + result.source + "\n";
        }
      }
      if (!keys.empty()) {
        own.generics.push_back("@" + U.id);
        results += "@" + U.id + " " + llvm::join(keys, ";") + "\n";
      }
    }
    share(U, *code);
    requests = U.requests;
    if (generating()) {
      session.generated = U.requests;
      return;
    }
    for (auto &[name, generic] : U.generics)
      if (generic.definition)
        own.generics.push_back(name);
    if (own.generics.empty())
      return;
    own.text = preprocess(compiler);
    bundle = own.pack();
  }
};

bool isInstance(const llvm::GlobalValue &value) {
  auto name = value.getName();
  name.consume_front("\01");
  return name.starts_with("celta.g.");
}

// Leave only the generic code: the module's object already has the rest.
void isolate(llvm::Module &M, Session &session, bool inlining) {
  using namespace llvm;
  SmallPtrSet<GlobalValue *, 16> shared, known, deferred;
  for (auto &handle : session.deferred)
    if (handle)
      deferred.insert(cast<GlobalValue>(handle));
  for (auto &[handle, name] : session.shared)
    if (auto *value = cast_or_null<GlobalValue>(handle)) {
      value->setName(name);
      shared.insert(value);
    }
  for (auto &handle : session.known)
    if (handle)
      known.insert(cast<GlobalValue>(handle));
  removeFromUsedLists(M, [](Constant *) { return true; });
  for (auto *list : {"llvm.global_ctors", "llvm.global_dtors"})
    if (auto *global = M.getNamedGlobal(list))
      global->eraseFromParent();
  M.removeModuleInlineAsm();
  auto outside = [&](GlobalObject &value) {
    value.setComdat(nullptr);
    if (shared.contains(&value)) {
      value.setVisibility(GlobalValue::HiddenVisibility);
      value.setDSOLocal(true);
    }
  };
  // A copy of a function must not bring a second copy of its state.
  auto hasState = [&](llvm::Function &F) {
    for (auto &block : F)
      for (auto &instruction : block)
        for (auto &operand : instruction.operands())
          if (auto *global = dyn_cast<GlobalVariable>(operand->stripInBoundsOffsets()))
            if (global->hasLocalLinkage() && !global->isConstant() && !shared.contains(global))
              return true;
    return false;
  };
  for (auto &F : M) {
    bool own = shared.contains(&F);
    if (deferred.contains(&F)) {
      F.setLinkage(GlobalValue::ExternalLinkage);
      outside(F);
      continue;
    }
    if (F.isDeclaration() || isInstance(F) || (F.hasLocalLinkage() && !own))
      continue;
    if (inlining && (own || known.contains(&F)) && !hasState(F))
      F.setLinkage(GlobalValue::AvailableExternallyLinkage);
    else
      F.deleteBody();
    outside(F);
  }
  for (auto &global : M.globals()) {
    bool own = shared.contains(&global);
    if (global.isDeclaration() || (global.hasLocalLinkage() && !own))
      continue;
    if (inlining && own && global.isConstant()) {
      global.setLinkage(GlobalValue::AvailableExternallyLinkage);
    } else {
      global.setInitializer(nullptr);
      global.setLinkage(GlobalValue::ExternalLinkage);
    }
    outside(global);
  }
}

// Keep one instance and what it reaches. Its siblings only help to inline.
std::unique_ptr<llvm::Module> extract(llvm::Module &M, StringRef symbol, bool inlining,
                                      Session &session) {
  using namespace llvm;
  auto *root = symbol.empty() ? nullptr : M.getFunction(label(M, symbol));
  if (!symbol.empty() && (!root || root->isDeclaration()))
    return nullptr;
  SmallPtrSet<const GlobalValue *, 32> keep;
  SmallVector<const User *> work;
  auto reach = [&](const Value *value) {
    auto *global = dyn_cast<GlobalValue>(value);
    if (global && keep.insert(global).second &&
        (inlining || global == root || !isInstance(*global)))
      work.push_back(global);
  };
  if (root)
    reach(root);
  else
    for (auto &handle : session.deferred)
      if (handle)
        reach(cast<GlobalValue>(handle));
  SmallPtrSet<const Constant *, 32> visited;
  while (!work.empty()) {
    auto *user = work.pop_back_val();
    auto operands = [&](const User &from) {
      for (auto &operand : from.operands()) {
        reach(operand);
        if (auto *constant = dyn_cast<Constant>(operand))
          if (!isa<GlobalValue>(constant) && visited.insert(constant).second)
            work.push_back(constant);
      }
    };
    operands(*user);
    if (auto *function = dyn_cast<llvm::Function>(user))
      for (auto &block : *function)
        for (auto &instruction : block)
          operands(instruction);
  }
  ValueToValueMapTy map;
  auto copy = CloneModule(M, map, [&](const GlobalValue *value) {
    return keep.contains(value) && (inlining || value == root || !isInstance(*value));
  });
  // The consumer batch owns these definitions, even if a generic calls them.
  if (root)
    for (auto &handle : session.deferred)
      if (handle)
        if (auto *F = dyn_cast_or_null<llvm::Function>(map.lookup(handle)); F && !F->isDeclaration())
          F->setLinkage(GlobalValue::AvailableExternallyLinkage);
  for (auto &F : *copy)
    if (isInstance(F) && !F.isDeclaration() && (!root || F.getName() != root->getName()))
      F.setLinkage(GlobalValue::AvailableExternallyLinkage);
  for (auto &F : make_early_inc_range(*copy))
    if (F.isDeclaration() && F.use_empty())
      F.eraseFromParent();
  for (auto &global : make_early_inc_range(copy->globals()))
    if (global.isDeclaration() && global.use_empty())
      global.eraseFromParent();
  return copy;
}
} // namespace

std::unique_ptr<ASTConsumer> separateBodies(CompilerInstance &compiler, Session &session,
                                            FrontendAction &main) {
  return std::make_unique<Separate>(compiler, session, main);
}

bool generateInstances(CompilerInstance &compiler, Session &session) {
  auto wanted = compiler.getFrontendOpts().ProgramAction;
  compiler.getFrontendOpts().ProgramAction = frontend::EmitLLVMOnly;
  auto main = std::make_unique<EmitLLVMOnlyAction>();
  auto &code = *main;
  auto action = withDialect(std::move(main), &session);
  auto &options = compiler.getCodeGenOpts();
  // Inlining before isolate would copy the module's state into the instances.
  bool disabled = options.DisableLLVMPasses;
  options.DisableLLVMPasses = true;
  bool parsed = compiler.ExecuteAction(*action);
  options.DisableLLVMPasses = disabled;
  if (!parsed)
    return false;
  auto M = code.takeModule();
  if (!M)
    return false;
  // A copy to inline would bring a second set of counters.
  bool inlining = options.OptimizationLevel > 0 && !options.hasProfileClangInstr() &&
                  !options.hasProfileIRInstr();
  isolate(*M, session, inlining);
  for (auto &request : session.requests) {
    auto part =
        extract(*M, request.generic.starts_with("@") ? "" : request.symbol(), inlining, session);
    if (!part) {
      llvm::errs() << "celta: no code for " << request.symbol() << "\n";
      return false;
    }
    if (auto text = requestLines(*part, session.generated); !text.empty())
      embed(*part, Section::Requests, text);
    auto temporary = request.output + ".tmp" + std::to_string(llvm::sys::Process::getProcessId());
    std::error_code error;
    auto out = std::make_unique<llvm::raw_fd_ostream>(temporary, error);
    if (error) {
      llvm::errs() << "celta: " << temporary << ": " << error.message() << "\n";
      return false;
    }
    emitBackendOutput(compiler, options, compiler.getTarget().getDataLayoutString(), part.get(),
                      wanted == frontend::EmitBC ? Backend_EmitBC : Backend_EmitObj,
                      compiler.getVirtualFileSystemPtr(), std::move(out));
    if (compiler.getDiagnostics().hasErrorOccurred() ||
        (error = llvm::sys::fs::rename(temporary, request.output))) {
      llvm::sys::fs::remove(temporary);
      return false;
    }
  }
  return true;
}
} // namespace celta
