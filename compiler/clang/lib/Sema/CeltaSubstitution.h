//===--- CeltaSubstitution.h - C declarations in generics -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Modified by the Celta project.
//
//===----------------------------------------------------------------------===//

#pragma once

#include "InstantiationTransform.h"
#include "clang/Sema/Attr.h"
#include "clang/Sema/Celta.h"
#include "clang/Sema/SemaSwift.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/TypeSwitch.h"
#include <type_traits>

namespace celta {

// Keep Sema's diagnostic stack and depth limit. A rejected push has no pop.
class CeltaInstantiation {
  Sema &S;
  bool invalid = true;

public:
  CeltaInstantiation(Sema &S, SourceLocation loc, Decl *entity) : S(S) {
    if (S.getDiagnostics().hasFatalErrorOccurred() &&
        S.hasUncompilableErrorOccurred())
      return;
    Sema::CodeSynthesisContext context;
    context.Kind = Sema::CodeSynthesisContext::CeltaInstantiation;
    context.PointOfInstantiation = loc;
    context.Entity = entity;
    invalid = S.pushCodeSynthesisContext(context);
  }
  ~CeltaInstantiation() {
    if (!invalid)
      S.popCodeSynthesisContext();
  }
  CeltaInstantiation(const CeltaInstantiation &) = delete;
  CeltaInstantiation &operator=(const CeltaInstantiation &) = delete;
  bool isInvalid() const { return invalid; }
};

template <class Derived>
class CeltaSubstitution : public clang::InstantiationTransform<Derived> {
  using Base = clang::InstantiationTransform<Derived>;
  using Evaluation = Sema::ExpressionEvaluationContext;

  Expr *condition(const Attr *attr, Expr *old, FunctionDecl *fn) {
    Sema &S = getSema();
    ExprResult value;
    {
      Sema::ContextRAII parent(S, fn);
      EnterExpressionEvaluationContext eval(S, Evaluation::ConstantEvaluated);
      value = getDerived().TransformExpr(old);
    }
    if (!value.isUsable())
      return nullptr;
    if (!value.get()->isTypeDependent()) {
      value = S.PerformContextuallyConvertToBool(value.get());
      if (!value.isUsable())
        return nullptr;
    }
    SmallVector<PartialDiagnosticAt, 8> notes;
    if (old->isValueDependent() && !value.get()->isValueDependent() &&
        !Expr::isPotentialConstantExprUnevaluated(value.get(), fn, notes)) {
      S.Diag(attr->getLocation(), diag::err_attr_cond_never_constant_expr)
          << attr;
      for (const auto &note : notes)
        S.Diag(note.first, note.second);
      return nullptr;
    }
    return value.get();
  }

  template <class A> void priority(const A *attr, Decl *decl) {
    Sema &S = getSema();
    EnterExpressionEvaluationContext eval(S, Evaluation::Unevaluated);
    auto value = getDerived().TransformExpr(attr->getPriority());
    if (value.isInvalid())
      return;
    if (value.isUsable()) {
      auto n = value.get()->getIntegerConstantExpr(S.Context);
      if (n && !n->isIntN(32)) {
        S.Diag(value.get()->getExprLoc(), diag::err_ice_too_large)
            << toString(*n, 10, false) << 32 << 1;
        return;
      }
    }
    decl->addAttr(A::Create(S.Context, value.get(), *attr));
  }

  // Capability attributes can name parameters even on a concrete prototype.
  Attr *copyAttr(const Attr *attr) {
    Sema &S = getSema();
    auto capability = [&](const auto *a) -> Attr * {
      using A = std::decay_t<decltype(*a)>;
      EnterExpressionEvaluationContext eval(S, Evaluation::Unevaluated);
      SmallVector<Expr *> args;
      if (getDerived().TransformExprs(a->args_begin(), a->args_size(), false,
                                      args))
        return nullptr;
      if constexpr (std::is_same_v<A, TryAcquireCapabilityAttr>) {
        auto value = getDerived().TransformExpr(a->getSuccessValue());
        if (value.isInvalid())
          return nullptr;
        return A::Create(S.Context, value.get(), args.data(), args.size(), *a);
      } else {
        return A::Create(S.Context, args.data(), args.size(), *a);
      }
    };
    return llvm::TypeSwitch<const Attr *, Attr *>(attr)
        .Case<AcquireCapabilityAttr, AcquiredAfterAttr, AcquiredBeforeAttr,
              AssertCapabilityAttr, GuardedByAttr, LocksExcludedAttr,
              PtGuardedByAttr, ReleaseCapabilityAttr, RequiresCapabilityAttr,
              TryAcquireCapabilityAttr>(capability)
        .template Case<LockReturnedAttr>([&](const LockReturnedAttr *a) {
          EnterExpressionEvaluationContext eval(S, Evaluation::Unevaluated);
          auto arg = getDerived().TransformExpr(a->getArg());
          return arg.isInvalid()
                     ? nullptr
                     : LockReturnedAttr::Create(S.Context, arg.get(), *a);
        })
        .Default([&](const Attr *a) { return a->clone(S.Context); });
  }

  void attribute(const Attr *attr, Decl *decl) {
    Sema &S = getSema();
    auto &C = S.Context;
    if (auto *a = dyn_cast<AlignedAttr>(attr); a && a->isAlignmentDependent()) {
      if (a->isAlignmentExpr()) {
        EnterExpressionEvaluationContext eval(S, Evaluation::ConstantEvaluated);
        auto value = getDerived().TransformExpr(a->getAlignmentExpr());
        if (value.isUsable())
          S.AddAlignedAttr(decl, *a, value.get(), false);
      } else if (auto *info =
                     getDerived().TransformType(a->getAlignmentType())) {
        if (!S.CheckAlignasTypeArgument(a->getSpelling(), info,
                                        a->getLocation(),
                                        info->getTypeLoc().getSourceRange()))
          S.AddAlignedAttr(decl, *a, info, false);
      }
    } else if (auto *a = dyn_cast<AssumeAlignedAttr>(attr)) {
      EnterExpressionEvaluationContext eval(S, Evaluation::ConstantEvaluated);
      auto value = getDerived().TransformExpr(a->getAlignment());
      auto offset = getDerived().TransformExpr(a->getOffset());
      if (value.isUsable() && !offset.isInvalid())
        S.AddAssumeAlignedAttr(decl, *a, value.get(), offset.get());
    } else if (auto *a = dyn_cast<AlignValueAttr>(attr)) {
      EnterExpressionEvaluationContext eval(S, Evaluation::ConstantEvaluated);
      auto value = getDerived().TransformExpr(a->getAlignment());
      if (value.isUsable())
        S.AddAlignValueAttr(decl, *a, value.get());
    } else if (auto *a = dyn_cast<AllocAlignAttr>(attr)) {
      auto *index = IntegerLiteral::Create(
          C, llvm::APInt(64, a->getParamIndex().getSourceIndex()),
          C.UnsignedLongLongTy, a->getLocation());
      S.AddAllocAlignAttr(decl, *a, index);
    } else if (auto *a = dyn_cast<AnnotateAttr>(attr)) {
      if (auto *annotation = TransformAnnotateAttr(a))
        decl->addAttr(annotation);
    } else if (auto *a = dyn_cast<ConstructorAttr>(attr)) {
      priority(a, decl);
    } else if (auto *a = dyn_cast<DestructorAttr>(attr)) {
      priority(a, decl);
    } else if (auto *a = dyn_cast<EnableIfAttr>(attr)) {
      if (auto *cond = condition(a, a->getCond(), cast<FunctionDecl>(decl)))
        decl->addAttr(EnableIfAttr::Create(C, cond, a->getMessage(), *a));
    } else if (auto *a = dyn_cast<DiagnoseIfAttr>(attr)) {
      auto *fn = cast<FunctionDecl>(decl);
      if (auto *cond = condition(a, a->getCond(), fn))
        fn->addAttr(new (C) DiagnoseIfAttr(
            C, *a, cond, a->getMessage(), a->getDefaultSeverity(),
            a->getWarningGroup(), a->getArgDependent(), fn));
    } else if (auto *a = dyn_cast<ModeAttr>(attr)) {
      S.AddModeAttr(decl, *a, a->getMode(), /*InInstantiation=*/true);
    } else if (auto *a = dyn_cast<ParameterABIAttr>(attr)) {
      S.Swift().AddParameterABIAttr(decl, *a, a->getABI());
    } else if (isa<CFConsumedAttr, OSConsumedAttr, NSConsumedAttr>(attr)) {
      using Kind = Sema::RetainOwnershipKind;
      auto kind = isa<CFConsumedAttr>(attr)   ? Kind::CF
                  : isa<OSConsumedAttr>(attr) ? Kind::OS
                                              : Kind::NS;
      S.ObjC().AddXConsumedAttr(decl, *attr, kind, true);
    } else if (auto *a = dyn_cast<MallocSpanAttr>(attr)) {
      if (!S.CheckSpanLikeType(*a, getFunctionOrMethodResultType(decl)))
        decl->addAttr(a->clone(C));
    } else if (auto *a = dyn_cast<CleanupAttr>(attr)) {
      if (!decl->hasAttr<CleanupAttr>()) {
        auto *copy = a->clone(C);
        copy->setArgLoc(a->getArgLoc());
        decl->addAttr(copy);
      }
    } else if (!isa<VisibilityAttr, TypeVisibilityAttr>(attr)) {
      if (auto *copy = copyAttr(attr);
          copy && S.checkInstantiatedThreadSafetyAttrs(decl, copy))
        decl->addAttr(copy);
    }
  }

public:
  using Base::Base;
  using Base::getDerived;
  using Base::getSema;

  void bind(Decl *old, Decl *decl) { this->transformedLocalDecl(old, decl); }
  Decl *lookup(Decl *old) { return this->TransformedLocalDecls.lookup(old); }

  void transformAttrs(Decl *old, Decl *decl) {
    for (auto *attr : old->attrs())
      attribute(attr, decl);
  }

  VarDecl *createVariable(VarDecl *old, DeclContext *owner) {
    Sema &S = getSema();
    auto *info = getDerived().TransformType(old->getTypeSourceInfo());
    if (!info)
      return nullptr;
    if (info->getType()->isFunctionType()) {
      S.Diag(old->getLocation(), diag::err_variable_instantiates_to_function)
          << false << info->getType();
      return nullptr;
    }
    auto *var = VarDecl::Create(S.Context, owner, old->getInnerLocStart(),
                                old->getLocation(), old->getIdentifier(),
                                info->getType(), info, old->getStorageClass());
    if (old->isLocalExternDecl()) {
      var->setLocalExternDecl();
      var->setLexicalDeclContext(S.CurContext);
      var->setPreviousDeclInSameBlockScope(
          old->isPreviousDeclInSameBlockScope());
    }
    var->setTSCSpec(old->getTSCSpec());
    var->setInitStyle(old->getInitStyle());
    var->setConstexpr(old->isConstexpr());
    var->setReferenced(old->isReferenced());
    if (old->isUsed(false))
      var->setIsUsed();
    transformAttrs(old, var);
    return var;
  }

  // A block-scope extern has file linkage but remains local for lookup.
  Decl *external(NamedDecl *old) {
    Sema &S = getSema();
    DeclContext *owner = S.CurContext;
    S.adjustContextForLocalExternDecl(owner);
    NamedDecl *decl;
    if (auto *fn = dyn_cast<FunctionDecl>(old)) {
      decl = getDerived().function(fn, owner);
      if (!decl)
        return nullptr;
      decl->setLocalExternDecl();
      decl->setLexicalDeclContext(S.CurContext);
    } else {
      decl = createVariable(cast<VarDecl>(old), owner);
      if (!decl)
        return nullptr;
    }
    LookupResult previous(S, decl->getDeclName(), decl->getLocation(),
                          Sema::LookupRedeclarationWithLinkage,
                          RedeclarationKind::ForExternalRedeclaration);
    auto *prior = old->getPreviousDecl();
    if (auto *local = prior ? lookup(prior) : nullptr)
      previous.addDecl(cast<NamedDecl>(local));
    else if (prior && !prior->getDeclContext()->isDependentContext())
      previous.addDecl(cast<NamedDecl>(prior));
    else
      S.LookupQualifiedName(previous, owner->getRedeclContext());
    if (auto *fn = dyn_cast<FunctionDecl>(decl))
      S.CheckFunctionDeclaration(nullptr, fn, previous, false, false);
    else
      S.CheckVariableDeclaration(cast<VarDecl>(decl), previous);
    S.CurContext->addHiddenDecl(decl);
    if (!decl->getPreviousDecl())
      owner->makeDeclVisibleInContext(decl);
    bind(old, decl);
    if (isa<VarDecl>(decl))
      S.ActOnUninitializedDecl(decl);
    return decl;
  }

  AnnotateAttr *TransformAnnotateAttr(const AnnotateAttr *a) {
    Sema &S = getSema();
    EnterExpressionEvaluationContext eval(S, Evaluation::ConstantEvaluated);
    bool delayed = a->delayedArgs_size();
    SmallVector<Expr *> args;
    if (getDerived().TransformExprs(
            delayed ? a->delayedArgs_begin() : a->args_begin(),
            delayed ? a->delayedArgs_size() : a->args_size(), false, args))
      return nullptr;
    StringRef name = a->getAnnotation();
    if (delayed) {
      if (args.empty()) {
        S.Diag(a->getLoc(), diag::err_attribute_too_few_arguments) << a << 1;
        return nullptr;
      }
      if (!S.checkStringLiteralArgumentAttr(*a, args.front(), name))
        return nullptr;
      args.erase(args.begin());
    }
    return cast_or_null<AnnotateAttr>(S.CreateAnnotationAttr(*a, name, args));
  }
};
} // namespace celta
