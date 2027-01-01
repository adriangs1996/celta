#include "CeltaSubstitution.h"
#include "clang/AST/Expr.h"
#include "clang/Sema/Celta.h"
#include "clang/Sema/EnterExpressionEvaluationContext.h"
#include "clang/Sema/Lookup.h"

namespace celta {
static bool checkBounds(Sema &S, const Bounds &bounds, ArrayRef<QualType> args,
                        SourceLocation loc, StringRef name) {
  auto &U = unit(S);
  for (auto [param, I] : bounds) {
    unsigned position = parameterIndex(param);
    auto T = args[position];
    if (I == &U.sized) {
      if (isComplete(S, T))
        continue;
      S.Diag(loc, S.getDiagnostics().getCustomDiagID(
                      DiagnosticsEngine::Error,
                      "%0 needs a complete type for %1, got %2"))
          << name << param->getName() << T;
      return false;
    }
    std::pair<QualType, const Interface *> missing;
    if (!implements(S, T, I, missing)) {
      auto &d = S.getDiagnostics();
      S.Diag(loc, d.getCustomDiagID(
                      DiagnosticsEngine::Error,
                      "%0 does not implement %1 required by %2 (parameter %3)"))
          << T << I->name << name << param->getName();
      if (!S.Context.hasSameType(missing.first, T))
        S.Diag(loc, d.getCustomDiagID(DiagnosticsEngine::Note,
                                      "because %0 does not implement %1"))
            << missing.first << missing.second->name;
      return false;
    }
  }
  return true;
}

TypedefDecl *makeParameter(Sema &S, IdentifierInfo *id, SourceLocation loc,
                           unsigned index) {
  auto &C = S.Context;
  auto *decl =
      TypedefDecl::Create(C, C.getTranslationUnitDecl(), loc, loc, id, nullptr);
  decl->setTypeSourceInfo(
      C.getTrivialTypeSourceInfo(C.getCeltaType(decl, index), loc));
  return decl;
}

namespace {
class Substitution : public CeltaSubstitution<Substitution> {
  using Base = CeltaSubstitution<Substitution>;
  ArrayRef<QualType> types;
  SourceLocation loc;
  DeclarationName entity;

  VarDecl *variable(VarDecl *old) {
    auto &S = SemaRef;
    auto *var = createVariable(old, S.CurContext);
    if (!var)
      return nullptr;
    LookupResult previous(S, var->getDeclName(), var->getLocation(),
                          Sema::LookupOrdinaryName,
                          S.forRedeclarationInCurContext());
    S.CheckVariableDeclaration(var, previous);
    S.CurContext->addDecl(var);
    bind(old, var);
    S.Context.setStaticLocalNumber(var, S.Context.getStaticLocalNumber(old));
    EnterExpressionEvaluationContext eval(
        S, Sema::ExpressionEvaluationContext::PotentiallyEvaluated, var,
        Sema::ExpressionEvaluationContextRecord::EK_VariableInit);
    S.currentEvaluationContext().DeclForInitializer = var;
    if (auto *init = old->getInit()) {
      auto value = TransformInitializer(init, old->isDirectInit());
      if (value.isInvalid())
        var->setInvalidDecl();
      else
        S.AddInitializerToDecl(var, value.get(), old->isDirectInit());
    } else {
      S.ActOnUninitializedDecl(var);
    }
    if (!var->isInvalidDecl() && old->getType()->isDependentType())
      S.DiagnoseUnusedDecl(var);
    return var;
  }

public:
  Substitution(Sema &S, ArrayRef<QualType> types, SourceLocation loc,
               DeclarationName name)
      : Base(S), types(types), loc(loc), entity(name) {}

  SourceLocation getBaseLocation() { return loc; }
  DeclarationName getBaseEntity() { return entity; }
  void setBase(SourceLocation where, DeclarationName name) {
    loc = where;
    entity = name;
  }

  // A prototype needs fresh parameters even if its types are already concrete.
  bool AlreadyTransformed(QualType T) {
    if (T.isNull())
      return true;
    if (T->isInstantiationDependentType() || T->isVariablyModifiedType() ||
        T->isFunctionProtoType() || isa<TypedefType>(T))
      return false;
    SemaRef.MarkDeclarationsReferencedInType(loc, T);
    return true;
  }

  QualType TransformCeltaType(TypeLocBuilder &TLB, CeltaTypeLoc TL) {
    auto *open = TL.getTypePtr();
    auto where = TL.getNameLoc();
    QualType type;
    if (open->isParameter()) {
      assert(open->getIndex() < types.size());
      type = types[open->getIndex()];
    } else {
      auto *family = unit(SemaRef).family(TL.getType());
      assert(family && "unregistered Celta family");
      SmallVector<QualType> args;
      for (auto arg : open->getArguments()) {
        auto actual = TransformType(arg);
        if (actual.isNull())
          return {};
        args.push_back(actual);
      }
      type = familyType(SemaRef, *family, args, where);
    }
    if (!type.isNull())
      TLB.pushTrivial(SemaRef.Context, type, where);
    return type;
  }

  FunctionDecl *function(FunctionDecl *pattern, DeclContext *owner) {
    auto *info = TransformType(pattern->getTypeSourceInfo());
    if (!info)
      return nullptr;
    auto proto = info->getTypeLoc().getAsAdjusted<FunctionProtoTypeLoc>();
    SmallVector<ParmVarDecl *> params;
    for (auto [i, old] : llvm::enumerate(pattern->parameters())) {
      auto *param = proto ? proto.getParam(i) : nullptr;
      if (!param)
        param = TransformFunctionTypeParam(old, 0, std::nullopt, false);
      if (!param)
        return nullptr;
      params.push_back(param);
    }
    auto &C = SemaRef.Context;
    auto *fn =
        FunctionDecl::Create(C, owner, pattern->getInnerLocStart(),
                             pattern->getLocation(), pattern->getDeclName(),
                             info->getType(), info, pattern->getStorageClass());
    for (auto *param : params)
      param->setOwningFunction(fn);
    fn->setParams(params);
    fn->setRangeEnd(pattern->getEndLoc());
    transformAttrs(pattern, fn);
    return fn;
  }

  ParmVarDecl *TransformFunctionTypeParam(ParmVarDecl *old, int, UnsignedOrNone,
                                          bool) {
    if (auto *known = lookup(old))
      return cast<ParmVarDecl>(known);
    auto *info = TransformType(old->getTypeSourceInfo());
    if (!info)
      return nullptr;
    if (info->getType()->isVoidType()) {
      SemaRef.Diag(old->getLocation(), diag::err_param_with_void_type);
      return nullptr;
    }
    auto *param = SemaRef.CheckParameter(
        SemaRef.CurContext, old->getInnerLocStart(), old->getLocation(),
        old->getIdentifier(), info->getType(), info, old->getStorageClass());
    if (!param)
      return nullptr;
    param->setScopeInfo(old->getFunctionScopeDepth(),
                        old->getFunctionScopeIndex());
    bind(old, param);
    transformAttrs(old, param);
    return param;
  }

  Decl *TransformDecl(SourceLocation where, Decl *old) {
    if (!old)
      return nullptr;
    if (auto *known = lookup(old))
      return known;
    if (auto *label = dyn_cast<LabelDecl>(old)) {
      // A forward goto can be the first reference to this label.
      auto *decl =
          LabelDecl::Create(SemaRef.Context, SemaRef.CurContext,
                            label->getLocation(), label->getIdentifier());
      transformAttrs(old, decl);
      SemaRef.CurContext->addDecl(decl);
      bind(old, decl);
      return decl;
    }
    return old;
  }

  Decl *TransformDefinition(SourceLocation where, Decl *old) {
    if (auto *var = dyn_cast<VarDecl>(old); var && !var->isLocalExternDecl())
      return variable(var);
    if (auto *check = dyn_cast<StaticAssertDecl>(old)) {
      EnterExpressionEvaluationContext eval(
          SemaRef, Sema::ExpressionEvaluationContext::ConstantEvaluated);
      auto expr = TransformExpr(check->getAssertExpr());
      auto message = TransformExpr(check->getMessage());
      if (expr.isInvalid() || message.isInvalid())
        return nullptr;
      return SemaRef.BuildStaticAssertDeclaration(
          where, expr.get(), message.get(), check->getRParenLoc(),
          check->isFailed());
    }
    if (auto *alias = dyn_cast<TypedefDecl>(old)) {
      auto *info = TransformType(alias->getTypeSourceInfo());
      if (!info)
        return nullptr;
      auto *decl = TypedefDecl::Create(SemaRef.Context, SemaRef.CurContext,
                                       alias->getBeginLoc(), where,
                                       alias->getIdentifier(), info);
      if (auto *prev = alias->getPreviousDecl()) {
        auto *prior = cast<TypedefNameDecl>(TransformDecl(where, prev));
        SemaRef.isIncompatibleTypedef(prior, decl);
        decl->setPreviousDecl(prior);
      }
      transformAttrs(old, decl);
      SemaRef.CurContext->addDecl(decl);
      bind(old, decl);
      return decl;
    }
    if (old->isLocalExternDecl())
      return external(cast<NamedDecl>(old));
    return TransformDecl(where, old);
  }

  ExprResult TransformCallExpr(CallExpr *E) {
    auto *M = dyn_cast<CeltaMemberExpr>(E->getCallee()->IgnoreParenImpCasts());
    if (!M && !genericCallee(SemaRef, E->getCallee()))
      return Base::TransformCallExpr(E);
    auto Call = [&](ExprResult Fn, Expr *Receiver) -> ExprResult {
      SmallVector<Expr *, 8> Args;
      if (TransformExprs(E->getArgs(), E->getNumArgs(), true, Args))
        return ExprError();
      if (Receiver)
        Args.insert(Args.begin(), Receiver);
      auto loc = M ? M->getMemberLoc() : E->getCallee()->getExprLoc();
      if (genericCallee(SemaRef, Fn.get())) {
        auto *spec = deduce(SemaRef, Fn.get(), Args, loc);
        if (!spec)
          return ExprError();
        Fn = SemaRef.BuildDeclRefExpr(spec, spec->getType(), VK_LValue, loc);
      }
      return RebuildCallExpr(Fn.get(), loc, Args, E->getRParenLoc());
    };
    if (!M)
      return Call(E->getCallee(), nullptr);
    if (M->isImplicitAccess()) {
      auto Fn = TransformExpr(M);
      return Fn.isInvalid() ? ExprError() : Call(Fn, nullptr);
    }
    ExprResult base = TransformExpr(M->getBase());
    if (base.isInvalid())
      return ExprError();
    auto *Id = M->getMember().getAsIdentifierInfo();
    if (auto Position = dispatches(SemaRef, base.get(), M->isArrow(), Id)) {
      SmallVector<Expr *, 8> Args;
      for (auto [I, Arg] : llvm::enumerate(E->arguments())) {
        auto *Method = dyn_cast<CeltaMemberExpr>(Arg->IgnoreParens());
        if (Method && Method->isImplicitAccess())
          Method = nullptr;
        ExprResult R = Arg;
        if (I + 1 != Position || (!Method && !genericCallee(SemaRef, Arg))) {
          R = TransformExpr(Arg);
        } else if (Method) {
          R = TransformExpr(Method->getBase());
          if (R.isUsable())
            R = unboundMethod(SemaRef, R.get(), Method->isArrow(),
                              Method->getOperatorLoc(),
                              Method->getMember().getAsIdentifierInfo(),
                              Method->getMemberLoc());
        }
        if (R.isInvalid())
          return ExprError();
        Args.push_back(R.get());
      }
      return dispatch(SemaRef, base.get(), M->isArrow(), M->getOperatorLoc(),
                      Id, M->getMemberLoc(), Args, E->getRParenLoc());
    }
    Expr *Receiver = nullptr;
    auto Fn = bindMethod(
        SemaRef, nullptr, base.get(), M->isArrow(), M->getOperatorLoc(),
        M->getMember().getAsIdentifierInfo(), M->getMemberLoc(), Receiver);
    if (Fn.isInvalid())
      return ExprError();
    if (!Fn.get())
      return Base::TransformCallExpr(E);
    return Call(Fn, Receiver);
  }

  // Type::function, whose type is now known.
  ExprResult TransformCeltaMemberExpr(CeltaMemberExpr *E) {
    if (!E->isImplicitAccess())
      return Base::TransformCeltaMemberExpr(E);
    auto T = TransformType(E->getBaseType());
    if (T.isNull())
      return ExprError();
    return bindTypeFunction(SemaRef, T.getCanonicalType(),
                            E->getMember().getAsIdentifierInfo(),
                            E->getMemberLoc());
  }
};
} // namespace

QualType operationType(Sema &S, FunctionDecl *fn, QualType self,
                       SourceLocation loc) {
  Substitution subst(S, self, loc, fn->getDeclName());
  return subst.TransformType(fn->getType());
}

FunctionDecl *declareInstance(Sema &S, FunctionDecl *pattern,
                              ArrayRef<QualType> types, SourceLocation loc) {
  auto &U = unit(S);
  auto &F = U.functions.at(pattern);
  assert(types.size() == F.parameters.size());
  if (auto *fn = F.instances.lookup(types))
    return fn->isInvalidDecl() ? nullptr : fn;

  CeltaInstantiation context(S, loc, pattern);
  if (context.isInvalid())
    return nullptr;
  Sema::ContextRAII parent(S, pattern);
  Substitution subst(S, types, loc, pattern->getDeclName());
  auto *fn = subst.function(pattern, pattern->getDeclContext());
  if (!fn)
    return nullptr;
  auto &C = S.Context;
  auto saved = types.copy(C);
  F.instances.insert({saved, fn});
  U.specializations[fn] = {pattern, saved};
  return fn;
}

static void buildBody(Sema &S, FunctionDecl *fn, FunctionInstance instance,
                      SourceLocation loc) {
  CeltaInstantiation context(S, loc, fn);
  if (context.isInvalid()) {
    fn->setInvalidDecl();
    return;
  }
  auto *pattern = instance.pattern;
  EnterExpressionEvaluationContextForFunction eval(
      S, Sema::ExpressionEvaluationContext::PotentiallyEvaluated, fn);
  Substitution subst(S, instance.types, loc, pattern->getDeclName());
  for (auto [old, param] :
       llvm::zip_equal(pattern->parameters(), fn->parameters()))
    subst.bind(old, param);
  S.ActOnStartOfFunctionDef(nullptr, fn);
  Sema::ContextRAII parent(S, fn);
  Sema::FPFeaturesStateRAII fp(S);
  S.CurFPFeatures = FPOptions(S.getLangOpts());
  S.FpPragmaStack.CurrentValue = FPOptionsOverride();
  auto body = subst.TransformStmt(pattern->getBody());
  if (body.isInvalid())
    fn->setInvalidDecl();
  S.ActOnFinishFunctionBody(fn, body.get(), /*IsInstantiation=*/true);
}

FunctionDecl *instantiateBody(Sema &S, FunctionDecl *spec, SourceLocation loc,
                              StringRef name, FunctionDecl *external) {
  if (!spec || spec->isInvalidDecl())
    return nullptr;
  auto &U = unit(S);
  if (U.skipBody && U.skipBody(spec->getLocation()))
    return spec;
  if (!spec->hasBody()) {
    if (!U.instantiating.insert(spec).second)
      return spec;
    // Métodos y funciones pueden compartir nombre en la misma unidad.
    auto symbol =
        external ? name.str() : (name + "_." + std::to_string(++U.next)).str();
    spec->addAttr(AsmLabelAttr::CreateImplicit(S.Context, symbol));
    spec->setStorageClass(external ? SC_None : SC_Static);
    // Code that already calls the prototype must reach this body.
    if (external)
      spec->setPreviousDecl(external);
    DiagnosticErrorTrap errors(S.getDiagnostics());
    auto instance = U.specialization(spec);
    bool abstract = llvm::any_of(instance.types,
                                 [&](QualType T) { return isAbstract(U, T); });
    if (abstract && !checkRules(S, spec)) {
      spec->setInvalidDecl();
      U.instantiating.erase(spec);
      return nullptr;
    }
    if (instance.pattern->hasBody())
      buildBody(S, spec, instance, loc);
    if (abstract && spec->hasBody())
      checkValues(S, spec);
    U.instantiating.erase(spec);
    if (spec->hasBody() && !spec->isInvalidDecl())
      S.Consumer.HandleTopLevelDecl(DeclGroupRef(spec));
    if (!spec->hasBody() && !errors.hasErrorOccurred()) {
      S.Diag(loc,
             S.getDiagnostics().getCustomDiagID(
                 DiagnosticsEngine::Error, "cannot instantiate body of %0"))
          << spec;
      spec->setInvalidDecl();
    }
  }
  return spec->hasBody() && !spec->isInvalidDecl() ? spec : nullptr;
}

FunctionDecl *instantiate(Sema &S, FunctionDecl *method,
                          ArrayRef<QualType> args, SourceLocation op, Id name) {
  auto &U = unit(S);
  if (!checkBounds(S, U.functions.at(method).bounds, args, op, name->getName()))
    return nullptr;
  if (auto *generic = U.separate.lookup(method))
    return request(S, *generic, args, op);
  auto *spec = declareInstance(S, method, args, op);
  return instantiateBody(S, spec, op, ("celta_" + name->getName()).str());
}

std::string spaceSymbol(const DeclContext *context) {
  auto *space = dyn_cast_or_null<NamespaceDecl>(context);
  return space ? spaceSymbol(space->getParent()) +
                     std::to_string(space->getName().size()) + "_" +
                     space->getName().str() + "_"
               : "";
}

std::string typeSymbol(Unit &U, QualType T) {
  T = T.getCanonicalType();
  std::string text = T.isConstQualified() ? "const_" : "";
  if (T.isVolatileQualified())
    text += "volatile_";
  if (T->isPointerType())
    return text + typeSymbol(U, T->getPointeeType()) + "*";
  auto *record = T->getAsTagDecl();
  if (!record) {
    PrintingPolicy policy{LangOptions()};
    auto name = T.getUnqualifiedType().getAsString(policy);
    llvm::replace(name, ' ', '_');
    llvm::replace(name, ',', '+');
    return text + "0_" + name;
  }
  if (auto *instance = U.instance(T)) {
    auto *family = instance->family;
    text += spaceSymbol(family->space->context) +
            family->alias->getName().str() + "<";
    for (auto arg : instance->types)
      text += (text.back() == '<' ? "" : "+") + typeSymbol(U, arg);
    return text + ">";
  }
  NamedDecl *named = record;
  if (auto *alias = record->getTypedefNameForAnonDecl())
    named = alias;
  // Local and unnamed tags have no public name and replay in first-use order.
  if (!named->getIdentifier() || !named->getDeclContext()->isFileContext()) {
    auto tag = U.localTags.try_emplace(record, U.localTags.size()).first;
    return text + "local." + U.id + "." + std::to_string(tag->second);
  }
  text += spaceSymbol(named->getDeclContext()) + named->getName().str();
  return text;
}

std::string operationSymbol(Unit &U, QualType Self, Id name) {
  return "celta.op." + typeSymbol(U, Self) + "." + name->getName().str();
}

FunctionDecl *declareOperation(Sema &S, FunctionDecl *G, QualType Self,
                               SourceLocation loc, Id name) {
  auto *spec = declareInstance(S, G, Self, loc);
  if (!spec || spec->isInvalidDecl())
    return nullptr;
  if (!spec->hasAttr<AsmLabelAttr>()) {
    spec->addAttr(AsmLabelAttr::CreateImplicit(
        S.Context, operationSymbol(unit(S), Self, name)));
    spec->setStorageClass(SC_Extern);
  }
  return spec;
}

FunctionDecl *Operation::prototype(Sema &S, QualType self, Id name) {
  if (!external && isPublic())
    external = declareOperation(S, pattern,
                                self.getCanonicalType().getUnqualifiedType(),
                                declared, name);
  return external;
}

FunctionDecl *genericCallee(Sema &S, Expr *fn) {
  auto *Ref = dyn_cast<DeclRefExpr>(fn->IgnoreParenImpCasts());
  auto *Pattern = Ref ? dyn_cast<FunctionDecl>(Ref->getDecl()) : nullptr;
  return Pattern && unit(S).functions.count(Pattern) ? Pattern : nullptr;
}

static bool inferTypes(Sema &S, FunctionDecl *pattern, ArrayRef<Expr *> args,
                       QualType owner, SmallVectorImpl<QualType> &types) {
  auto params = pattern->parameters();
  if (args.size() < params.size() ||
      (args.size() > params.size() && !pattern->isVariadic()))
    return false;

  auto &U = unit(S);
  auto &C = S.Context;
  unsigned fixed = 0;
  if (!owner.isNull()) {
    auto *instance = U.instance(owner);
    if (!instance || instance->types.size() >= types.size())
      return false;
    for (auto T : instance->types)
      types[fixed++] = T.getCanonicalType();
    types.back() = owner.getCanonicalType().getUnqualifiedType();
  }

  // The C call checks conversions for parameters already fixed by the owner.
  auto match = [&](auto &match, QualType P, QualType A,
                   bool pointee = false) -> bool {
    if (!P->isDependentType())
      return true;
    if (auto *param = parameter(P)) {
      unsigned i = param->getIndex();
      if (i < fixed || (!owner.isNull() && i + 1 == types.size()))
        return true;
      if (i >= types.size() || A.isNull() || A->isPlaceholderType())
        return false;
      Qualifiers quals;
      auto base = C.getUnqualifiedArrayType(A, quals);
      if (!pointee && (P.getCVRQualifiers() & ~quals.getCVRQualifiers()))
        return false;
      auto T = C.getQualifiedType(base, quals - P.getQualifiers());
      if (types[i].isNull())
        types[i] = T.getCanonicalType();
      return C.hasSameType(types[i], T);
    }
    if (P->isPointerType())
      return match(match, P->getPointeeType(),
                   A.isNull() ? QualType() : A->getPointeeType(), true);
    if (auto *p = U.instance(P)) {
      auto *a = U.instance(A);
      if (!a || p->family != a->family)
        return false;
      for (auto [x, y] : llvm::zip_equal(p->types, a->types))
        if (!match(match, x, y))
          return false;
      return true;
    }
    if (A.isNull())
      return false;
    if (auto *p = C.getAsArrayType(P)) {
      auto *a = C.getAsArrayType(A);
      if (!a)
        return false;
      if (auto *size = dyn_cast<ConstantArrayType>(p)) {
        auto *actual = dyn_cast<ConstantArrayType>(a);
        if (!actual || size->getSize() != actual->getSize())
          return false;
      }
      return match(match, p->getElementType(), a->getElementType(), pointee);
    }
    if (auto *p = P->getAs<FunctionProtoType>()) {
      auto *a = A->getAs<FunctionProtoType>();
      if (!a || p->getNumParams() != a->getNumParams() ||
          p->isVariadic() != a->isVariadic() ||
          !match(match, p->getReturnType(), a->getReturnType()))
        return false;
      for (auto [x, y] : llvm::zip_equal(p->param_types(), a->param_types()))
        if (!match(match, x, y))
          return false;
    }
    return true;
  };

  for (auto [param, arg] : llvm::zip(params, args)) {
    if (isa<InitListExpr>(arg))
      continue;
    auto A = C.getAdjustedParameterType(arg->getType()).getUnqualifiedType();
    if (!match(match, param->getType().getUnqualifiedType(), A))
      return false;
  }
  return llvm::none_of(types, [](QualType T) { return T.isNull(); });
}

FunctionDecl *deduce(Sema &S, Expr *callee, ArrayRef<Expr *> args,
                     SourceLocation loc) {
  auto &U = unit(S);
  auto *pattern = genericCallee(S, callee);
  auto &F = U.functions.at(pattern);
  auto *method = U.deducedMethods.lookup(pattern);
  auto identifier = method ? method->getName() : pattern->getName();
  SmallVector<QualType> types(F.parameters.size());
  auto receiver = U.receivers.lookup(callee->IgnoreParenImpCasts());
  if (!inferTypes(S, pattern, args, receiver, types)) {
    S.Diag(loc,
           S.getDiagnostics().getCustomDiagID(
               DiagnosticsEngine::Error, "cannot deduce generic type for %0"))
        << identifier;
    return nullptr;
  }
  if (!checkBounds(S, F.bounds, types, loc, identifier))
    return nullptr;
  if (auto *generic = U.separate.lookup(pattern))
    return request(S, *generic, types, loc);
  auto *spec = declareInstance(S, pattern, types, loc);
  if (!spec)
    return nullptr;
  if (auto *result = U.resultTypes.lookup(typeKey(pattern->getReturnType()));
      result && !spec->hasBody()) {
    auto key = resultKey(U, *result, types);
    auto T = resultType(S, *result->contract, key, loc);
    spec->setType(S.Context.adjustFunctionResultType(spec->getType(), T));
  }
  auto *owner = U.owners.lookup(pattern);
  auto name = !owner ? ("celta_" + identifier).str()
                     : owner->symbol(pattern->getIdentifier());
  return instantiateBody(S, spec, loc, name);
}

static bool hasDependentField(const ASTContext &C, QualType QT) {
  QT = C.getBaseElementType(QT);
  if (QT->isDependentType())
    return true;
  if (const auto *RD = QT->getAsRecordDecl(); RD && RD->isCompleteDefinition())
    for (const auto *F : RD->fields())
      if (hasDependentField(C, F->getType()))
        return true;
  return false;
}

QualType familyType(Sema &S, Family &F, ArrayRef<QualType> written,
                    SourceLocation loc) {
  auto &U = unit(S);
  auto &C = S.Context;
  assert(written.size() == F.arity);
  SmallVector<QualType> canonical;
  for (auto T : written)
    canonical.push_back(T.getCanonicalType());
  ArrayRef<QualType> types = canonical;
  if (llvm::any_of(types, [](QualType T) { return T->isDependentType(); })) {
    // Keep each typeof expression bound to its own declaration.
    auto T = C.getCeltaType(F.alias, 0, written);
    if (!U.instance(T))
      U.instances[typeKey(T)] = {&F, types.copy(C)};
    return T;
  }
  auto known = F.instances.lookup(types);
  if (!known.isNull()) {
    auto *record = known->getAsRecordDecl();
    if (record->isCompleteDefinition() && !record->isInvalidDecl())
      return known;
    S.Diag(loc,
           S.getDiagnostics().getCustomDiagID(
               DiagnosticsEngine::Error, "invalid or recursive instance of %0"))
        << F.alias->getName();
    return {};
  }
  if (!checkBounds(S, F.bounds, types, loc, F.alias->getName()))
    return {};
  if (llvm::any_of(types, [&](QualType T) { return isAbstract(U, T); }) &&
      !checkFields(S, F))
    return {};
  CeltaInstantiation context(S, loc, F.alias);
  if (context.isInvalid())
    return {};
  Substitution subst(S, types, loc, F.alias->getDeclName());
  std::string name = F.alias->getName().str();
  llvm::raw_string_ostream out(name);
  out << '<';
  llvm::interleaveComma(
      types, out, [&](QualType T) { T.print(out, S.getPrintingPolicy()); });
  out << '>';
  auto *R =
      RecordDecl::Create(C, TagTypeKind::Struct, F.alias->getDeclContext(), loc,
                         loc, &C.Idents.get(name));
  auto T = C.getCanonicalTagType(R);
  auto saved = types.copy(C);
  F.instances.try_emplace(saved, T);
  U.instances[typeKey(T)] = {&F, saved};
  R->startDefinition();
  auto reject = [&](SourceLocation where) -> QualType {
    R->setInvalidDecl();
    S.Diag(where, S.getDiagnostics().getCustomDiagID(
                      DiagnosticsEngine::Error,
                      "invalid or unsupported field layout in %0"))
        << F.alias->getName();
    S.Diag(loc, S.getDiagnostics().getCustomDiagID(DiagnosticsEngine::Note,
                                                   "instance requested here"));
    return {};
  };
  if (F.record->hasAttrs() || F.record->isUnion())
    return reject(F.record->getLocation());
  for (auto *field : F.record->fields()) {
    if (!field->getTypeSourceInfo() || field->isBitField() ||
        llvm::any_of(field->attrs(),
                     [](const Attr *attr) {
                       return !isa<AlignedAttr, AnnotateAttr>(attr);
                     }) ||
        !field->getIdentifier())
      return reject(field->getLocation());
    subst.setBase(loc, field->getDeclName());
    auto *info = subst.TransformType(field->getTypeSourceInfo());
    if (!info || hasDependentField(C, info->getType()) ||
        !info->getType()->isObjectType() ||
        info->getType()->isIncompleteType() ||
        info->getType()->isVariablyModifiedType())
      return reject(field->getLocation());
    auto *member =
        FieldDecl::Create(C, R, loc, loc, field->getIdentifier(),
                          info->getType(), info, nullptr, false, ICIS_NoInit);
    member->setAccess(AS_public);
    subst.transformAttrs(field, member);
    S.CheckAlignasUnderalignment(member);
    R->addDecl(member);
  }
  R->completeDefinition();
  return T;
}

// The operation of T with that name. Family arguments go to args.
static FunctionDecl *findOperation(Unit &U, QualType T, Id id,
                                   SmallVectorImpl<QualType> &args) {
  if (auto *op = U.operation(T, id))
    return op->pattern;
  auto *family = U.family(T);
  if (!family)
    return nullptr;
  llvm::append_range(args, U.instance(T)->types);
  return family->methods.lookup(id);
}

void typeUse(Sema &S, ParsedType type) {
  auto *refs = unit(S).references;
  TypeSourceInfo *info = nullptr;
  Sema::GetTypeFromParser(type, &info);
  if (!refs || !info)
    return;
  for (auto loc = info->getTypeLoc(); loc; loc = loc.getNextTypeLoc()) {
    NamedDecl *decl = nullptr;
    if (auto alias = loc.getAs<TypedefTypeLoc>())
      decl = alias.getTypePtr()->getDecl();
    else if (auto tag = loc.getAs<TagTypeLoc>())
      decl = tag.getDecl();
    else if (auto open = loc.getAs<CeltaTypeLoc>())
      decl = open.getTypePtr()->getDecl();
    if (decl && decl->getIdentifier())
      refs->push_back(
          {loc.getBeginLoc(), decl->getLocation(),
           decl->getQualifiedNameAsString(),
           isTypeParameter(decl) ? Reference::TypeParameter : Reference::Type,
           decl});
  }
}

QualType receiverType(Sema &S, const Expr *E) {
  auto &U = unit(S);
  auto &C = S.Context;
  E = E->IgnoreParenImpCasts();
  auto T = E->getType();
  if (!T.isNull() && !T->isDependentType())
    return T;
  auto known = [&](auto &known, QualType T, QualType self) -> QualType {
    if (auto *pointer = T->getAs<PointerType>())
      return C.getPointerType(known(known, pointer->getPointeeType(), self));
    auto *param = parameter(T);
    if (!param || !param->getDecl() || self.isNull() ||
        param->getDecl()->getName() != "Self")
      return T;
    return C.getQualifiedType(self, T.getQualifiers());
  };
  auto object = [&](const CeltaMemberExpr *member) -> QualType {
    if (member->isImplicitAccess() || !member->getMember().isIdentifier())
      return {};
    auto T = receiverType(S, member->getBase());
    return !T.isNull() && T->isPointerType() ? T->getPointeeType() : T;
  };
  auto element = [&](QualType T) -> QualType {
    auto *array = T.isNull() ? nullptr : C.getAsArrayType(T);
    return array        ? array->getElementType()
           : T.isNull() ? T
                        : T->getPointeeType();
  };
  if (isa<DeclRefExpr>(E))
    return known(known, T, U.self);
  if (auto *member = dyn_cast<CeltaMemberExpr>(E)) {
    auto T = object(member);
    auto *record = T.isNull() ? nullptr : T->getAsRecordDecl();
    if (auto *param = parameter(T); !record && U.selfFamily && param &&
                                    param->getDecl() &&
                                    param->getDecl()->getName() == "Self")
      record = U.selfFamily->record;
    if (auto *def = record ? record->getDefinition() : nullptr)
      for (auto *found : def->lookup(member->getMember()))
        if (auto *field = dyn_cast<ValueDecl>(found))
          return C.getQualifiedType(field->getType(), T.getQualifiers());
    return {};
  }
  if (auto *op = dyn_cast<UnaryOperator>(E)) {
    auto T = receiverType(S, op->getSubExpr());
    if (T.isNull())
      return T;
    if (op->getOpcode() == UO_AddrOf)
      return C.getPointerType(T);
    return op->getOpcode() == UO_Deref ? element(T) : T;
  }
  if (auto *item = dyn_cast<ArraySubscriptExpr>(E))
    return element(receiverType(S, item->getLHS()));
  if (auto *call = dyn_cast<CallExpr>(E))
    if (auto *member =
            dyn_cast<CeltaMemberExpr>(call->getCallee()->IgnoreParens())) {
      auto T = object(member);
      SmallVector<QualType> args;
      if (!T.isNull())
        if (auto *method = findOperation(
                U, T, member->getMember().getAsIdentifierInfo(), args))
          return known(known, method->getReturnType(), T.getUnqualifiedType());
    }
  return {};
}

// What a call to the operation reaches. One that deduces more types from the
// call stays generic until then.
static FunctionDecl *selectOperation(Sema &S, FunctionDecl *method,
                                     ArrayRef<QualType> family, QualType T,
                                     SourceLocation loc, Id id) {
  auto &U = unit(S);
  if (U.deducedMethods.contains(method))
    return method;
  if (auto *op = U.operation(T, id); op && op->isPublic())
    return op->prototype(S, T, id);
  SmallVector<QualType> args(family);
  args.emplace_back(T.getCanonicalType().getUnqualifiedType());
  return instantiate(S, method, args, loc, id);
}

static Expr *nameOperation(Sema &S, FunctionDecl *method, FunctionDecl *spec,
                           QualType T, ArrayRef<QualType> family, Id id,
                           SourceLocation name) {
  if (auto *refs = unit(S).references)
    refs->push_back(
        {name, method->getLocation(),
         id->getName().str() + " : " + spec->getType().getAsString(),
         Reference::Method, method});
  auto *ref = S.BuildDeclRefExpr(spec, spec->getType(), VK_LValue, name);
  if (spec == method && !family.empty())
    unit(S).receivers[ref] = T;
  return ref;
}

TypeDecl *ownerType(Sema &S, ArrayRef<Id> path) {
  auto &U = unit(S);
  if (path.empty())
    return nullptr;
  auto *id = path.back();
  if (path.size() > 1) {
    auto *space = U.space(path.drop_back());
    return space ? dyn_cast_or_null<TypedefDecl>(space->member(id)) : nullptr;
  }
  // As in C++, a variable does not hide the type in front of ::.
  for (auto it = S.IdResolver.begin(id); it != S.IdResolver.end(); ++it) {
    if (!isa<TypedefDecl>(*it))
      continue;
    auto *type = cast<TypeDecl>(*it);
    auto *context = type->getDeclContext();
    if (isTypeParameter(type) || !context->isFileContext())
      return type;
    for (auto *from = U.current; from; from = from->parent) {
      if (from->child(id))
        return nullptr;
      if (from->context == context)
        break;
    }
    return type;
  }
  return nullptr;
}

ExprResult bindTypeFunction(Sema &S, QualType T, Id id, SourceLocation name) {
  auto &U = unit(S);
  auto &C = S.Context;
  if (T->isDependentType())
    return new (C) CeltaMemberExpr(C, nullptr, T, false, {}, id, name);
  auto error = [&](const auto &text) {
    return S.Diag(name, S.getDiagnostics().getCustomDiagID(
                            DiagnosticsEngine::Error, text));
  };
  SmallVector<QualType> args;
  auto *method = findOperation(U, T, id, args);
  if (!method) {
    error("unknown member %1 of %0") << T << id->getName();
    return ExprError();
  }
  if (!U.typeFunctions.contains(method)) {
    error("%0 needs a value of type %1, call it as value.%0()")
        << id->getName() << T;
    return ExprError();
  }
  auto *spec = selectOperation(S, method, args, T, name, id);
  if (!spec)
    return ExprError();
  return nameOperation(S, method, spec, T, args, id, name);
}

ExprResult bindMethod(Sema &S, Scope *scope, Expr *base, bool arrow,
                      SourceLocation opLoc, const IdentifierInfo *id,
                      SourceLocation name, Expr *&receiver) {
  QualType T = base->getType();
  bool indirect = arrow || T->isPointerType();
  if (indirect)
    T = T->getPointeeType();
  // Resolve the receiver after substitution, when its layout is known.
  if (T.isNull() || T->isDependentType())
    return ExprResult();
  auto &U = unit(S);
  auto *op = U.operation(T, id);
  auto *RD = T->getAsRecordDecl();
  if (RD)
    RD = RD->getDefinition();
  if (RD && !RD->lookup(DeclarationName(id)).empty()) {
    if (!op)
      return ExprResult();
    S.Diag(name,
           S.getDiagnostics().getCustomDiagID(
               DiagnosticsEngine::Error, "ambiguous operation on context"));
    return ExprError();
  }
  SmallVector<QualType> args;
  auto *method = findOperation(U, T, id, args);
  // Only dot can also name an operation implemented by the pointer itself.
  if (!method && !arrow && indirect) {
    T = base->getType();
    op = U.operation(T, id);
    if (!op)
      return ExprResult();
    method = op->pattern;
    args.clear();
    indirect = false;
  }
  if (!method)
    return ExprResult();
  if (U.typeFunctions.contains(method)) {
    S.Diag(name, S.getDiagnostics().getCustomDiagID(
                     DiagnosticsEngine::Error,
                     "%0 belongs to type %1, call it as Type::%0()"))
        << id->getName() << T.getUnqualifiedType();
    return ExprError();
  }
  auto *spec = selectOperation(S, method, args, T, opLoc, id);
  if (!spec)
    return ExprError();
  auto self = spec->getParamDecl(0)->getType()->getPointeeType();
  if (!self.isAtLeastAsQualifiedAs(T, S.Context)) {
    S.Diag(name, S.getDiagnostics().getCustomDiagID(
                     DiagnosticsEngine::Error,
                     "method %0 discards qualifiers of receiver %1"))
        << id->getName() << T;
    return ExprError();
  }
  if (!indirect && base->isPRValue()) {
    if (!self.isConstQualified()) {
      S.Diag(
          name,
          S.getDiagnostics().getCustomDiagID(
              DiagnosticsEngine::Error,
              "method %0 can change its receiver, but this %1 is a temporary"))
          << id->getName() << T;
      return ExprError();
    }
    // A compound literal lives until its block ends, like a local variable.
    auto loc = base->getBeginLoc();
    auto kept = S.BuildCompoundLiteralExpr(
        loc, S.Context.getTrivialTypeSourceInfo(T, loc), base->getEndLoc(),
        base);
    if (kept.isInvalid())
      return ExprError();
    base = kept.get();
  }
  ExprResult R = base;
  if (!indirect)
    R = S.BuildUnaryOp(scope, opLoc, UO_AddrOf, base);
  if (R.isInvalid())
    return ExprError();
  receiver = R.get();
  return nameOperation(S, method, spec, T, args, id, name);
}
} // namespace celta
