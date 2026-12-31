//===--- InstantiationTransform.h - Shared AST substitution -----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Modified by the Celta project.
//
//===----------------------------------------------------------------------===//

#pragma once

#include "TreeTransform.h"

namespace clang {

template <class Derived>
class InstantiationTransform : public TreeTransform<Derived> {
  using Base = TreeTransform<Derived>;

public:
  using Base::Base;
  using Base::getDerived;
  using Base::getSema;

  const AnnotateAttr *TransformAnnotateAttr(const AnnotateAttr *AA) {
    SmallVector<Expr *> Args;
    for (Expr *Arg : AA->args()) {
      ExprResult Res = getDerived().TransformExpr(Arg);
      if (Res.isUsable())
        Args.push_back(Res.get());
    }
    return AnnotateAttr::CreateImplicit(getSema().Context, AA->getAnnotation(),
                                        Args.data(), Args.size(),
                                        AA->getRange());
  }

  const LoopHintAttr *TransformLoopHintAttr(const LoopHintAttr *LH) {
    ExprResult TransformedExprResult =
        getDerived().TransformExpr(LH->getValue());
    if (!TransformedExprResult.isUsable() ||
        TransformedExprResult.get() == LH->getValue())
      return LH;
    Expr *TransformedExpr = TransformedExprResult.get();

    // Generate error if there is a problem with the value.
    if (getSema().CheckLoopHintExpr(TransformedExpr, LH->getLocation(),
                                    /*AllowZero=*/LH->getSemanticSpelling() ==
                                        LoopHintAttr::Pragma_unroll))
      return LH;

    LoopHintAttr::OptionType Option = LH->getOption();
    LoopHintAttr::LoopHintState State = LH->getState();

    if (Option == LoopHintAttr::UnrollCount &&
        !TransformedExpr->isValueDependent()) {
      llvm::APSInt ValueAPS =
          TransformedExpr->EvaluateKnownConstInt(getSema().getASTContext());
      // The values of 0 and 1 block any unrolling of the loop (also see
      // handleLoopHintAttr in SemaStmtAttr).
      if (ValueAPS.isZero() || ValueAPS.isOne()) {
        Option = LoopHintAttr::Unroll;
        State = LoopHintAttr::Disable;
      }
    }

    // Create new LoopHintValueAttr with integral expression in place of the
    // non-type template parameter.
    return LoopHintAttr::CreateImplicit(getSema().Context, Option, State,
                                        TransformedExpr, *LH);
  }
  const NoInlineAttr *TransformStmtNoInlineAttr(const Stmt *OrigS,
                                                const Stmt *InstS,
                                                const NoInlineAttr *A) {
    if (!A || getSema().CheckNoInlineAttr(OrigS, InstS, *A))
      return nullptr;

    return A;
  }
  const AlwaysInlineAttr *
  TransformStmtAlwaysInlineAttr(const Stmt *OrigS, const Stmt *InstS,
                                const AlwaysInlineAttr *A) {
    if (!A || getSema().CheckAlwaysInlineAttr(OrigS, InstS, *A))
      return nullptr;

    return A;
  }

  const CodeAlignAttr *TransformCodeAlignAttr(const CodeAlignAttr *CA) {
    auto Value = getDerived().TransformExpr(CA->getAlignment());
    return Value.isUsable() ? getSema().BuildCodeAlignAttr(*CA, Value.get())
                            : nullptr;
  }
};
} // namespace clang
