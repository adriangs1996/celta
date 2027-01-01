#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/Basic/Celta.h"
#include "clang/Sema/Celta.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/xxhash.h"

// A separate body never sees the types of its callers. It is checked once with
// stand-ins that only offer what its signature promises, and it is generated
// for shapes: a size, an alignment and the symbols of the operations.
namespace celta {
std::string Request::symbol() const {
  return "celta.g." + generic + "." +
         llvm::utohexstr(llvm::xxh3_64bits(shapes), true, 16);
}

namespace {
template <unsigned N>
SemaBase::SemaDiagnosticBuilder error(Sema &S, SourceLocation loc,
                                      const char (&text)[N]) {
  return S.Diag(
      loc, S.getDiagnostics().getCustomDiagID(DiagnosticsEngine::Error, text));
}

// Such values cross a call by address: only their owner knows how to pass them.
bool byAddress(QualType T) {
  T = T.getCanonicalType();
  return T->isDependentType() && !T->isPointerType();
}
bool byAddress(const FunctionDecl *pattern) {
  return byAddress(pattern->getReturnType()) ||
         llvm::any_of(pattern->parameters(), [](const ParmVarDecl *P) {
           return byAddress(P->getType());
         });
}

void markSized(Unit &U, QualType T, bool value, SmallVectorImpl<bool> &sized) {
  T = T.getCanonicalType();
  if (auto *param = parameter(T)) {
    if (value)
      sized[param->getIndex()] = true;
  } else if (auto *pointer = dyn_cast<PointerType>(T)) {
    markSized(U, pointer->getPointeeType(), false, sized);
  } else if (auto *array = dyn_cast<ArrayType>(T)) {
    markSized(U, array->getElementType(), true, sized);
  } else if (auto *instance = U.instance(T)) {
    for (auto arg : instance->types)
      markSized(U, arg, true, sized);
  }
}

// What a body over an unknown T must not ask, seen before T has a stand-in.
class Rules : public RecursiveASTVisitor<Rules> {
  Sema &S;

public:
  bool ok = true;
  explicit Rules(Sema &S) : S(S) {}
  template <unsigned N> bool reject(SourceLocation loc, const char (&text)[N]) {
    ok = false;
    error(S, loc, text);
    return true;
  }
  bool constant(const Expr *E) {
    return E && E->isValueDependent() &&
           reject(E->getExprLoc(), "constant depends on a generic parameter");
  }
  bool VisitStaticAssertDecl(StaticAssertDecl *D) {
    constant(D->getAssertExpr());
    return true;
  }
  bool VisitCaseStmt(CaseStmt *C) {
    constant(C->getLHS());
    constant(C->getRHS());
    return true;
  }
  bool VisitDependentSizedArrayTypeLoc(DependentSizedArrayTypeLoc L) {
    return reject(L.getBeginLoc(), "array size depends on a generic parameter");
  }
  bool VisitDependentBitIntTypeLoc(DependentBitIntTypeLoc L) {
    return reject(L.getBeginLoc(), "constant depends on a generic parameter");
  }
  bool VisitFunctionProtoTypeLoc(FunctionProtoTypeLoc L) {
    auto *T = L.getTypePtr();
    if (byAddress(T->getReturnType()) ||
        llvm::any_of(T->param_types(), [](QualType P) { return byAddress(P); }))
      reject(L.getBeginLoc(),
             "function type takes a generic parameter by value, use a pointer");
    return true;
  }
  bool VisitAtomicTypeLoc(AtomicTypeLoc L) {
    if (L.getType()->isDependentType())
      reject(L.getBeginLoc(), "_Atomic needs a type that the body knows");
    return true;
  }
  bool VisitGenericSelectionExpr(GenericSelectionExpr *E) {
    if (E->isResultDependent())
      reject(E->getGenericLoc(), "_Generic depends on a generic parameter");
    return true;
  }
  bool VisitTypeTraitExpr(TypeTraitExpr *E) {
    constant(E);
    return true;
  }
  bool VisitChooseExpr(ChooseExpr *E) {
    constant(E->getCond());
    return true;
  }
  static bool isParameter(ASTContext &C, QualType T) {
    auto *param = parameter(C.getBaseElementType(T));
    // The fields of Self are known.
    return param && param->getDecl() &&
           !param->getDecl()->getIdentifier()->isStr("Self");
  }
  void initialized(QualType T, Expr *E) {
    auto *list = dyn_cast_or_null<InitListExpr>(E);
    if (list && list->getNumInits() && !T->isArrayType() &&
        isParameter(S.Context, T))
      reject(list->getBeginLoc(),
             "a generic parameter can only start as {} or as a copy");
  }
  bool VisitVarDecl(VarDecl *D) {
    if (D->isStaticLocal())
      reject(D->getLocation(),
             "static variable in a separate generic body, move it to the file");
    if (D->isConstexpr())
      constant(D->getInit());
    initialized(D->getType(), D->getInit());
    return true;
  }
  bool VisitCompoundLiteralExpr(CompoundLiteralExpr *E) {
    initialized(E->getType(), E->getInitializer());
    return true;
  }
  void signature(FunctionDecl *fn) {
    for (auto *P : fn->parameters())
      if (auto *info = P->getTypeSourceInfo())
        TraverseTypeLoc(info->getTypeLoc());
    if (auto L = fn->getFunctionTypeLoc())
      TraverseTypeLoc(L.getReturnLoc());
  }
};

// What only shows once every type in the body is known.
class Values : public RecursiveASTVisitor<Values> {
  Sema &S;
  Unit &U;

public:
  Values(Sema &S, Unit &U) : S(S), U(U) {}
  void opaque(const Expr *E) {
    if (E->getType()->isRecordType() && isAbstract(U, E->getType()))
      error(S, E->getExprLoc(),
            "cannot pass a generic parameter by value here");
  }
  bool VisitCallExpr(CallExpr *E) {
    auto T = E->getCallee()->getType();
    if (T->isPointerType())
      T = T->getPointeeType();
    auto *proto = T->getAs<FunctionProtoType>();
    if (proto && proto->isVariadic())
      for (unsigned i = proto->getNumParams(); i < E->getNumArgs(); ++i)
        opaque(E->getArg(i));
    return true;
  }
  bool VisitGCCAsmStmt(GCCAsmStmt *A) {
    for (auto *E : A->inputs())
      opaque(E);
    for (auto *E : A->outputs())
      opaque(E);
    return true;
  }
};

void name(Sema &S, FunctionDecl *fn, StringRef symbol) {
  fn->addAttr(AsmLabelAttr::CreateImplicit(S.Context, symbol));
  fn->addAttr(
      VisibilityAttr::CreateImplicit(S.Context, VisibilityAttr::Hidden));
}

Expr *reference(Sema &S, ValueDecl *D, SourceLocation loc) {
  return S.BuildDeclRefExpr(D, D->getType().getNonReferenceType(), VK_LValue,
                            loc);
}

// The same call with its generic values replaced by addresses.
FunctionDecl *lower(Sema &S, FunctionDecl *fn, FunctionDecl *pattern,
                    StringRef symbol, StorageClass storage) {
  auto &C = S.Context;
  auto loc = fn->getLocation();
  SmallVector<QualType> types;
  for (auto [actual, generic] :
       llvm::zip(fn->parameters(), pattern->parameters()))
    types.push_back(byAddress(generic->getType())
                        ? C.getPointerType(actual->getType())
                        : actual->getType().getUnqualifiedType());
  auto result = fn->getReturnType();
  if (byAddress(pattern->getReturnType())) {
    types.push_back(C.getPointerType(result.getUnqualifiedType()));
    result = C.VoidTy;
  }
  auto type =
      C.getFunctionType(result, types, FunctionProtoType::ExtProtoInfo());
  auto *info = C.getTrivialTypeSourceInfo(type, loc);
  auto *low = FunctionDecl::Create(C, C.getTranslationUnitDecl(), loc, loc,
                                   &C.Idents.get(symbol), type, info, storage);
  SmallVector<ParmVarDecl *> params;
  for (auto T : types)
    params.push_back(ParmVarDecl::Create(C, low, loc, loc, nullptr, T,
                                         C.getTrivialTypeSourceInfo(T, loc),
                                         SC_None, nullptr));
  low->setParams(params);
  name(S, low, symbol);
  return low;
}

void setBody(Sema &S, FunctionDecl *fn, ArrayRef<Stmt *> stmts) {
  auto loc = fn->getLocation();
  fn->setBody(
      CompoundStmt::Create(S.Context, stmts, FPOptionsOverride(), loc, loc));
}

// Returning a void expression would be a pedantic warning in the user's code.
StmtResult finish(Sema &S, Expr *value, SourceLocation loc) {
  return value->getType()->isVoidType() ? StmtResult(value)
                                        : S.BuildReturnStmt(loc, value);
}

// Give fn the meaning of a call to a symbol that another unit defines.
bool import(Sema &S, FunctionDecl *fn, FunctionDecl *pattern,
            StringRef symbol) {
  auto &C = S.Context;
  auto loc = fn->getLocation();
  if (!byAddress(pattern)) {
    name(S, fn, symbol);
    fn->setStorageClass(SC_Extern);
    return true;
  }
  auto &U = unit(S);
  auto *low = lower(S, fn, pattern, symbol, SC_Extern);
  fn->addAttr(AsmLabelAttr::CreateImplicit(C, "celta_call_." +
                                                  std::to_string(++U.next)));
  fn->addAttr(AlwaysInlineAttr::CreateImplicit(C));
  fn->setStorageClass(SC_Static);
  U.imports.insert(fn);
  Sema::SynthesizedFunctionScope scope(S, fn);
  SmallVector<Expr *> args;
  for (auto [actual, generic] :
       llvm::zip(fn->parameters(), pattern->parameters())) {
    auto *arg = reference(S, actual, loc);
    if (byAddress(generic->getType()))
      arg = S.BuildUnaryOp(nullptr, loc, UO_AddrOf, arg).get();
    args.push_back(arg);
  }
  SmallVector<Stmt *> body;
  VarDecl *result = nullptr;
  if (byAddress(pattern->getReturnType())) {
    auto T = fn->getReturnType().getUnqualifiedType();
    result = VarDecl::Create(C, fn, loc, loc, &C.Idents.get("result"), T,
                             C.getTrivialTypeSourceInfo(T, loc), SC_None);
    body.push_back(new (C) DeclStmt(DeclGroupRef(result), loc, loc));
    args.push_back(
        S.BuildUnaryOp(nullptr, loc, UO_AddrOf, reference(S, result, loc))
            .get());
  }
  auto call = S.BuildCallExpr(nullptr, reference(S, low, loc), loc, args, loc);
  if (call.isInvalid())
    return false;
  if (result)
    body.push_back(call.get());
  auto value = result ? reference(S, result, loc) : call.get();
  auto last = finish(S, value, loc);
  if (last.isInvalid())
    return false;
  body.push_back(last.get());
  setBody(S, fn, body);
  S.Consumer.HandleTopLevelDecl(DeclGroupRef(fn));
  return true;
}

// Define a symbol that other units call and that ends in fn.
bool expose(Sema &S, FunctionDecl *fn, FunctionDecl *pattern,
            StringRef symbol) {
  auto loc = fn->getLocation();
  auto *low = lower(S, fn, pattern, symbol, SC_None);
  Sema::SynthesizedFunctionScope scope(S, low);
  SmallVector<Expr *> args;
  for (auto [param, generic] :
       llvm::zip(low->parameters(), pattern->parameters())) {
    auto *arg = reference(S, param, loc);
    if (byAddress(generic->getType()))
      arg = S.BuildUnaryOp(nullptr, loc, UO_Deref, arg).get();
    args.push_back(arg);
  }
  auto call = S.BuildCallExpr(nullptr, reference(S, fn, loc), loc, args, loc);
  if (call.isInvalid())
    return false;
  StmtResult last;
  if (byAddress(pattern->getReturnType())) {
    auto *out = reference(S, low->parameters().back(), loc);
    auto place = S.BuildUnaryOp(nullptr, loc, UO_Deref, out);
    auto stored =
        S.BuildBinOp(nullptr, loc, BO_Assign, place.get(), call.get());
    last = stored.isInvalid() ? StmtError() : StmtResult(stored.get());
  } else {
    last = finish(S, call.get(), loc);
  }
  if (last.isInvalid())
    return false;
  setBody(S, low, last.get());
  S.Consumer.HandleTopLevelDecl(DeclGroupRef(low));
  return true;
}

std::string shapeOf(Sema &S, Generic &G, ArrayRef<QualType> args);

// The operation comes from the implementation of the whole family.
StringRef instanceShape(Sema &S, QualType T, const Interface &I, Id id) {
  auto &U = unit(S);
  T = T.getCanonicalType().getUnqualifiedType();
  auto &shape = U.instanceShapes[{typeKey(T), id}];
  if (!shape.empty())
    return shape;
  auto *required = I.methods.lookup(id);
  auto *method = U.family(T)->methods.lookup(id);
  SmallVector<QualType> args(U.instance(T)->types);
  args.emplace_back(T);
  auto *fn = instantiate(S, method, args, required->getLocation(), id);
  if (!fn)
    return shape;
  if (auto *generic = U.separate.lookup(method))
    return shape =
               Request{generic->name, shapeOf(S, *generic, args), {}}.symbol();
  shape =
      "celta.op." + U.id + "." + typeSymbol(U, T) + "." + id->getName().str();
  expose(S, fn, required, shape);
  return shape;
}

// The symbol through which generated code reaches an operation of T.
StringRef operationShape(Sema &S, QualType T, const Interface &I, Id id) {
  auto &U = unit(S);
  if (!U.operation(T, id))
    return instanceShape(S, T, I, id);
  auto &op = *U.operation(T, id);
  if (!op.shape.empty())
    return op.shape;
  auto *required = I.methods.lookup(id);
  if (op.isPublic() && !byAddress(required))
    return op.shape = operationSymbol(U, T, id);
  op.shape =
      "celta.op." + U.id + "." + typeSymbol(U, T) + "." + id->getName().str();
  auto *fn =
      op.isPublic()
          ? op.prototype(S, T, id)
          : declareInstance(S, op.pattern,
                            T.getCanonicalType().getUnqualifiedType(), {});
  if (fn)
    expose(S, fn, required, op.shape);
  return op.shape;
}

std::string layout(ASTContext &C, QualType T) {
  return std::to_string(C.getTypeSizeInChars(T).getQuantity()) + ":" +
         std::to_string(C.getTypeAlignInChars(T).getQuantity());
}

bool readLayout(ASTContext &C, StringRef shape, QualType &content,
                unsigned &align) {
  auto [size, alignment] = shape.split(':');
  uint64_t bytes;
  if (size.getAsInteger(10, bytes) || alignment.getAsInteger(10, align) ||
      !llvm::isPowerOf2_32(align) || bytes % align)
    return false;
  content = C.getConstantArrayType(C.UnsignedCharTy, llvm::APInt(64, bytes),
                                   nullptr, ArraySizeModifier::Normal, 0);
  return true;
}

std::string shapeOf(Sema &S, Generic &G, ArrayRef<QualType> args) {
  auto &U = unit(S);
  std::string text;
  for (unsigned i = 0, n = args.size() - (G.family != nullptr); i < n; ++i) {
    auto T = args[i];
    text += i ? ";" : "";
    text += T.isConstQualified() ? "c" : "";
    text += T.isVolatileQualified() ? "v" : "";
    text += G.sized[i] ? layout(S.Context, T) : "*";
    for (auto [param, I] : U.functions.at(G.declaration).bounds)
      if (parameterIndex(param) == i)
        for (auto &[id, required] : I->methods)
          text += "," + operationShape(S, T, *I, id).str();
  }
  return text;
}

void bindOperations(Sema &S, QualType T, const Interface &I,
                    llvm::function_ref<std::string(Id)> symbol) {
  auto &U = unit(S);
  for (auto &[id, required] : I.methods) {
    auto *fn = declareInstance(S, required, T.getUnqualifiedType(),
                               required->getLocation());
    Operation op{required, fn, &I};
    op.shape = symbol(id);
    if (fn && !fn->hasAttr<AsmLabelAttr>())
      import(S, fn, required, op.shape);
    U.operations[typeKey(T)].try_emplace(id, std::move(op));
  }
  U.implements[typeKey(T)].insert(&I);
}

RecordDecl *block(Sema &S, SourceLocation loc, IdentifierInfo *id,
                  QualType content, unsigned align) {
  auto &C = S.Context;
  auto *R = RecordDecl::Create(C, TagTypeKind::Struct,
                               C.getTranslationUnitDecl(), loc, loc, id);
  if (content.isNull())
    return R;
  R->startDefinition();
  if (align)
    R->addAttr(AlignedAttr::CreateImplicit(
        C, true,
        IntegerLiteral::Create(C, llvm::APInt(32, align), C.IntTy, loc)));
  // No program can spell this name.
  auto *field = FieldDecl::Create(
      C, R, loc, loc, &C.Idents.get("value of the parameter"), content,
      C.getTrivialTypeSourceInfo(content, loc), nullptr, false, ICIS_NoInit);
  field->setAccess(AS_public);
  R->addDecl(field);
  R->completeDefinition();
  return R;
}

// Family methods take their receiver as the last argument.
bool addReceiver(Sema &S, Generic &G, SmallVectorImpl<QualType> &args,
                 SourceLocation loc) {
  if (!G.family)
    return true;
  auto self =
      familyType(S, *G.family, ArrayRef(args).take_front(G.family->arity), loc);
  if (self.isNull())
    return false;
  args.push_back(self);
  return true;
}

void define(Sema &S, Generic &G, ArrayRef<QualType> args, StringRef symbol) {
  auto *pattern = G.definition;
  auto *fn = declareInstance(S, G.definition, args, pattern->getLocation());
  if (!fn || fn->hasBody())
    return;
  auto &U = unit(S);
  if (auto *r = U.resultTypes.lookup(typeKey(pattern->getReturnType()));
      r && r->parameter) {
    Result spec;
    spec.contract = r->contract;
    spec.concrete = args[*r->parameter];
    U.results[symbol.str()].shape = resultShape(S, spec);
    auto T = resultType(S, *r->contract, symbol.str(), fn->getLocation());
    fn->setType(S.Context.adjustFunctionResultType(fn->getType(), T));
  }
  if (instantiateBody(S, fn, pattern->getLocation(), "celta_body"))
    expose(S, fn, pattern, symbol);
}
} // namespace

// Argument layouts may change between checking and linking, even for the
// same specialization, when another factory supplies one of the arguments.
std::string resultKey(Unit &U, Result &result, ArrayRef<QualType> args) {
  std::string types;
  for (auto &arg : args)
    types += typeSymbol(U, arg) + ";";
  return U.id + "." + Request{result.key, types, {}}.symbol();
}

// The nominal type belongs to the factory, even when two factories implement
// the same contract. Only the linker supplies its representation.
QualType resultType(Sema &S, Interface &I, std::string key,
                    SourceLocation loc) {
  auto &U = unit(S);
  auto &C = S.Context;
  auto &result = U.results[key];
  if (result.contract) {
    if (result.contract != &I)
      error(S, loc, "return interface of %0 does not match its declaration")
          << key;
    return result.type;
  }
  result.contract = &I;
  result.key = key;
  QualType content = C.NullPtrTy;
  unsigned align = 0;
  SmallVector<StringRef> parts;
  if (!result.shape.empty()) {
    StringRef(result.shape).split(parts, ',');
    if (parts.size() != I.methods.size() + 1 ||
        !readLayout(C, parts.front(), content, align)) {
      error(S, loc, "invalid result shape for %0") << key;
      align = 0;
      parts.clear();
    }
  }
  auto *record =
      block(S, loc, &C.Idents.get(ResultPrefix + key), content, align);
  record->setImplicit();
  auto T = C.getCanonicalTagType(record);
  result.type = T;
  U.resultTypes[typeKey(T)] = &result;
  unsigned next = 1;
  bindOperations(S, T, I, [&](Id id) {
    return parts.empty() ? "celta.result." + key + "." + id->getName().str()
                         : parts[next++].str();
  });
  return T;
}

ExprResult resultValue(Sema &S, FunctionDecl *fn, Expr *value,
                       SourceLocation loc) {
  auto &U = unit(S);
  auto T = fn->getReturnType();
  auto &result = *U.resultTypes.lookup(typeKey(T));
  if (!value || isa<InitListExpr>(value)) {
    error(S, loc, "return a concrete value implementing %0")
        << result.contract->name;
    return ExprError();
  }
  if (value->isTypeDependent())
    return value;
  auto actual = value->getType().getUnqualifiedType();
  // An ordinary generic can return its argument without defining a factory.
  if (S.Context.hasSameType(T, actual))
    return value;
  std::pair<QualType, const Interface *> missing;
  if (!isComplete(S, actual) ||
      !implements(S, actual, result.contract, missing)) {
    error(S, loc, "%0 does not implement %1 required by %2")
        << actual << result.contract->name << fn;
    return ExprError();
  }
  if (!result.concrete.isNull() &&
      !S.Context.hasSameType(result.concrete, actual)) {
    error(S, loc, "inconsistent concrete return types for %0: %1 and %2")
        << fn << result.concrete << actual;
    return ExprError();
  }
  if (result.concrete.isNull() && fn->getStorageClass() == SC_Static &&
      !U.specialization(fn).pattern)
    result.key = U.id + "/" + result.key;
  result.concrete = actual;
  auto &C = S.Context;
  if (!result.shape.empty())
    return S.BuildBuiltinBitCastExpr(loc, C.getTrivialTypeSourceInfo(T, loc),
                                     value, value->getEndLoc());
  // Keep the expression for diagnostics and dependency tracking. This body is
  // replaced before optimization, once the representation is available.
  return BinaryOperator::Create(C, value, new (C) ImplicitValueInitExpr(T),
                                BO_Comma, T, VK_PRValue, OK_Ordinary, loc,
                                FPOptionsOverride());
}

void checkResults(Sema &S, FunctionDecl *fn) {
  auto &U = unit(S);
  struct Uses : RecursiveASTVisitor<Uses> {
    Unit &U;
    bool found = false;
    explicit Uses(Unit &U) : U(U) {}
    void use(QualType T) {
      if (auto *result = U.resultTypes.lookup(typeKey(T)))
        result->used = found = true;
    }
    bool VisitExpr(Expr *E) {
      auto T = E->getType();
      if (!T.isNull())
        use(T->isPointerType() ? T->getPointeeType() : T);
      return true;
    }
  } uses(U);
  uses.use(fn->getReturnType());
  uses.TraverseStmt(fn->getBody());
  if (!uses.found)
    return;
  if (!U.separate.contains(U.specialization(fn).pattern))
    U.deferred.insert(fn);
}

std::string resultShape(Sema &S, Result &result) {
  auto T = result.concrete;
  auto &U = unit(S);
  if (auto *next = U.resultTypes.lookup(typeKey(T)))
    return ">" + next->key;
  if (result.parameter)
    return "$" + std::to_string(*result.parameter);
  std::string shape = layout(S.Context, T);
  for (auto &[id, required] : result.contract->methods)
    shape += "," + operationShape(S, T, *result.contract, id).str();
  return shape;
}

// Clang cannot instantiate a local enum in C.
bool checkEnums(Sema &S, FunctionDecl *pattern) {
  struct Enums : RecursiveASTVisitor<Enums> {
    EnumDecl *found = nullptr;
    bool VisitEnumDecl(EnumDecl *D) {
      found = D;
      return false;
    }
  } enums;
  enums.TraverseStmt(pattern->getBody());
  if (enums.found)
    error(S, enums.found->getLocation(),
          "enum inside a generic body, move it to the file");
  return !enums.found;
}

bool isAbstract(Unit &U, QualType T) {
  if (U.abstracts.empty() || T.isNull())
    return false;
  T = T.getCanonicalType();
  if (T->isPointerType() || T->isArrayType())
    return isAbstract(U, T->isPointerType()
                             ? T->getPointeeType()
                             : QualType(T->getArrayElementTypeNoTypeQual(), 0));
  auto *record = T->getAsRecordDecl();
  if (!record || U.abstracts.contains(record))
    return record;
  auto *instance = U.instance(T);
  return instance && llvm::any_of(instance->types, [&](auto &arg) {
           return isAbstract(U, arg);
         });
}

bool isComplete(Sema &S, QualType T) {
  return T->isObjectType() && !T->isIncompleteType() &&
         !T->isVariablyModifiedType();
}

bool implements(Sema &S, QualType T, const Interface *I,
                std::pair<QualType, const Interface *> &missing) {
  auto &U = unit(S);
  auto own = U.implements.find(typeKey(T));
  if (I == &U.sized ? isComplete(S, T)
                    : own != U.implements.end() && own->second.contains(I))
    return true;
  missing = {T, I};
  auto *family = U.family(T);
  auto *conformance = family ? family->conformance(I) : nullptr;
  if (!conformance)
    return false;
  auto args = U.instance(T)->types;
  return llvm::all_of(conformance->bounds, [&](auto &bound) {
    return implements(S, args[parameterIndex(bound.first)], bound.second,
                      missing);
  });
}

FunctionDecl *prototype(Sema &S, FunctionDecl *required, TypedefDecl *self,
                        SourceLocation loc) {
  auto &C = S.Context;
  auto T = self->getUnderlyingType();
  auto type = operationType(S, required, T, loc);
  if (type.isNull())
    return nullptr;
  auto *info = C.getTrivialTypeSourceInfo(type, loc);
  auto *fn = FunctionDecl::Create(C, required->getDeclContext(), loc, loc,
                                  required->getDeclName(), type, info, SC_None);
  auto written = info->getTypeLoc().castAs<FunctionProtoTypeLoc>();
  SmallVector<ParmVarDecl *> params;
  for (auto [i, T] :
       llvm::enumerate(type->castAs<FunctionProtoType>()->param_types())) {
    params.push_back(ParmVarDecl::Create(
        C, fn, loc, loc, required->getParamDecl(i)->getIdentifier(), T,
        C.getTrivialTypeSourceInfo(T, loc), SC_None, nullptr));
    params.back()->setScopeInfo(0, i);
    written.setParam(i, params.back());
  }
  fn->setParams(params);
  for (auto *attr : required->attrs())
    fn->addAttr(attr->clone(C));
  return fn;
}

QualType overlap(Unit &U, Family &F, const Interface *I) {
  for (auto &[type, interfaces] : U.implements)
    if (interfaces.contains(I) && U.family(QualType(type, 0)) == &F)
      return QualType(type, 0);
  return {};
}

bool taken(Unit &U, Family &F, Id name) {
  return F.methods.contains(name) ||
         !F.record->lookup(DeclarationName(name)).empty() ||
         llvm::any_of(U.operations, [&](auto &entry) {
           return entry.second.contains(name) &&
                  U.family(QualType(entry.first, 0)) == &F;
         });
}

bool checkRules(Sema &S, FunctionDecl *spec) {
  auto *pattern = unit(S).specialization(spec).pattern;
  if (auto *definition = pattern->getDefinition())
    pattern = definition;
  if (!unit(S).ruled.insert(pattern).second)
    return true;
  Rules rules(S);
  rules.signature(pattern);
  rules.TraverseStmt(pattern->getBody());
  return rules.ok;
}

void checkValues(Sema &S, FunctionDecl *spec) {
  Values(S, unit(S)).TraverseStmt(spec->getBody());
}

bool checkFields(Sema &S, Family &F) {
  Rules rules(S);
  for (auto *field : F.record->fields())
    if (auto *info = field->getTypeSourceInfo())
      rules.TraverseTypeLoc(info->getTypeLoc());
  return rules.ok;
}

Generic *declareGeneric(Sema &S, FunctionDecl *fn, Id id, Family *family,
                        QualType Self) {
  auto &U = unit(S);
  if (fn->isVariadic() || fn->getStorageClass() == SC_Static) {
    error(S, fn->getLocation(),
          "a generic prototype is public and takes a fixed argument list");
    return nullptr;
  }
  Rules rules(S);
  rules.signature(fn);
  if (!rules.ok)
    return nullptr;
  std::string symbol = family ? spaceSymbol(family->space->context) +
                                    family->alias->getName().str() + "."
                              : spaceSymbol(U.current->context);
  if (!Self.isNull())
    symbol = operationSymbol(U, Self, id);
  else
    symbol += id->getName();
  auto &generic = U.generics[symbol];
  generic.name = symbol;
  generic.declaration = fn;
  generic.family = family;
  generic.sized.resize(U.functions.at(fn).parameters.size());
  if (family)
    std::fill_n(generic.sized.begin(), family->arity, true);
  for (auto *param : fn->parameters())
    markSized(U, param->getType(), true, generic.sized);
  markSized(U, fn->getReturnType(), true, generic.sized);
  for (auto [param, I] : U.functions.at(fn).bounds)
    if (I == &U.sized)
      generic.sized[parameterIndex(param)] = true;
  U.separate[fn] = &generic;
  return &generic;
}

bool defineGeneric(Sema &S, Generic &G, FunctionDecl *found, bool body) {
  auto &U = unit(S);
  auto *expected = G.declaration;
  auto same = [](const Bounds &a, const Bounds &b) {
    return llvm::equal(a, b, [](auto &x, auto &y) {
      return parameterIndex(x.first) == parameterIndex(y.first) &&
             x.second == y.second;
    });
  };
  bool repeated = body && G.definition;
  if (repeated)
    error(S, found->getLocation(), "second body for %0") << G.name;
  else if (!S.Context.hasSameType(expected->getType(), found->getType()) ||
           U.functions.at(found).parameters.size() != G.sized.size())
    error(S, found->getLocation(),
          "%0 does not match its declaration: expected %1, got %2")
        << G.name << expected->getType() << found->getType();
  else if (!same(U.functions.at(G.declaration).bounds,
                 U.functions.at(found).bounds))
    error(S, found->getLocation(),
          "%0 does not repeat the interfaces of its declaration")
        << G.name;
  else {
    U.separate[found] = &G;
    if (body) {
      G.definition = found;
      U.definitions.push_back({expected->getLocation(), found->getLocation()});
    }
    return true;
  }
  S.Diag((repeated ? G.definition : expected)->getLocation(),
         S.getDiagnostics().getCustomDiagID(DiagnosticsEngine::Note,
                                            "declared here"));
  return false;
}

void checkGeneric(Sema &S, Generic &G) {
  auto &U = unit(S);
  auto loc = G.definition->getLocation();
  SmallVector<QualType> args;
  auto params = ArrayRef(U.functions.at(G.definition).parameters);
  for (auto [i, param] :
       llvm::enumerate(params.drop_back(G.family != nullptr))) {
    // Its only valid initial value is all zeros, as for any type.
    auto *R = block(S, param->getLocation(), param->getIdentifier(),
                    G.sized[i] ? S.Context.NullPtrTy : QualType(), 0);
    U.abstracts.insert(R);
    QualType T = S.Context.getCanonicalTagType(R);
    for (auto [bound, I] : U.functions.at(G.declaration).bounds)
      if (parameterIndex(bound) == i && I != &U.sized)
        bindOperations(S, T, *I,
                       [&](Id id) { return operationSymbol(U, T, id); });
    args.emplace_back(T);
  }
  if (!addReceiver(S, G, args, loc))
    return;
  auto *fn = declareInstance(S, G.definition, args, loc);
  if (fn)
    G.checked = instantiateBody(S, fn, loc, "celta_check");
  if (auto *r = U.resultTypes.lookup(typeKey(G.definition->getReturnType()));
      r && G.checked && isAbstract(U, r->concrete)) {
    for (auto [i, arg] : llvm::enumerate(args))
      if (S.Context.hasSameType(arg, r->concrete))
        r->parameter = i;
    // shortcut: dependent aggregates need a second inference pass at link time.
    if (!r->parameter)
      error(S, loc,
            "a separate factory must return a fixed type or one of its type "
            "parameters");
  }
}

FunctionDecl *request(Sema &S, Generic &G, ArrayRef<QualType> args,
                      SourceLocation loc) {
  auto &U = unit(S);
  for (auto [i, param] :
       llvm::enumerate(U.functions.at(G.declaration).parameters)) {
    auto T = args[i];
    if (!G.sized[i])
      continue;
    if (!isComplete(S, T) || T->isAtomicType()) {
      error(S, loc, "%0 needs a complete type for %1, got %2")
          << G.name << param->getName() << T;
      return nullptr;
    }
  }
  auto *fn = declareInstance(S, G.declaration, args, loc);
  if (!fn || fn->hasAttr<AsmLabelAttr>())
    return fn;
  auto shapes = shapeOf(S, G, args);
  auto symbol = Request{G.name, shapes, {}}.symbol();
  U.requests[symbol] = G.name + " " + shapes;
  auto *pattern = G.declaration;
  if (auto *r = U.resultTypes.lookup(typeKey(pattern->getReturnType()))) {
    auto key = resultKey(U, *r, args);
    auto T = resultType(S, *r->contract, key, loc);
    fn->setType(S.Context.adjustFunctionResultType(fn->getType(), T));
    std::vector<std::string> inputs(args.size(), "*");
    for (auto [param, I] : U.functions.at(G.declaration).bounds) {
      auto i = parameterIndex(param);
      if (I != r->contract || !G.sized[i])
        continue;
      Result input;
      input.contract = I;
      input.concrete = args[i].getUnqualifiedType();
      inputs[i] = resultShape(S, input);
    }
    U.results[key].source = "?" + G.name + " " + llvm::join(inputs, ";");
  }
  if (!import(S, fn, pattern, symbol))
    return nullptr;
  // Another body of this module can be inlined, a deep chain waits its turn.
  if (U.generating && G.definition && U.depth < 2 &&
      llvm::none_of(args, [&](auto &arg) { return isAbstract(U, arg); }))
    U.pending.push_back({&G, SmallVector<QualType>(args), symbol, U.depth + 1});
  return fn;
}

// Rebuild the types of a request from their shapes and define its symbol.
bool generate(Sema &S, StringRef name, StringRef shapes) {
  auto &U = unit(S);
  auto &C = S.Context;
  auto it = U.generics.find(name.str());
  if (it == U.generics.end() || !it->second.definition)
    return false;
  auto &G = it->second;
  auto params = ArrayRef(U.functions.at(G.definition).parameters);
  SmallVector<StringRef> texts;
  shapes.split(texts, ';');
  if (texts.size() != params.size() - (G.family != nullptr))
    return false;
  SmallVector<QualType> args;
  for (auto [i, text] : llvm::enumerate(texts)) {
    SmallVector<StringRef> parts;
    text.split(parts, ',');
    auto shape = parts.front();
    bool isConst = shape.consume_front("c");
    bool isVolatile = shape.consume_front("v");
    unsigned align = 0;
    QualType content;
    if (shape != "*" && !readLayout(C, shape, content, align))
      return false;
    QualType T = C.getCanonicalTagType(block(S, params[i]->getLocation(),
                                             params[i]->getIdentifier(),
                                             content, align));
    unsigned next = 1;
    for (auto [bound, I] : U.functions.at(G.declaration).bounds)
      if (parameterIndex(bound) == i && I != &U.sized) {
        if (next + I->methods.size() > parts.size())
          return false;
        bindOperations(S, T, *I, [&](Id) { return parts[next++].str(); });
      }
    if (isConst)
      T.addConst();
    if (isVolatile)
      T.addVolatile();
    args.emplace_back(T);
  }
  if (!addReceiver(S, G, args, G.definition->getLocation()))
    return false;
  U.depth = 0;
  if (!request(S, G, args, G.definition->getLocation()))
    return false;
  while (!U.pending.empty()) {
    auto item = std::move(U.pending.back());
    U.pending.pop_back();
    // Two requests can reach the same symbol through types of their own.
    if (!U.generated.insert(item.symbol).second)
      continue;
    U.depth = item.depth;
    define(S, *item.generic, item.args, item.symbol);
  }
  return !S.getDiagnostics().hasErrorOccurred();
}
} // namespace celta
