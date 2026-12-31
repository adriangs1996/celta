#include "clang/AST/Expr.h"
#include "clang/Sema/Celta.h"

namespace celta {
namespace {
template <unsigned N>
ExprResult reject(Sema &S, SourceLocation loc, const char (&text)[N], Id id) {
  S.Diag(loc, S.getDiagnostics().getCustomDiagID(DiagnosticsEngine::Error, text))
      << id->getName();
  return ExprError();
}

QualType receiverType(Expr *base, bool arrow) {
  auto T = base->getType();
  if (!T->isPointerType())
    return arrow ? QualType() : T;
  return T->getPointeeType();
}

RecordDecl *callRecord(FunctionDecl *fn) {
  if (fn->getNumParams() < 2)
    return nullptr;
  auto T = fn->parameters().back()->getType();
  auto *record =
      T->isPointerType() ? T->getPointeeType()->getAsRecordDecl() : nullptr;
  return record ? record->getDefinition() : nullptr;
}

Space *standard(Sema &S) {
  return unit(S).global.child(&S.Context.Idents.get("std"));
}

FunctionDecl *dispatcher(Sema &S, Id id) {
  auto *std = standard(S);
  auto *fn = std ? dyn_cast_or_null<FunctionDecl>(std->member(id)) : nullptr;
  if (!fn || !unit(S).functions.count(fn))
    return nullptr;
  auto *call = dyn_cast_or_null<TypedefNameDecl>(
      std->member(&S.Context.Idents.get("Call")));
  auto *record = call ? call->getUnderlyingType()->getAsRecordDecl() : nullptr;
  return record && record == callRecord(fn) ? fn : nullptr;
}

bool ownMember(Sema &S, QualType T, Id id) {
  auto &U = unit(S);
  auto *record = T->getAsRecordDecl();
  if (record)
    record = record->getDefinition();
  if (record && !record->lookup(DeclarationName(id)).empty())
    return true;
  auto *family = U.family(T);
  return U.operation(T, id) || (family && family->methods.contains(id));
}

Expr *reference(Sema &S, ValueDecl *D, SourceLocation loc) {
  return S.BuildDeclRefExpr(D, D->getType(), VK_LValue, loc);
}

Expr *size(ASTContext &C, CharUnits value, SourceLocation loc) {
  auto T = C.getSizeType();
  return IntegerLiteral::Create(
      C, llvm::APInt(C.getTypeSize(T), value.getQuantity()), T, loc);
}

Expr *literal(Sema &S, QualType T, MultiExprArg values, SourceLocation loc) {
  auto list = S.BuildInitList(loc, values, loc, true);
  auto *info = S.Context.getTrivialTypeSourceInfo(T);
  auto made = list.isInvalid()
                  ? ExprError()
                  : S.BuildCompoundLiteralExpr(loc, info, loc, list.get());
  return made.isInvalid() ? nullptr : made.get();
}

// void run(const void* args, void* result) { *(R*)result = fn(args->...); }
FunctionDecl *thunk(Sema &S, CallExpr *call, RecordDecl *record,
                    FunctionDecl *direct, SourceLocation loc) {
  auto &C = S.Context;
  auto &U = unit(S);
  QualType types[] = {C.getPointerType(C.VoidTy.withConst()),
                      C.getPointerType(C.VoidTy)};
  auto type =
      C.getFunctionType(C.VoidTy, types, FunctionProtoType::ExtProtoInfo());
  auto name = "celta_run_." + std::to_string(++U.next);
  auto *fn = FunctionDecl::Create(
      C, C.getTranslationUnitDecl(), loc, loc, &C.Idents.get(name), type,
      C.getTrivialTypeSourceInfo(type, loc), SC_Static);
  SmallVector<ParmVarDecl *> params;
  for (auto T : types)
    params.push_back(ParmVarDecl::Create(C, fn, loc, loc, nullptr, T,
                                         C.getTrivialTypeSourceInfo(T, loc),
                                         SC_None, nullptr));
  fn->setParams(params);
  fn->addAttr(AsmLabelAttr::CreateImplicit(C, name));
  U.thunks.insert(fn);
  Sema::SynthesizedFunctionScope scope(S, fn);
  auto pointer = [&](ParmVarDecl *param, QualType T) {
    auto *value = S.DefaultLvalueConversion(reference(S, param, loc)).get();
    return S.ImpCastExprToType(value, C.getPointerType(T), CK_BitCast).get();
  };
  SmallVector<Expr *> values;
  for (auto *field : record->fields()) {
    auto *place = MemberExpr::CreateImplicit(
        C, pointer(params[0], C.getCanonicalTagType(record)), true, field,
        field->getType(), VK_LValue, OK_Ordinary);
    values.push_back(S.DefaultLvalueConversion(place).get());
  }
  Expr *callee = nullptr;
  if (direct)
    callee = S.DefaultFunctionArrayConversion(reference(S, direct, loc)).get();
  else
    callee = std::exchange(values.front(), nullptr);
  // The arguments are already converted, checking them again would repeat warnings.
  auto *again = CallExpr::Create(
      C, callee, ArrayRef(values).drop_front(direct ? 0 : 1), call->getType(),
      VK_PRValue, loc, FPOptionsOverride());
  auto *out = pointer(params[1], call->getType().getUnqualifiedType());
  auto place = S.BuildUnaryOp(nullptr, loc, UO_Deref, out);
  auto stored = S.BuildBinOp(nullptr, loc, BO_Assign, place.get(), again);
  if (stored.isInvalid())
    return nullptr;
  fn->setBody(CompoundStmt::Create(C, {stored.get()}, FPOptionsOverride(), loc,
                                   loc));
  S.Consumer.HandleTopLevelDecl(DeclGroupRef(fn));
  return fn;
}

// The callee, with the receiver of a method as its first argument.
ExprResult resolve(Sema &S, Expr *fn, SmallVectorImpl<Expr *> &args,
                   SourceLocation loc) {
  if (auto *M = dyn_cast<CeltaMemberExpr>(fn->IgnoreParens())) {
    Expr *receiver = nullptr;
    auto *base = M->getBase();
    auto bound = bindMethod(S, nullptr, base, M->isArrow(), M->getOperatorLoc(),
                            M->getMember().getAsIdentifierInfo(),
                            M->getMemberLoc(), receiver);
    if (bound.isInvalid())
      return ExprError();
    if (bound.isUsable()) {
      args.insert(args.begin(), receiver);
      fn = bound.get();
    } else {
      CXXScopeSpec none;
      bound = S.BuildMemberReferenceExpr(
          base, base->getType(), M->getOperatorLoc(), M->isArrow(), none, {},
          nullptr, M->getMemberNameInfo(), nullptr, nullptr);
      if (bound.isInvalid())
        return ExprError();
      fn = bound.get();
    }
  }
  if (!genericCallee(S, fn))
    return fn;
  auto *spec = deduce(S, fn, args, fn->getExprLoc());
  if (!spec)
    return ExprError();
  return reference(S, spec, fn->getExprLoc());
}
} // namespace

ExprResult byteLiteral(Sema &S, StringLiteral *text) {
  auto &C = S.Context;
  auto loc = text->getBeginLoc();
  auto *space = standard(S);
  auto *alias = space ? dyn_cast_or_null<TypedefNameDecl>(
                            space->member(&C.Idents.get("Bytes")))
                      : nullptr;
  auto T = alias ? C.getTypeDeclType(alias) : QualType();
  auto *span = alias ? unit(S).family(T) : nullptr;
  auto *record = span ? T->getAsRecordDecl()->getDefinition() : nullptr;
  auto data = C.getPointerType(C.UnsignedCharTy.withConst());
  if (!record || span->space != space ||
      span->alias->getIdentifier() != &C.Idents.get("Span") ||
      std::distance(record->field_begin(), record->field_end()) != 2 ||
      !C.hasSameType(record->field_begin()->getType(), data) ||
      !C.hasSameType(std::next(record->field_begin())->getType(),
                     C.getSizeType())) {
    S.Diag(loc, S.getDiagnostics().getCustomDiagID(
                    DiagnosticsEngine::Error,
                    "byte literal requires std::Bytes from <std/span.h>"));
    return ExprError();
  }
  // Generic instantiation rebuilds implicit casts from the array element type.
  text->setType(
      C.getStringLiteralArrayType(data->getPointeeType(), text->getLength()));
  Expr *fields[] = {
      text, size(C, CharUnits::fromQuantity(text->getByteLength()), loc)};
  auto *view = literal(S, T, fields, loc);
  return view ? ExprResult(view) : ExprError();
}

// io.async(fn, args...) is checked as fn(args...). The converted arguments then
// travel in a std::Call to a generic of std, which decides where it runs.
unsigned dispatches(Sema &S, Expr *base, bool arrow, Id id) {
  auto *G = dispatcher(S, id);
  if (!G)
    return 0;
  unsigned position = G->getNumParams() - 1;
  auto &U = unit(S);
  auto *io = &standard(S)->contracts[&S.Context.Idents.get("Io")];
  auto T = receiverType(base, arrow);
  if (T.isNull())
    return 0;
  if (auto *param = parameter(T)) {
    bool bounded = U.active && llvm::any_of(*U.active, [&](auto &bound) {
                     return bound.first == param->getDecl() && bound.second == io;
                   });
    return bounded ? position : 0;
  }
  if (base->isTypeDependent())
    return position;
  std::pair<QualType, const Interface *> missing;
  return implements(S, T.getCanonicalType().getUnqualifiedType(), io, missing) &&
                 !ownMember(S, T, id)
             ? position
             : 0;
}

Expr *unboundMethod(Sema &S, Expr *base, bool arrow, SourceLocation opLoc,
                    Id id, SourceLocation name) {
  return new (S.Context)
      CeltaMemberExpr(S.Context, base, base->getType(), arrow, opLoc, id, name);
}

bool hasMethod(Sema &S, Expr *base, bool arrow, Id id) {
  if (base->isTypeDependent())
    return false;
  auto &U = unit(S);
  auto method = [&](QualType T) {
    auto *family = T.isNull() ? nullptr : U.family(T);
    return !T.isNull() &&
           (U.operation(T, id) || (family && family->methods.contains(id)));
  };
  return method(receiverType(base, arrow)) || method(base->getType());
}

ExprResult dispatch(Sema &S, Expr *base, bool arrow, SourceLocation opLoc,
                    Id id, SourceLocation name, ArrayRef<Expr *> written,
                    SourceLocation end) {
  auto &C = S.Context;
  auto &U = unit(S);
  auto *G = dispatcher(S, id);
  auto *pattern = G;
  unsigned before = pattern->getNumParams() - 2;
  if (written.size() <= before)
    return reject(S, name, "%0 needs a function to call", id);
  SmallVector<Expr *> args(written.drop_front(before + 1));
  auto fn = resolve(S, written[before], args, name);
  if (fn.isInvalid())
    return ExprError();
  auto checked = S.BuildCallExpr(nullptr, fn.get(), name, args, end);
  // A call recovered from an error has no type to measure.
  if (checked.isInvalid() || checked.get()->containsErrors())
    return ExprError();
  auto *call = dyn_cast<CallExpr>(checked.get()->IgnoreParens());
  auto loc = written[before]->getExprLoc();
  // Some builtins have no function behind them.
  if (!call || S.Context.BuiltinInfo.hasCustomTypechecking(
                   call->getBuiltinCallee()))
    return reject(S, loc, "%0 cannot call this function later", id);
  auto R = call->getType();
  if (R->isVoidType())
    return reject(S, loc,
                  "%0 needs a function that returns a value, such as std::Status",
                  id);
  R = R.getUnqualifiedType();

  auto *direct = call->getDirectCallee();
  SmallVector<Expr *> values;
  if (!direct)
    values.push_back(call->getCallee());
  llvm::append_range(values, call->arguments());
  auto *record = RecordDecl::Create(C, TagTypeKind::Struct,
                                    C.getTranslationUnitDecl(), name, name,
                                    nullptr);
  record->setImplicit();
  record->startDefinition();
  for (auto *&value : values) {
    if (value->isGLValue())
      value = S.DefaultLvalueConversion(value).get();
    auto T = value->getType().getUnqualifiedType();
    if (T->isVariablyModifiedType())
      return reject(S, value->getExprLoc(),
                    "%0 cannot keep an argument whose size is not constant", id);
    auto *field =
        FieldDecl::Create(C, record, name, name, nullptr, T,
                          C.getTrivialTypeSourceInfo(T, name), nullptr, false,
                          ICIS_NoInit);
    field->setAccess(AS_public);
    record->addDecl(field);
  }
  record->completeDefinition();
  auto *run = thunk(S, call, record, direct, loc);
  QualType stored = C.getCanonicalTagType(record);
  auto *kept = run ? literal(S, stored, values, name) : nullptr;
  if (!kept)
    return ExprError();

  // The fields of std::Call, in order.
  auto *layout = callRecord(pattern);
  auto *bytes = std::next(layout->field_begin())->getType()->getAsRecordDecl();
  auto data = bytes->field_begin()->getType();
  auto *address = S.BuildUnaryOp(nullptr, name, UO_AddrOf, kept).get();
  Expr *view[] = {S.ImpCastExprToType(address, data, CK_BitCast).get(),
                  size(C, C.getTypeSizeInChars(stored), name)};
  auto align = std::max(C.getTypeAlignInChars(stored), C.getTypeAlignInChars(R));
  Expr *fields[] = {reference(S, run, name),
                    S.BuildInitList(name, view, name, true).get(),
                    size(C, C.getTypeSizeInChars(R), name),
                    size(C, align, name)};
  auto *packed = literal(S, C.getCanonicalTagType(layout), fields, name);
  if (!packed)
    return ExprError();

  auto T = receiverType(base, arrow);
  QualType types[] = {R.getCanonicalType(),
                      T.getCanonicalType().getUnqualifiedType()};
  auto *spec = instantiate(S, G, types, name, id);
  if (!spec)
    return ExprError();
  if (U.references)
    U.references->push_back({name, pattern->getLocation(),
                             id->getName().str() + " : " +
                                 spec->getType().getAsString(),
                             Reference::Method, pattern});
  ExprResult self = base;
  if (!base->getType()->isPointerType())
    self = S.BuildUnaryOp(nullptr, opLoc, UO_AddrOf, base);
  if (self.isInvalid())
    return ExprError();
  SmallVector<Expr *> passed{self.get()};
  llvm::append_range(passed, written.take_front(before));
  passed.push_back(S.BuildUnaryOp(nullptr, name, UO_AddrOf, packed).get());
  return S.BuildCallExpr(nullptr, reference(S, spec, name), name, passed, end);
}
} // namespace celta
