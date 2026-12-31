#include "symbols.h"
#include "clang/AST/DynamicRecursiveASTVisitor.h"
#include "clang/Lex/Lexer.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/xxhash.h"

namespace celta {
using namespace clang;
namespace lsp = llvm::lsp;

int utf16Width(StringRef text) {
  int n = 0;
  for (unsigned char c : text.bytes())
    n += (c < 0x80 || c >= 0xc0) + (c >= 0xf0);
  return n;
}

lsp::Position position(const SourceManager &sm, SourceLocation loc) {
  if (loc.isInvalid())
    return {};
  auto [file, offset] = sm.getDecomposedLoc(sm.getExpansionLoc(loc));
  auto prefix = sm.getBufferData(file).take_front(offset);
  return {int(sm.getLineNumber(file, offset)) - 1,
          utf16Width(prefix.take_back(sm.getColumnNumber(file, offset) - 1))};
}

std::string absolutePath(StringRef name) {
  llvm::SmallString<256> file(name);
  if (name.empty() || llvm::sys::fs::make_absolute(file))
    return {};
  llvm::sys::path::remove_dots(file, true);
  return file.str().str();
}

std::string projectRoot(StringRef file) {
  for (StringRef mark : {"/.git", "/compile_commands.json"})
    for (auto folder = llvm::sys::path::parent_path(file); !folder.empty();
         folder = llvm::sys::path::parent_path(folder))
      if (llvm::sys::fs::exists(folder + mark))
        return folder.str();
  return {};
}

StringRef insideRoot(StringRef root, StringRef path) {
  auto rest = path;
  return !root.empty() && rest.consume_front(root) && rest.consume_front("/") ? rest : path;
}

bool isProjectFile(StringRef root, StringRef path) {
  auto inside = insideRoot(root, path);
  return inside.size() < path.size() && !inside.starts_with(".") && !inside.contains("/.");
}

SourceLocation writtenLocation(const SourceManager &sm, SourceLocation loc) {
  if (!loc.isMacroID())
    return loc;
  auto file = sm.getFileLoc(loc);
  return file == sm.getSpellingLoc(loc) ? file : SourceLocation();
}

std::string declarator(QualType type, StringRef name, const PrintingPolicy &policy) {
  std::string text;
  llvm::raw_string_ostream out(text);
  type.print(out, policy, name);
  if (!name.empty() && StringRef(text).ends_with(name)) {
    auto end = text.size() - name.size();
    auto space = StringRef(text).take_front(end).find_last_not_of('*');
    if (space < end && space + 1 < end && text[space] == ' ')
      std::rotate(text.begin() + space, text.begin() + space + 1, text.begin() + end);
  }
  return text;
}

// Only the instantiated body resolves field accesses through Self.
void visitOperationBodies(const Unit &unit, llvm::function_ref<void(FunctionDecl *)> visit) {
  for (auto &[type, ops] : unit.operations)
    for (auto &[name, op] : ops)
      if (op.defined)
        for (auto &[args, fn] : unit.functions.at(op.pattern).instances)
          if (!fn->isInvalidDecl() && fn->doesThisDeclarationHaveABody())
            visit(fn);
}

std::string signature(const FunctionDecl *fn, StringRef name, const PrintingPolicy &policy) {
  std::string args = name.str() + "(";
  for (auto *param : fn->parameters()) {
    if (param != fn->getParamDecl(0))
      args += ", ";
    args += declarator(param->getOriginalType(), param->getName(), policy);
  }
  if (fn->isVariadic())
    args += fn->getNumParams() ? ", ..." : "...";
  else if (!fn->getNumParams() && fn->hasPrototype())
    args += "void";
  return declarator(fn->getReturnType(), args + ")", policy);
}

namespace {
uint64_t hashName(StringRef text) {
  return text.empty() ? 0 : llvm::xxh3_64bits(llvm::arrayRefFromStringRef(text)) | 1;
}

// Names each declaration so that other units, and later versions of its file, agree.
class Names {
  ASTContext &ctx;
  SourceManager &sm;
  Unit &unit;
  StringRef root;
  struct Method {
    std::string name;
    uint64_t owner = 0;
  };
  llvm::DenseMap<const Decl *, Method> methods;
  llvm::DenseMap<SourceLocation, uint64_t> operations;
  llvm::DenseMap<const Decl *, std::string> known;
  llvm::DenseMap<FileID, std::string> files;
  std::map<uint64_t, std::set<uint64_t>> others;

  const std::string &file(SourceLocation loc) {
    auto id = sm.getFileID(sm.getExpansionLoc(loc));
    auto [it, fresh] = files.try_emplace(id);
    if (fresh)
      if (auto entry = sm.getFileEntryRefForID(id)) {
        auto path = absolutePath(entry->getName());
        // The place of a toolchain changes between machines, so only its file names count.
        it->second = (isProjectFile(root, path) ? insideRoot(root, path)
                                                : llvm::sys::path::filename(path)).str();
      }
    return it->second;
  }
  std::string at(SourceLocation loc) {
    return file(loc) + ":" + std::to_string(sm.getFileOffset(sm.getExpansionLoc(loc))) + ":";
  }

  static std::string method(const celta::Interface &I, Id id) {
    return "I:" + I.name + "::" + id->getName().str();
  }

  std::string type(QualType T) {
    if (auto *record = T->getAsRecordDecl())
      return name(record);
    return "B:" + T.getCanonicalType().getAsString();
  }

  void addInterfaces(const Space &space) {
    for (auto &[id, child] : space.children)
      addInterfaces(*child);
    for (auto &[id, I] : space.contracts)
      for (auto [op, fn] : I.methods) {
        methods[fn] = {method(I, op), 0};
        operations[fn->getLocation()] = hashName(method(I, op));
      }
  }

  std::string make(const NamedDecl *decl) {
    auto *context = decl->getDeclContext();
    if (isa<ParmVarDecl>(decl) || isTypeParameter(decl) ||
        decl->getParentFunctionOrMethod())
      return "L:" + at(decl->getLocation()) + decl->getName().str();
    if (auto *field = dyn_cast<FieldDecl>(decl))
      return name(field->getParent()) + "." + field->getName().str();
    if (auto *record = dyn_cast<RecordDecl>(decl)) {
      if (auto *family = unit.family(ctx.getCanonicalTagType(record)))
        record = family->record;
      if (auto *family = unit.recordFamilies.lookup(record))
        return "T:" + file(record->getLocation()) + ":" + family->space->path() +
               family->alias->getName().str();
      if (auto *alias = record->getTypedefNameForAnonDecl())
        return name(alias);
      if (!record->getIdentifier()) {
        unsigned position = 0;
        for (auto *sibling : context->decls()) {
          if (sibling == record)
            break;
          position += isa<TagDecl>(sibling);
        }
        auto *outer = dyn_cast<RecordDecl>(context);
        return (outer ? name(outer) : "T:" + file(record->getLocation())) + "#" +
               std::to_string(position);
      }
    }
    if (auto *alias = dyn_cast<TypedefNameDecl>(decl))
      // typedef struct Name {...} Name declares one thing for whoever reads it.
      if (auto *tag = alias->getUnderlyingType()->getAsTagDecl();
          tag && tag->getIdentifier() && tag->getIdentifier() == alias->getIdentifier())
        return link(name(tag), alias);
    auto qualified = decl->getQualifiedNameAsString();
    if (isa<FunctionDecl, VarDecl>(decl) && decl->getFormalLinkage() == Linkage::External)
      return "F:" + qualified;
    // The file with the body, because not every unit sees the same declarations.
    auto *anchor = cast<NamedDecl>(decl->getCanonicalDecl());
    if (auto *tag = dyn_cast<TagDecl>(decl))
      if (auto *body = tag->getDefinition())
        anchor = body;
    return link(inFile(anchor), decl);
  }

  std::string inFile(const Decl *decl) {
    return (isa<TypeDecl>(decl) ? "T:" : "S:") + file(decl->getLocation()) + ":" +
           cast<NamedDecl>(decl)->getQualifiedNameAsString();
  }
  // The name that a unit without the other declarations gives to each one.
  std::string link(std::string text, const Decl *decl) {
    for (auto *other : decl->redecls())
      if (auto name = inFile(other); name != text)
        others[hashName(text)].insert(hashName(name));
    return text;
  }

  const NamedDecl *pattern(const NamedDecl *decl) const {
    if (auto *fn = dyn_cast<FunctionDecl>(decl))
      if (auto *generic = unit.specialization(fn).pattern)
        return generic;
    return decl;
  }

public:
  Names(ASTContext &ctx, Unit &unit, StringRef root)
      : ctx(ctx), sm(ctx.getSourceManager()), unit(unit), root(root) {
    addInterfaces(unit.global);
    for (auto &[key, ops] : unit.operations)
      for (auto &[id, op] : ops) {
        Method made{"O:" + type(QualType(key, 0)) + "::" + id->getName().str(),
                    op.owner ? hashName(method(*op.owner, id)) : 0};
        methods.try_emplace(pattern(op.pattern), made);
        if (op.external)
          methods.try_emplace(pattern(op.external), made);
      }
    for (auto &[key, family] : unit.families)
      for (auto &[id, fn] : family.methods) {
        Method made{"O:" + name(family.record) + "::" + id->getName().str(), 0};
        for (auto &conformance : family.conformances)
          if (conformance.interface->methods.contains(id))
            made.owner = hashName(method(*conformance.interface, id));
        methods.try_emplace(pattern(fn), made);
      }
    // A prototype and its body are one generic.
    for (auto &[fn, generic] : unit.separate) {
      auto it = methods.find(pattern(generic->declaration));
      auto made = it == methods.end() ? Method{"G:" + generic->name, 0} : it->second;
      methods[pattern(fn)] = made;
    }
  }

  const std::string &name(const NamedDecl *decl) {
    decl = pattern(decl);
    if (auto it = known.find(decl); it != known.end())
      return it->second;
    auto it = methods.find(decl);
    auto text = it == methods.end() ? make(decl) : it->second.name;
    return known[decl] = std::move(text);
  }
  std::pair<uint64_t, uint64_t> id(const NamedDecl *decl) {
    auto it = methods.find(pattern(decl));
    return {hashName(name(decl)), it == methods.end() ? 0 : it->second.owner};
  }
  // The interface that declares an operation there, and not the types that promise it.
  uint64_t operation(SourceLocation loc) const { return operations.lookup(loc); }
  uint64_t interface(const celta::Interface &I) { return hashName("I:" + I.name); }
  const std::set<uint64_t> *alternatives(uint64_t id) const {
    auto it = others.find(id);
    return it == others.end() ? nullptr : &it->second;
  }
  uint64_t place(SourceLocation loc) { return hashName("L:" + at(loc)); }
  uint64_t macro(SourceLocation loc, StringRef name) {
    return hashName("M:" + file(loc) + ":" + name.str());
  }
};

struct Visitor : DynamicRecursiveASTVisitor {
  const SymbolRequest &request;
  ASTContext &ctx;
  SourceManager &sm;
  Unit &unit;
  Names names;
  PrintingPolicy policy;
  llvm::DenseMap<SourceLocation, std::pair<SymbolTable *, uint32_t>> seen;
  llvm::DenseMap<SourceLocation, uint32_t> hovers;
  llvm::DenseMap<std::pair<SymbolTable *, FileID>, uint32_t> targets;
  llvm::DenseSet<SourceLocation> calls;
  llvm::DenseSet<std::pair<SourceLocation, const Decl *>> expanded;
  struct Body {
    lsp::Range range;
    uint64_t id;
  };
  llvm::DenseMap<SymbolTable *, std::vector<Body>> bodies;

  Visitor(const SymbolRequest &request, ASTContext &ctx, Unit &unit)
      : request(request), ctx(ctx), sm(ctx.getSourceManager()), unit(unit),
        names(ctx, unit, request.root), policy(ctx.getPrintingPolicy()) {
    policy.FullyQualifiedName = true;
  }

  SymbolTable *table(SourceLocation loc) const {
    return loc.isFileID() ? request.files.lookup(sm.getFileID(loc)) : nullptr;
  }

  std::string comment(SourceLocation loc) const {
    auto [file, offset] = sm.getDecomposedLoc(loc);
    auto *comments = ctx.Comments.getCommentsInFile(file);
    if (!comments)
      return {};
    auto it = comments->lower_bound(offset);
    if (it == comments->begin())
      return {};
    auto *raw = std::prev(it)->second;
    auto end = sm.getFileOffset(raw->getEndLoc());
    if (end > offset || raw->isTrailingComment())
      return {};
    auto gap = sm.getBufferData(file).slice(end, offset);
    auto prefix = gap.trim();
    if (gap.count('\n') > 1 || (!prefix.empty() && prefix != "interface" && prefix != "#define" &&
                                prefix != "[[nodiscard]]"))
      return {};
    return raw->getFormattedText(sm, ctx.getDiagnostics());
  }

  std::string describe(const Symbol &s, SourceLocation loc, NamedDecl *decl,
                       const celta::Interface *contract) {
    std::string code = s.detail;
    if (contract) {
      code += " {";
      for (auto [id, fn] : contract->methods)
        code += "\n  " + signature(fn, id->getName(), policy) + ";";
      code += "\n}";
    } else if (auto *fn = dyn_cast_or_null<FunctionDecl>(decl)) {
      loc = fn->getBeginLoc();
      code = signature(fn, s.kind == Symbol::Method ? s.name : fn->getQualifiedNameAsString(),
                       policy);
      if (auto it = unit.functions.find(fn);
          it != unit.functions.end() && it->second.range.isValid()) {
        auto range = it->second.range;
        auto prefix = Lexer::getSourceText(CharSourceRange::getTokenRange(range), sm,
                                           ctx.getLangOpts());
        if (prefix.starts_with("generic")) {
          // Methods share the impl's generic parameters but have their own docs.
          if (s.kind != Symbol::Method)
            loc = range.getBegin();
          code = prefix.str() + "\n" + code;
        }
      }
    } else if (decl) {
      loc = decl->getBeginLoc();
      QualType type;
      if (auto *alias = dyn_cast<TypedefNameDecl>(decl))
        type = alias->getUnderlyingType();
      else if (auto *value = dyn_cast<ValueDecl>(decl)) {
        type = value->getType();
        code = declarator(type, decl->getName(), policy);
        if (type->isPointerType())
          type = type->getPointeeType();
      }
      auto *record = type.isNull() ? nullptr : type->getAsRecordDecl();
      if (auto *def = record ? record->getDefinition() : nullptr;
          def && !unit.resultTypes.contains(typeKey(type))) {
        if (s.kind == Symbol::TypeName)
          code = std::string(def->isUnion() ? "union " : "struct ") + s.detail;
        code += " {";
        for (auto *field : def->fields())
          code += "\n  " + declarator(field->getType(), field->getName(), policy) + ";";
        code += "\n}";
        if (auto *family = unit.recordFamilies.lookup(def))
          loc = family->start;
      }
    }
    auto docs = loc.isFileID() ? comment(loc) : std::string();
    return "```celta\n" + code + "\n```" + (docs.empty() ? "" : "\n\n" + docs);
  }

  lsp::Range range(SourceLocation loc) {
    auto end = Lexer::getLocForEndOfToken(loc, 0, sm, ctx.getLangOpts());
    return {position(sm, loc), position(sm, end)};
  }

  // The place of the file in the table, or none if it is not a real one.
  uint32_t target(SymbolTable *table, SourceLocation loc) {
    auto file = sm.getFileID(loc);
    auto [it, fresh] = targets.try_emplace({table, file}, Symbol::none);
    if (fresh)
      if (auto entry = sm.getFileEntryRefForID(file)) {
        auto path = absolutePath(entry->getName());
        auto found = llvm::find(table->files, path);
        it->second = found - table->files.begin();
        if (found == table->files.end())
          table->files.push_back(path);
      }
    return it->second;
  }

  static const NamedDecl *typeOf(QualType T) {
    while (!T.isNull()) {
      if (auto *alias = T->getAs<TypedefType>())
        return alias->getDecl();
      if (auto *tag = T->getAsTagDecl())
        return tag;
      auto next = T->isArrayType() ? QualType(T->getArrayElementTypeNoTypeQual(), 0)
                                   : T->getPointeeType();
      if (next == T)
        break;
      T = next;
    }
    return nullptr;
  }

  static bool defines(const NamedDecl *decl) {
    if (auto *fn = dyn_cast<FunctionDecl>(decl))
      return fn->doesThisDeclarationHaveABody();
    if (auto *var = dyn_cast<VarDecl>(decl))
      return var->isThisDeclarationADefinition() != VarDecl::DeclarationOnly;
    if (auto *tag = dyn_cast<TagDecl>(decl))
      return tag->isThisDeclarationADefinition();
    return true;
  }

  struct Use {
    SourceLocation loc, decl;
    Symbol::Kind kind;
    std::string detail;
    StringRef expected = {};
    bool implementation = false;
    NamedDecl *named = nullptr;
    const celta::Interface *contract = nullptr;
    uint64_t id = 0;
  };

  void add(Use use) {
    auto loc = writtenLocation(sm, use.loc);
    auto *table = loc.isInvalid() ? nullptr : this->table(loc);
    if (!table || use.decl.isInvalid())
      return;
    if (seen.contains(loc))
      return;
    auto name = Lexer::getSourceText(CharSourceRange::getTokenRange(loc, loc), sm,
                                     ctx.getLangOpts());
    if (name.empty() || (!use.expected.empty() && name != use.expected))
      return;
    auto decl = sm.getExpansionLoc(use.decl);
    Symbol symbol;
    symbol.targetFile = target(table, decl);
    symbol.use = range(loc);
    if (symbol.targetFile == Symbol::none || symbol.use.start.line != symbol.use.end.line ||
        !(symbol.use.start < symbol.use.end))
      return;
    symbol.target = range(decl);
    // A name that a macro makes is not in the text of any file.
    if (isProjectFile(request.root, table->files[symbol.targetFile]) &&
        Lexer::getSourceText(CharSourceRange::getTokenRange(decl, decl), sm, ctx.getLangOpts()) ==
            name)
      symbol.roles |= Symbol::Inside;
    symbol.kind = use.kind;
    symbol.name = name.str();
    symbol.detail = std::move(use.detail);
    symbol.id = use.id;
    if (use.named)
      std::tie(symbol.id, symbol.owner) = names.id(use.named);
    if (auto id = loc == decl ? names.operation(loc) : 0)
      std::tie(symbol.id, symbol.owner) = std::pair(id, 0);
    if (auto *others = names.alternatives(symbol.id))
      for (auto other : *others)
        table->same.insert({symbol.id, other});
    if (use.implementation)
      symbol.roles |= Symbol::Implementation;
    if (loc == decl)
      symbol.roles |= Symbol::Declaration | (!use.named || defines(use.named) ? Symbol::Definition : 0);
    if (use.kind == Symbol::TypeParameter ||
        (use.named && isLocal(use.named)))
      symbol.roles |= Symbol::Local;
    seen[loc] = {table, uint32_t(table->symbols.size())};
    if (request.details)
      explain(*table, symbol, decl, use.named, use.contract);
    table->symbols.push_back(std::move(symbol));
  }

  void explain(SymbolTable &table, Symbol &symbol, SourceLocation decl, NamedDecl *named,
               const celta::Interface *contract) {
    auto *fn = dyn_cast_or_null<FunctionDecl>(named);
    if (fn)
      if (auto *pattern = unit.specialization(fn).pattern)
        named = fn = pattern;
    auto [hover, fresh] = hovers.try_emplace(decl, table.hovers.size());
    if (fresh)
      table.hovers.push_back(describe(symbol, decl, named, contract));
    symbol.hover = hover->second;
    if (fn && !symbol.is(Symbol::Declaration) &&
        !StringRef(symbol.detail).ends_with(fn->getType().getAsString())) {
      table.hovers.push_back(table.hovers[hover->second] + "\n\n`" + symbol.detail + "`");
      symbol.hover = table.hovers.size() - 1;
    }
    QualType type;
    if (auto *fn = dyn_cast_or_null<FunctionDecl>(named))
      type = fn->getReturnType();
    else if (auto *value = dyn_cast_or_null<ValueDecl>(named))
      type = value->getType();
    if (auto *found = typeOf(type); found && found->getLocation().isValid()) {
      auto loc = sm.getExpansionLoc(found->getLocation());
      symbol.typeFile = target(&table, loc);
      symbol.type = range(loc);
    }
  }

  std::string describeUse(NamedDecl *decl) const {
    if (!request.details) {
      // The spaces around it are enough to tell it from others with its name.
      auto name = decl->getQualifiedNameAsString();
      auto end = StringRef(name).rfind("::");
      return end == StringRef::npos ? std::string() : name.substr(0, end);
    }
    auto text = decl->getQualifiedNameAsString();
    if (auto *value = dyn_cast<ValueDecl>(decl))
      text += " : " + value->getType().getAsString();
    return text;
  }

  static bool isLocal(const NamedDecl *decl) {
    return isa<ParmVarDecl>(decl) || decl->getParentFunctionOrMethod();
  }

  // A macro of the project uses the name in its body.
  void expand(SourceLocation loc, NamedDecl *decl) {
    auto body = sm.getSpellingLoc(loc);
    auto use = sm.getExpansionLoc(loc);
    auto *table = this->table(use);
    // Only what has its name in the text of a file.
    if (!table || !decl->getIdentifier() || !decl->getLocation().isFileID() ||
        isTypeParameter(decl) || !expanded.insert({use, decl}).second)
      return;
    auto kind = kindOf(decl);
    auto path = target(table, decl->getLocation());
    auto macro = target(table, body);
    if (!kind || path == Symbol::none || macro == Symbol::none ||
        !isProjectFile(request.root, table->files[path]) ||
        !isProjectFile(request.root, table->files[macro]))
      return;
    Symbol symbol;
    symbol.use = range(use);
    bool local = isLocal(decl);
    symbol.targetFile = local ? path : macro;
    symbol.target = range(local ? decl->getLocation() : body);
    symbol.name = decl->getName().str();
    symbol.kind = *kind;
    symbol.roles = Symbol::Expanded | Symbol::Inside | (local ? Symbol::Local : 0);
    std::tie(symbol.id, symbol.owner) = names.id(decl);
    table->symbols.push_back(std::move(symbol));
  }

  static std::optional<Symbol::Kind> kindOf(const NamedDecl *decl) {
    if (isa<FunctionDecl>(decl))
      return Symbol::Function;
    if (isa<ParmVarDecl>(decl))
      return Symbol::Parameter;
    if (isa<VarDecl>(decl))
      return Symbol::Variable;
    if (isa<FieldDecl>(decl))
      return Symbol::Property;
    if (isa<EnumConstantDecl>(decl))
      return Symbol::EnumMember;
    if (isTypeParameter(decl))
      return Symbol::TypeParameter;
    if (isa<TypeDecl>(decl))
      return Symbol::TypeName;
    return std::nullopt;
  }

  // An instance and its fields are where something asks for it, and not where they are written.
  NamedDecl *generic(NamedDecl *decl) const {
    auto *field = dyn_cast_or_null<FieldDecl>(decl);
    auto *record = field ? field->getParent() : dyn_cast_or_null<RecordDecl>(decl);
    auto *family = record ? unit.family(ctx.getCanonicalTagType(record)) : nullptr;
    if (!family)
      return decl;
    if (!field)
      return family->record;
    for (auto *known : family->record->fields())
      if (known->getIdentifier() == field->getIdentifier())
        return known;
    return decl;
  }

  void named(SourceLocation loc, NamedDecl *decl) {
    decl = generic(decl);
    if (decl && loc.isMacroID() && writtenLocation(sm, loc).isInvalid() &&
        decl->getLocation().isValid() && !decl->isInvalidDecl())
      expand(loc, decl);
    loc = writtenLocation(sm, loc);
    if (!decl || !decl->getIdentifier() || decl->isInvalidDecl() || loc.isInvalid() || !table(loc))
      return;
    if (seen.contains(loc))
      return;
    auto kind = kindOf(decl);
    if (!kind)
      return;
    add({loc, decl->getLocation(), *kind, describeUse(decl), decl->getName(), false, decl});
  }

  bool VisitFunctionDecl(FunctionDecl *fn) override {
    auto begin = sm.getExpansionLoc(fn->getBeginLoc());
    if (auto *table = fn->doesThisDeclarationHaveABody() ? this->table(begin) : nullptr)
      bodies[table].push_back(
          {{position(sm, begin), position(sm, sm.getExpansionLoc(fn->getEndLoc()))},
           names.id(fn).first});
    return true;
  }
  bool VisitNamedDecl(NamedDecl *decl) override {
    named(decl->getLocation(), decl);
    return true;
  }
  bool VisitCallExpr(CallExpr *call) override {
    auto *callee = call->getCallee()->IgnoreParenImpCasts();
    auto loc = isa<DeclRefExpr>(callee) ? callee->getExprLoc() : SourceLocation();
    if (auto *member = dyn_cast<MemberExpr>(callee))
      loc = member->getMemberLoc();
    if (auto *member = dyn_cast<CeltaMemberExpr>(callee))
      loc = member->getMemberLoc();
    loc = writtenLocation(sm, loc);
    if (loc.isValid())
      calls.insert(loc);
    return true;
  }
  bool VisitDeclRefExpr(DeclRefExpr *expr) override {
    named(expr->getLocation(), expr->getDecl());
    return true;
  }
  bool VisitMemberExpr(MemberExpr *expr) override {
    named(expr->getMemberLoc(), expr->getMemberDecl());
    return true;
  }
  bool VisitDesignatedInitExpr(DesignatedInitExpr *expr) override {
    for (auto &part : expr->designators())
      if (part.isFieldDesignator())
        named(part.getFieldLoc(), part.getFieldDecl());
    return true;
  }
  bool VisitOffsetOfExpr(OffsetOfExpr *expr) override {
    for (unsigned i = 0; i < expr->getNumComponents(); ++i)
      if (auto &part = expr->getComponent(i); part.getKind() == OffsetOfNode::Field)
        named(part.getEndLoc(), part.getField());
    return true;
  }
  bool VisitTypedefTypeLoc(TypedefTypeLoc loc) override {
    named(loc.getNameLoc(), loc.getTypePtr()->getDecl());
    return true;
  }
  bool VisitTagTypeLoc(TagTypeLoc loc) override {
    named(loc.getNameLoc(), loc.getDecl());
    return true;
  }
  bool VisitCeltaTypeLoc(CeltaTypeLoc loc) override {
    if (auto *param = loc.getTypePtr()->getDecl(); param && !param->isImplicit())
      named(loc.getNameLoc(), param);
    return true;
  }

  bool wanted(const Decl *decl) const {
    return decl->getLocation().isValid() && table(sm.getExpansionLoc(decl->getLocation()));
  }
  void visit(const Space &space) {
    for (auto &[id, child] : space.children)
      visit(*child);
    if (space.parent)
      for (auto *decl : space.context->decls())
        if (wanted(decl))
          TraverseDecl(decl);
  }

  void run(ArrayRef<MacroUse> macros, ArrayRef<Reference> references) {
    for (auto [use, macro] : macros) {
      auto loc = writtenLocation(sm, use);
      auto define = macro->getDefinitionLoc();
      if (loc.isInvalid() || !table(loc) || sm.isWrittenInBuiltinFile(define) ||
          sm.isWrittenInCommandLineFile(define))
        continue;
      auto text = Lexer::getSourceText(
          CharSourceRange::getTokenRange(define, macro->getDefinitionEndLoc()), sm,
          ctx.getLangOpts());
      if (text.empty())
        continue;
      auto name = Lexer::getSourceText(CharSourceRange::getTokenRange(loc, loc), sm,
                                       ctx.getLangOpts());
      Use found{loc, define, Symbol::Macro, request.details ? "#define " + text.str() : ""};
      found.id = names.macro(define, name);
      add(std::move(found));
    }
    for (auto &ref : references) {
      static constexpr Symbol::Kind kinds[] = {Symbol::TypeName, Symbol::Interface,
                                               Symbol::Interface, Symbol::Method,
                                               Symbol::TypeParameter};
      if (!table(sm.getFileLoc(ref.use)))
        continue;
      Use use{ref.use, ref.declaration, kinds[ref.kind], request.details ? ref.type : ""};
      use.implementation = ref.kind == Reference::Implementation;
      use.named = generic(ref.decl);
      use.contract = ref.contract;
      use.id = ref.contract ? names.interface(*ref.contract) : names.place(ref.declaration);
      add(std::move(use));
    }
    visitOperationBodies(unit, [&](FunctionDecl *fn) {
      if (wanted(fn))
        TraverseDecl(fn);
    });
    for (auto *decl : ctx.getTranslationUnitDecl()->decls())
      if (wanted(decl))
        TraverseDecl(decl);
    visit(unit.global);
    for (auto loc : calls)
      if (auto it = seen.find(loc); it != seen.end())
        it->second.first->symbols[it->second.second].roles |= Symbol::Call;
    for (auto [file, table] : request.files) {
      llvm::sort(table->symbols, [](const Symbol &a, const Symbol &b) {
        return std::pair(a.use.start, a.id) < std::pair(b.use.start, b.id);
      });
      auto &found = bodies[table];
      llvm::sort(found, [](auto &a, auto &b) { return a.range.start < b.range.start; });
      auto body = found.begin();
      for (auto &symbol : table->symbols) {
        while (body != found.end() && body->range.end < symbol.use.start)
          ++body;
        if (body != found.end() && body->range.start <= symbol.use.start)
          symbol.container = body->id;
      }
    }
  }
};

struct Macros : PPCallbacks {
  SourceManager &sm;
  std::vector<MacroUse> &uses;
  Macros(SourceManager &sm, std::vector<MacroUse> &uses) : sm(sm), uses(uses) {}
  void add(const Token &name, const MacroInfo *macro) {
    if (macro && !macro->isBuiltinMacro())
      uses.push_back({name.getLocation(), macro});
  }
  void MacroExpands(const Token &name, const MacroDefinition &definition, SourceRange,
                    const MacroArgs *) override {
    add(name, definition.getMacroInfo());
  }
  void MacroDefined(const Token &name, const MacroDirective *macro) override {
    add(name, macro->getMacroInfo());
  }
};
} // namespace

std::unique_ptr<PPCallbacks> recordMacros(SourceManager &sm, std::vector<MacroUse> &uses) {
  return std::make_unique<Macros>(sm, uses);
}

void collectSymbols(ASTContext &ctx, Unit &unit, ArrayRef<MacroUse> macros,
                    ArrayRef<Reference> references, const SymbolRequest &request) {
  Visitor(request, ctx, unit).run(macros, references);
}
} // namespace celta
