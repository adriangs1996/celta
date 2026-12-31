#include "analysis.h"
#include "consumers.h"
#include "database.h"
#include "clang/AST/DynamicRecursiveASTVisitor.h"
#include "clang/Basic/Version.h"
#include "clang/Frontend/FrontendActions.h"
#include "clang/Lex/Lexer.h"
#include "clang/Sema/CodeCompleteConsumer.h"
#include "clang/Sema/Sema.h"
#include "clang/Sema/SemaConsumer.h"
#include "clang/Tooling/Tooling.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Program.h"
#include <unistd.h>

using namespace clang;
namespace lsp = llvm::lsp;
using CompletionKind = lsp::CompletionItemKind;
using celta::position;

namespace {
void collectFields(const RecordDecl *record, std::vector<Item> &items) {
  for (auto *field : record->fields())
    if (field->getIdentifier()) {
      items.push_back({field->getName().str(), CompletionKind::Field,
                       field->getType().getAsString()});
    } else if (field->isAnonymousStructOrUnion()) {
      collectFields(field->getType()->getAsRecordDecl(), items);
    }
}

// What can follow a value of the type, used inside the function.
void collectMembers(celta::Unit &unit, QualType type, const FunctionDecl *fn,
                    std::vector<Item> &items) {
  auto method = [&](celta::Id id, FunctionDecl *op) {
    auto self = op->getParamDecl(0)->getType()->getPointeeType();
    if (type.isConstQualified() && !self.isConstQualified())
      return;
    items.push_back({id->getName().str(), CompletionKind::Method, op->getType().getAsString()});
  };
  if (auto *param = celta::parameter(type)) {
    // The function keeps its bounds, and has them apart until its body ends.
    ArrayRef<celta::Bounds::value_type> bounds;
    if (unit.active)
      bounds = *unit.active;
    else if (auto it = unit.functions.find(fn); it != unit.functions.end())
      bounds = it->second.bounds;
    for (auto [p, iface] : bounds)
      if (param->getDecl() == p)
        for (auto [id, op] : iface->methods)
          method(id, op);
    if (unit.selfFamily && param->getDecl() && param->getDecl()->getName() == "Self") {
      for (auto &[id, op] : unit.selfFamily->methods)
        if (!unit.typeFunctions.contains(op))
          method(id, op);
      collectFields(unit.selfFamily->record, items);
    }
  }
  auto ops = unit.operations.find(celta::typeKey(type));
  if (ops != unit.operations.end())
    for (auto &[id, op] : ops->second)
      if (!unit.typeFunctions.contains(op.pattern))
        method(id, op.pattern);
  auto *record = type->getAsRecordDecl();
  if (!record || unit.resultTypes.contains(celta::typeKey(type)))
    return;
  if (auto *family = unit.family(type))
    for (auto &[id, op] : family->methods)
      if (!unit.typeFunctions.contains(op))
        method(id, op);
  if (auto *def = record->getDefinition())
    collectFields(def, items);
}

// The first range that contains the place, or its token.
lsp::Range rangeOf(const SourceManager &sm, SourceLocation loc, ArrayRef<CharSourceRange> ranges,
                   const LangOptions &options) {
  loc = sm.getFileLoc(loc);
  auto file = sm.getFileID(loc);
  for (auto range : ranges) {
    range = Lexer::makeFileCharRange(range, sm, options);
    if (range.isValid() && sm.getFileID(range.getBegin()) == file &&
        sm.getFileOffset(range.getBegin()) <= sm.getFileOffset(loc) &&
        sm.getFileOffset(loc) < sm.getFileOffset(range.getEnd()))
      return {position(sm, range.getBegin()), position(sm, range.getEnd())};
  }
  auto start = position(sm, loc), end = position(sm, Lexer::getLocForEndOfToken(loc, 0, sm, options));
  return {start, end < start ? start : end};
}

struct Diagnoser : DiagnosticConsumer {
  Analysis &analysis;
  LangOptions options;
  bool dropped = false;
  explicit Diagnoser(Analysis &analysis) : analysis(analysis) {}

  void BeginSourceFile(const LangOptions &chosen, const Preprocessor *) override {
    options = chosen;
  }

  void HandleDiagnostic(DiagnosticsEngine::Level level, const Diagnostic &diag) override {
    DiagnosticConsumer::HandleDiagnostic(level, diag);
    llvm::SmallString<128> text;
    diag.FormatDiagnostic(text);
    auto message = text.str().str();
    bool placed = diag.hasSourceManager() && diag.getLocation().isValid();
    if (level == DiagnosticsEngine::Note || level == DiagnosticsEngine::Remark) {
      if (dropped || analysis.problems.empty() || level == DiagnosticsEngine::Remark)
        return;
      auto &problem = analysis.problems.back();
      if (placed)
        note(problem, diag, message);
      fix(problem, diag, message);
      return;
    }
    dropped = level == DiagnosticsEngine::Ignored;
    if (dropped)
      return;
    Problem problem;
    problem.severity = level == DiagnosticsEngine::Warning ? lsp::DiagnosticSeverity::Warning
                                                           : lsp::DiagnosticSeverity::Error;
    problem.message = message;
    auto &ids = *diag.getDiags()->getDiagnosticIDs();
    if (diag.getID() < diag::DIAG_UPPER_LIMIT) {
      problem.code = ids.getWarningOptionForDiag(diag.getID()).str();
      if (problem.code.empty())
        problem.code = ids.getStableID(diag.getID());
      else
        problem.code = "-W" + problem.code;
    }
    if (placed) {
      auto &sm = diag.getSourceManager();
      auto loc = sm.getExpansionLoc(diag.getLocation());
      if (sm.isWrittenInMainFile(loc)) {
        problem.range = rangeOf(sm, diag.getLocation(), diag.getRanges(), options);
      } else {
        // The include that brings it is what this document has.
        note(problem, diag, "in this header");
        while (loc.isValid() && !sm.isWrittenInMainFile(loc))
          loc = sm.getIncludeLoc(sm.getFileID(loc));
        if (loc.isValid())
          problem.range = rangeOf(sm, loc, {}, options);
      }
    }
    analysis.problems.push_back(std::move(problem));
    fix(analysis.problems.back(), diag, {});
  }

  void note(Problem &problem, const Diagnostic &diag, StringRef message) {
    auto &sm = diag.getSourceManager();
    auto loc = sm.getFileLoc(diag.getLocation());
    if (auto file = sm.getFileEntryRefForID(sm.getFileID(loc)))
      problem.notes.push_back({celta::absolutePath(file->getName()),
                               rangeOf(sm, diag.getLocation(), diag.getRanges(), options),
                               message.str()});
  }

  void fix(const Problem &problem, const Diagnostic &diag, StringRef message) {
    if (diag.getFixItHints().empty() || !diag.hasSourceManager())
      return;
    auto &sm = diag.getSourceManager();
    Fix fix{problem.range, message.str(), {}};
    std::string removed, added;
    for (auto &hint : diag.getFixItHints()) {
      auto range = Lexer::makeFileCharRange(hint.RemoveRange, sm, options);
      if (range.isInvalid() || !sm.isWrittenInMainFile(range.getBegin()) ||
          hint.InsertFromRange.isValid())
        return;
      removed += Lexer::getSourceText(range, sm, options);
      added += hint.CodeToInsert;
      fix.edits.push_back(
          {{position(sm, range.getBegin()), position(sm, range.getEnd())}, hint.CodeToInsert});
    }
    if (fix.title.empty())
      fix.title = removed.empty() ? "Insert '" + added + "'"
                  : added.empty() ? "Remove '" + removed + "'"
                                  : "Change '" + removed + "' to '" + added + "'";
    analysis.fixes.push_back(std::move(fix));
  }
};

// What the text does not say: the members of each variable, types and parameters.
struct Outline : DynamicRecursiveASTVisitor {
  Analysis &analysis;
  ASTContext &ctx;
  SourceManager &sm;
  celta::Unit &unit;
  llvm::DenseSet<SourceLocation> seen;

  Outline(Analysis &analysis, ASTContext &ctx, celta::Unit &unit)
      : analysis(analysis), ctx(ctx), sm(ctx.getSourceManager()), unit(unit) {}

  bool here(SourceLocation loc) const { return loc.isFileID() && sm.isWrittenInMainFile(loc); }

  bool VisitVarDecl(VarDecl *decl) override {
    auto loc = decl->getLocation();
    if (!decl->getIdentifier() || decl->isInvalidDecl() || !here(loc) || !seen.insert(loc).second)
      return true;
    auto type = decl->getType();
    if (type->getContainedAutoType() && !type->isUndeducedType())
      analysis.hints.push_back(
          {position(sm, Lexer::getLocForEndOfToken(loc, 0, sm, ctx.getLangOpts())),
           lsp::InlayHintKind::Type, ": " + type.getAsString(ctx.getPrintingPolicy())});
    if (type->isPointerType())
      type = type->getPointeeType();
    auto &scope = analysis.variables.emplace_back();
    scope.name = decl->getName().str();
    scope.place = position(sm, loc);
    collectMembers(unit, type, dyn_cast<FunctionDecl>(decl->getDeclContext()), scope.items);
    return true;
  }

  bool VisitCallExpr(CallExpr *call) override {
    auto *fn = call->getDirectCallee();
    if (!fn)
      return true;
    auto callee = call->getCallee()->getExprLoc();
    for (unsigned i = 0; i < std::min(call->getNumArgs(), fn->getNumParams()); ++i) {
      auto *arg = call->getArg(i)->IgnoreImpCasts();
      auto loc = arg->getBeginLoc();
      auto name = fn->getParamDecl(i)->getName().ltrim('_');
      // The receiver of a method comes before its name.
      if (name.empty() || !here(loc) || !here(callee) || loc < callee || isa<CXXDefaultArgExpr>(arg))
        continue;
      auto text = Lexer::getSourceText(CharSourceRange::getTokenRange(arg->getSourceRange()), sm,
                                       ctx.getLangOpts());
      auto last = text.rsplit('.').second;
      if (text.ltrim("&*") == name || last == name || text.rsplit("->").second == name ||
          !seen.insert(loc).second)
        continue;
      analysis.hints.push_back(
          {position(sm, loc), lsp::InlayHintKind::Parameter, (name + ":").str()});
    }
    return true;
  }

  void missing(const celta::IncompleteImpl &impl) {
    for (auto loc : {impl.start, impl.open, impl.close})
      if (!here(loc))
        return;
    auto body = Lexer::getSourceText(
        CharSourceRange::getCharRange(impl.open.getLocWithOffset(1), impl.close), sm,
        ctx.getLangOpts());
    auto trimmed = body.rtrim();
    auto insert = impl.open.getLocWithOffset(1 + trimmed.size());
    auto indent = Lexer::getIndentationForLine(impl.start, sm).str();
    auto policy = ctx.getPrintingPolicy();
    policy.FullyQualifiedName = true;
    std::string text = trimmed.empty() ? "" : "\n";
    for (auto id : impl.missing) {
      auto *fn = impl.contract->methods.lookup(id);
      text += "\n" + indent + "  " + celta::signature(fn, id->getName(), policy) + " {\n";
      text += indent + "    __builtin_trap(); // TODO\n" + indent + "  }\n";
    }
    auto end = position(sm, impl.close);
    auto after = Lexer::getLocForEndOfToken(impl.close, 0, sm, ctx.getLangOpts());
    analysis.fixes.push_back({{position(sm, impl.start), position(sm, after)},
                              "Implement missing operations of " + impl.contract->name,
                              {{{position(sm, insert), end}, text + indent}}});
  }

  void visit(const celta::Space &space) {
    for (auto &[id, child] : space.children)
      visit(*child);
    if (!space.parent)
      return;
    for (auto *decl : space.context->decls())
      if (decl->getLocation().isValid() && sm.isWrittenInMainFile(decl->getLocation()))
        TraverseDecl(decl);
    auto &scope = analysis.spaces.emplace_back();
    scope.name = StringRef(space.path()).drop_back(2).str();
    for (auto &[id, child] : space.children)
      scope.items.push_back({id->getName().str(), CompletionKind::Module, {}});
    for (auto &[name, contract] : space.contracts)
      scope.items.push_back({name->getName().str(), CompletionKind::Interface, {}});
    for (auto &[name, decl] : space.members) {
      auto kind = isa<FunctionDecl>(decl)       ? CompletionKind::Function
                  : isa<EnumConstantDecl>(decl) ? CompletionKind::EnumMember
                  : isa<VarDecl>(decl)          ? CompletionKind::Variable
                                                : CompletionKind::Struct;
      auto *value = isa<EnumConstantDecl>(decl) ? nullptr : dyn_cast<ValueDecl>(decl);
      scope.items.push_back(
          {name->getName().str(), kind, value ? value->getType().getAsString() : std::string()});
    }
    for (auto &[name, tag] : space.tags)
      if (!space.member(name))
        scope.items.push_back({name->getName().str(), CompletionKind::Struct, {}});
  }

  void run() {
    for (auto &impl : unit.incomplete)
      missing(impl);
    celta::visitOperationBodies(unit, [&](FunctionDecl *fn) {
      if (sm.isWrittenInMainFile(fn->getLocation()))
        TraverseDecl(fn);
    });
    for (auto *decl : ctx.getTranslationUnitDecl()->decls())
      if (decl->getLocation().isValid() && sm.isWrittenInMainFile(decl->getLocation()))
        TraverseDecl(decl);
    visit(unit.global);
    std::map<std::string, std::vector<Item>> types;
    auto add = [&](const std::string &type, celta::Id id, FunctionDecl *op) {
      if (unit.typeFunctions.contains(op))
        types[type].push_back(
            {id->getName().str(), CompletionKind::Function, op->getType().getAsString()});
    };
    for (auto &[type, ops] : unit.operations)
      for (auto &[id, op] : ops)
        add(QualType(type, 0).getAsString(), id, op.pattern);
    for (auto &[key, family] : unit.families)
      for (auto &[id, op] : family.methods)
        add(key.first->path() + key.second->getName().str(), id, op);
    for (auto &[name, items] : types)
      analysis.types.push_back({name, {}, std::move(items)});
    llvm::sort(analysis.hints, [](auto &a, auto &b) { return a.place < b.place; });
  }
};

struct Host {
  const host::Setup &setup;
  Channel &server;
  Analysis analysis;
  // The last place that could have been the point.
  uint32_t last = 0;
  // Only in the process of one job.
  std::optional<Channel> self;
  uint32_t job = 0;
  host::Request request;
  Completion completion;
  bool completing = false;

  Host(const host::Setup &setup, Channel &server) : setup(setup), server(server) {}

  void reach(Preprocessor &pp) {
    if (self || !pp.isInPrimaryFile())
      return;
    last = static_cast<Lexer *>(pp.getCurrentFileLexer())->getCurrentBufferOffset();
    if (last < setup.point)
      return;
    serve();
    std::optional<unsigned> place;
    if (completing) {
      place = request.offset;
      request.text.insert(request.offset, 1, '\0');
    }
    pp.continueWith(request.text, place);
  }

  // Returns in a new process for each job.
  void serve() {
    // It has no owner, because a job would end the others with its copy.
    auto &jobs = *new std::map<uint32_t, Process>;
    std::deque<Message> messages;
    while (true) {
      std::vector<Channel *> channels{&server};
      for (auto &[id, process] : jobs)
        channels.push_back(&process.channel);
      waitFor(channels, -1);
      if (!server.receive(messages)) {
        jobs.clear();
        _exit(0);
      }
      for (; !messages.empty(); messages.pop_front()) {
        auto &message = messages.front();
        jobs.erase(message.job);
        if (message.kind == host::Cancel)
          continue;
        auto process = Process::split(self, false);
        if (self) {
          job = message.job;
          completing = message.kind == host::Complete;
          celta::Reader{message.data}(request);
          return;
        }
        if (process)
          jobs.try_emplace(message.job, std::move(*process));
        else
          server.send(host::Answer, message.job);
      }
      for (auto it = jobs.begin(); it != jobs.end();) {
        std::deque<Message> answers;
        bool alive = it->second.channel.receive(answers);
        if (alive && answers.empty()) {
          ++it;
          continue;
        }
        server.send(host::Answer, it->first, answers.empty() ? "" : answers.front().data);
        it = jobs.erase(it);
      }
    }
  }

  void finish() {
    celta::Writer write;
    completing ? write(completion) : write(analysis);
    self->send(host::Answer, job, write.data);
    self->finish();
  }
};

struct Places : PPCallbacks {
  Host &host;
  Preprocessor &pp;
  Places(Host &host, Preprocessor &pp) : host(host), pp(pp) {}
  void FileChanged(SourceLocation, FileChangeReason reason, SrcMgr::CharacteristicKind,
                   FileID) override {
    if (reason == EnterFile || reason == ExitFile)
      host.reach(pp);
  }
  void FileSkipped(const FileEntryRef &, const Token &, SrcMgr::CharacteristicKind) override {
    host.reach(pp);
  }
  bool FileNotFound(StringRef) override {
    host.analysis.missing = true;
    return false;
  }
};

struct Collector : SemaConsumer {
  Host &host;
  std::vector<celta::MacroUse> macros;
  celta::Unit *unit = nullptr;
  SmallVector<celta::Reference> references;
  explicit Collector(Host &host) : host(host) {}
  void InitializeSema(Sema &S) override {
    unit = &celta::unit(S);
    unit->references = &references;
  }
  void HandleTranslationUnit(ASTContext &ctx) override {
    if (!host.self)
      return;
    if (host.completing)
      host.finish();
    auto &sm = ctx.getSourceManager();
    auto &analysis = host.analysis;
    for (auto it = sm.fileinfo_begin(); it != sm.fileinfo_end(); ++it)
      analysis.dependencies.insert(celta::absolutePath(it->first.getName()));
    Outline(analysis, ctx, *unit).run();
    celta::SymbolRequest request;
    request.root = host.setup.root;
    request.details = true;
    request.files[sm.getMainFileID()] = &analysis.table;
    celta::collectSymbols(ctx, *unit, macros, references, request);
    host.finish();
  }
};

// Asks Clang what fits at a position, and adds the operations of Celta.
struct Completer : CodeCompleteConsumer {
  Host &host;
  CodeCompletionTUInfo info;

  explicit Completer(Host &host)
      : CodeCompleteConsumer(options()), host(host),
        info(std::make_shared<GlobalCodeCompletionAllocator>()) {}
  static CodeCompleteOptions options() {
    CodeCompleteOptions options;
    options.IncludeMacros = true;
    return options;
  }
  CodeCompletionAllocator &getAllocator() override { return info.getAllocator(); }
  CodeCompletionTUInfo &getCodeCompletionTUInfo() override { return info; }

  void ProcessCodeCompleteResults(Sema &S, CodeCompletionContext context,
                                  CodeCompletionResult *results, unsigned count) override {
    auto kind = context.getKind();
    if (kind == CodeCompletionContext::CCC_DotMemberAccess ||
        kind == CodeCompletionContext::CCC_ArrowMemberAccess)
      return collectMembers(celta::unit(S), context.getBaseType(), S.getCurFunctionDecl(),
                            host.completion.items);
    for (auto &result : ArrayRef(results, count)) {
      if (result.Kind == CodeCompletionResult::RK_Keyword) {
        add(result.Keyword, CompletionKind::Keyword);
      } else if (result.Kind == CodeCompletionResult::RK_Macro) {
        add(result.Macro->getName(), CompletionKind::Constant);
      } else if (result.Kind == CodeCompletionResult::RK_Declaration &&
                 result.Declaration->getIdentifier()) {
        auto *decl = result.Declaration;
        auto *value = dyn_cast<ValueDecl>(decl);
        auto kind = isa<FunctionDecl>(decl)       ? CompletionKind::Function
                    : isa<FieldDecl>(decl)        ? CompletionKind::Field
                    : isa<EnumConstantDecl>(decl) ? CompletionKind::EnumMember
                    : value                       ? CompletionKind::Variable
                                                  : CompletionKind::Struct;
        add(decl->getName(), kind, value ? value->getType().getAsString() : std::string());
      }
    }
  }
  void add(StringRef name, CompletionKind kind, std::string detail = {}) {
    // Reserved names are noise until somebody asks for them.
    StringRef prefix = host.request.prefix;
    if (name.starts_with_insensitive(prefix) && (!name.starts_with("_") || prefix.starts_with("_")))
      host.completion.items.push_back({name.str(), kind, std::move(detail)});
  }

  void ProcessOverloadCandidates(Sema &S, unsigned current, OverloadCandidate *candidates,
                                 unsigned count, SourceLocation, bool) override {
    auto &answer = host.completion;
    auto policy = S.getPrintingPolicy();
    policy.FullyQualifiedName = true;
    answer.active = current;
    for (auto &candidate : ArrayRef(candidates, count)) {
      std::string label;
      std::vector<std::string> names;
      if (auto *fn = candidate.getFunction()) {
        if (auto *pattern = celta::unit(S).specialization(fn).pattern)
          fn = pattern;
        label = celta::signature(fn, fn->getName(), policy);
        for (auto *param : fn->parameters())
          names.push_back(celta::declarator(param->getOriginalType(), param->getName(), policy));
      } else if (auto *type = dyn_cast_or_null<FunctionProtoType>(candidate.getFunctionType())) {
        label = celta::declarator(QualType(type, 0), {}, policy);
        for (auto param : type->param_types())
          names.push_back(param.getAsString(policy));
      } else {
        continue;
      }
      std::vector<lsp::Range> ranges;
      auto from = label.find('(');
      for (auto &name : names) {
        auto start = label.find(name, from);
        if (start == std::string::npos)
          break;
        from = start + name.size();
        ranges.push_back({{0, celta::utf16Width(StringRef(label).take_front(start))},
                          {0, celta::utf16Width(StringRef(label).take_front(from))}});
      }
      answer.signatures.push_back(std::move(label));
      answer.parameters.push_back(std::move(ranges));
    }
  }
};

struct Action : SyntaxOnlyAction {
  Host &host;
  explicit Action(Host &host) : host(host) {}
  bool BeginInvocation(CompilerInstance &compiler) override {
    compiler.setCodeCompletionConsumer(new Completer(host));
    return true;
  }
  std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance &compiler, StringRef) override {
    auto collector = std::make_unique<Collector>(host);
    auto &pp = compiler.getPreprocessor();
    pp.addPPCallbacks(celta::recordMacros(compiler.getSourceManager(), collector->macros));
    pp.addPPCallbacks(std::make_unique<Places>(host, pp));
    return collector;
  }
};

struct Factory : tooling::FrontendActionFactory {
  llvm::function_ref<std::unique_ptr<FrontendAction>()> make;
  explicit Factory(llvm::function_ref<std::unique_ptr<FrontendAction>()> make) : make(make) {}
  std::unique_ptr<FrontendAction> create() override { return celta::withDialect(make()); }
};

// The command of one file, wherever it came from.
struct SingleCommand : tooling::CompilationDatabase {
  tooling::CompileCommand command;
  explicit SingleCommand(tooling::CompileCommand command) : command(std::move(command)) {}
  std::vector<tooling::CompileCommand> getCompileCommands(StringRef) const override {
    return {command};
  }
};
} // namespace

bool Project::load(std::string &error, bool &changed) {
  if (directory.empty()) {
    SmallString<256> folder;
    if (auto problem = llvm::sys::fs::real_path(".", folder)) {
      error = problem.message();
      return false;
    }
    auto here = folder.str().str();
    directory = findDatabase(here);
    if (directory.empty()) {
      if (root = celta::projectRoot(here + "/."); root.empty())
        root = here;
      return true;
    }
  }
  llvm::sys::fs::file_status status;
  llvm::sys::fs::status(directory + "/compile_commands.json", status);
  auto time = status.getLastModificationTime();
  if (database && time == loaded)
    return true;
  auto next =
      tooling::CompilationDatabase::loadFromDirectory(directory, error);
  // While a build writes it, the previous one still serves.
  if (!next)
    return database != nullptr;
  changed = true;
  database = std::move(next);
  loaded = time;
  sources.clear();
  others.clear();
  lenders.clear();
  roots.clear();
  auto commands = database->getAllCompileCommands();
  llvm::stable_sort(commands, [](auto &a, auto &b) {
    return a.CommandLine.size() > b.CommandLine.size();
  });
  // A module can be a repository of its own.
  std::map<std::string, size_t> votes;
  std::set<std::string> native;
  for (auto &command : commands) {
    auto &folder = resolve(command);
    if (llvm::is_contained(command.CommandLine, "-fcelta")) {
      ++votes[folder];
      native.insert(command.Filename);
      sources.push_back(std::move(command));
    } else {
      others.push_back(command.Filename);
    }
  }
  llvm::erase_if(others, [&](auto &file) { return native.contains(file); });
  if (!votes.empty())
    root = llvm::max_element(votes, [](auto &a, auto &b) { return a.second < b.second; })->first;
  return true;
}

const std::string &Project::resolve(tooling::CompileCommand &command) {
  SmallString<256> file(command.Filename);
  llvm::sys::path::make_absolute(command.Directory, file);
  llvm::sys::path::remove_dots(file, true);
  command.Filename = file.str().str();
  auto [it, fresh] = roots.try_emplace(llvm::sys::path::parent_path(file).str());
  auto &[written, real] = it->second;
  if (fresh) {
    written = celta::projectRoot(file);
    SmallString<256> found;
    real = llvm::sys::fs::real_path(written, found) ? written : found.str().str();
  }
  if (written == real)
    return real;
  auto change = [&](std::string &text) {
    text = llvm::join(llvm::split(text, written + "/"), real + "/");
  };
  llvm::for_each(command.CommandLine, change);
  change(command.Filename);
  command.Directory += "/";
  change(command.Directory);
  return real;
}

std::string Project::otherCompiler() const {
  if (sources.empty())
    return {};
  auto &command = sources.front();
  SmallString<256> named(command.CommandLine.front()), compiler, own;
  if (llvm::sys::path::filename(named) != "celta")
    return {};
  if (auto found = llvm::sys::findProgramByName(named))
    named = *found;
  llvm::sys::path::make_absolute(command.Directory, named);
  if (llvm::sys::fs::real_path(named, compiler) || !llvm::sys::fs::can_execute(compiler) ||
      (!llvm::sys::fs::real_path(include + "/../bin/celta", own) && own == compiler))
    return {};
  return compiler.str().str();
}

static bool includes(const std::string &source, StringRef header) {
  auto text = llvm::MemoryBuffer::getFile(source);
  if (!text)
    return false;
  for (auto rest = (*text)->getBuffer(); !rest.empty();) {
    auto [before, after] = rest.split(header);
    if (!before.empty() && StringRef("/\"<").contains(before.back()) &&
        !after.empty() && StringRef("\">").contains(after.front()))
      return true;
    rest = after;
  }
  return false;
}

// The nearest source that includes the file, or else the one of its folder
// that knows the most include paths.
std::string Project::lender(const std::string &path) {
  if (auto it = lenders.find(path); it != lenders.end())
    return it->second;
  auto shared = [&](const std::string &source) {
    size_t most = 0;
    for (size_t i = 0; i < source.size() && source[i] == path[i]; ++i)
      if (source[i] == '/')
        most = i + 1;
    return most;
  };
  std::vector<std::pair<size_t, const std::string *>> order;
  for (auto &source : sources)
    order.push_back({shared(source.Filename), &source.Filename});
  llvm::stable_sort(order,
                    [](auto &a, auto &b) { return a.first > b.first; });
  // Only a public header is named by its path. Others share their names.
  auto name = StringRef(path).rsplit("/include/").second;
  bool open = !name.empty();
  if (!open)
    name = llvm::sys::path::filename(path);
  for (auto [length, source] : order)
    if ((open || length == order.front().first) && includes(*source, name))
      return lenders[path] = *source;
  return lenders[path] = order.empty() ? std::string() : *order.front().second;
}

std::vector<tooling::CompileCommand> Project::commandsOf(const std::string &path) {
  if (!database)
    return {};
  auto commands = database->getCompileCommands(path);
  llvm::for_each(commands, [&](auto &command) { resolve(command); });
  if (!commands.empty() && commands.front().Heuristic.empty())
    return commands;
  auto source = lender(path);
  if (source.empty())
    return {};
  commands = database->getCompileCommands(source);
  if (commands.empty())
    return {};
  resolve(commands.front());
  return {tooling::transferCompileCommand(std::move(commands.front()), path)};
}

std::optional<tooling::CompileCommand> Project::command(const std::string &path, bool celta) {
  auto commands = commandsOf(path);
  if (!celta && (commands.empty() || !commands.front().Heuristic.empty()))
    return std::nullopt;
  if (commands.empty())
    commands = tooling::FixedCompilationDatabase(root.empty() ? celta::absolutePath(".") : root,
                                                 {"-x", "c", "-fcelta", "-Iinclude"})
                   .getCompileCommands(path);
  return commands.front();
}

void compile(const Project &project, const tooling::CompileCommand &command,
             const std::string &path, const Texts &texts, DiagnosticConsumer &diagnostics,
             llvm::function_ref<std::unique_ptr<FrontendAction>()> make, ArrayRef<std::string> options,
             llvm::IntrusiveRefCntPtr<llvm::vfs::FileSystem> files) {
  SingleCommand single(command);
  tooling::ClangTool tool(single, {path}, std::make_shared<PCHContainerOperations>(),
                          files ? files : llvm::vfs::getRealFileSystem());
  tool.setDiagnosticConsumer(&diagnostics);
  tool.setPrintErrorMessage(false);
  for (auto &[name, text] : texts)
    tool.mapVirtualFile(name, text);
  // The command can reach the same file through a symbolic link.
  SmallString<256> named(command.Filename);
  llvm::sys::path::make_absolute(command.Directory, named);
  if (auto it = texts.find(path); it != texts.end())
    tool.mapVirtualFile(named, it->second);
  bool inferred = !command.Heuristic.empty();
  tool.appendArgumentsAdjuster([&](tooling::CommandLineArguments args, StringRef) {
    if (args.empty())
      return args;
    if (args.size() > 1 && args[1] == "cc")
      args.erase(args.begin() + 1);
    args.front() = project.include + "/../bin/celta";
    tooling::CommandLineArguments added;
    if (llvm::is_contained(args, "-fcelta")) {
      llvm::erase(args, "-fcelta");
      llvm::erase(args, "-fcelta-index");
      llvm::erase_if(args, [](StringRef arg) { return arg.starts_with("-fcelta-build="); });
      added.assign(std::begin(celta::dialectFlags), std::end(celta::dialectFlags));
      added.insert(added.end(), {"-I", project.include});
    }
    // A header by itself does not use all that it declares.
    if (inferred)
      added.insert(added.end(), {"-Wno-pragma-once-outside-header", "-Wno-unused",
                                 "-Wno-undefined-internal"});
    added.push_back("-resource-dir=" + project.include + "/../share/celta/clang");
    llvm::append_range(added, options);
    // An inferred command names the file after --.
    args.insert(llvm::find(args, "--"), added.begin(), added.end());
    return args;
  });
  Factory factory(make);
  tool.run(&factory);
}

uint32_t host::pointOf(StringRef text) {
  LangOptions options;
  options.C23 = options.LineComment = true;
  auto preamble = text.take_front(Lexer::ComputePreamble(text, options).Size);
  uint32_t point = 0;
  for (size_t start = 0; start < preamble.size();) {
    auto end = std::min(preamble.find('\n', start), preamble.size() - 1) + 1;
    auto line = preamble.slice(start, end).ltrim(" \t");
    if (line.consume_front("#") && line.ltrim(" \t").starts_with("include"))
      point = end;
    start = end;
  }
  return point;
}

void host::run(const Setup &setup, Channel &server) {
  Host host(setup, server);
  std::string buffer(setup.capacity, ' ');
  auto texts = setup.texts;
  auto &text = texts.at(setup.path);
  llvm::copy(text, buffer.begin());
  text = buffer;
  Diagnoser diagnoser(host.analysis);
  compile(setup.project, setup.command, setup.path, texts, diagnoser,
          [&] { return std::make_unique<Action>(host); }, {"-fparse-all-comments"});
  // The compiler gave up before the end of the file.
  if (host.self)
    host.finish();
  if (host.analysis.problems.empty())
    host.analysis.problems.push_back({{}, lsp::DiagnosticSeverity::Error,
                                      "the command of this file cannot be analyzed", {}, {}});
  celta::Writer write;
  write(host.last, host.analysis);
  server.send(Unreached, 0, write.data);
}
