#include "CeltaParameters.h"
#include "clang/Basic/DiagnosticParse.h"
#include "clang/Parse/Parser.h"
#include "clang/Parse/RAIIObjectsForParser.h"
#include "clang/Sema/Celta.h"
#include "clang/Sema/Scope.h"

using namespace clang;

Parser::DeclGroupPtrTy
Parser::ParseCeltaGeneric(ParsedAttributes &Attrs,
                           ParsedAttributes &DeclSpecAttrs,
                           ParsingDeclSpec *DS) {
  bool explicitList = Tok.is(tok::identifier) &&
                      Tok.getIdentifierInfo()->isStr("generic") &&
                      NextToken().is(tok::less);
  SmallVector<TypedefDecl *> Params;
  celta::Bounds bounds;
  if (!explicitList) {
    celta::implicitParameters(*this, Params, bounds);
    if (Params.empty())
      return ParseDeclarationOrFunctionDefinition(Attrs, DeclSpecAttrs, DS);
  }
  auto Start = explicitList ? ConsumeToken() : Tok.getLocation();
  auto &C = Actions.Context;
  DiagnosticErrorTrap errors(PP.getDiagnostics());
  auto fail = [&]() -> DeclGroupPtrTy {
    if (!errors.hasErrorOccurred())
      Diag(Start, PP.getDiagnostics().getCustomDiagID(
                      DiagnosticsEngine::Error, "invalid generic definition"));
    return nullptr;
  };
  ParseScope Parameters(this, Scope::DeclScope);
  auto &U = celta::unit(Actions);
  llvm::SaveAndRestore<celta::Bounds *> restore(U.active, &bounds);
  auto add = [&](IdentifierInfo *Id, SourceLocation Loc) {
    auto *T = celta::makeParameter(Actions, Id, Loc, Params.size());
    Actions.PushOnScopeChains(T, getCurScope(), false);
    Params.push_back(T);
    if (U.references && !Id->isStr("Self"))
      U.references->push_back(
          {Loc, Loc, Id->getName().str(), celta::Reference::TypeParameter});
  };
  SourceLocation open = Start, close = Start;
  if (explicitList)
    open = ConsumeToken();
  for (bool more = explicitList; more; more = TryConsumeToken(tok::comma)) {
    if (Tok.isNot(tok::identifier))
      return fail();
    if (Tok.getIdentifierInfo()->isStr("Self") ||
        llvm::any_of(Params, [&](TypedefDecl *P) {
          return P->getIdentifier() == Tok.getIdentifierInfo();
        })) {
      Diag(Tok, PP.getDiagnostics().getCustomDiagID(
                    DiagnosticsEngine::Error,
                    "duplicate or reserved generic parameter %0"))
          << Tok.getIdentifierInfo()->getName();
      SkipUntil(tok::greater, StopAtSemi);
      SkipUntil(tok::l_brace, tok::semi, StopBeforeMatch);
      if (TryConsumeToken(tok::l_brace))
        SkipUntil(tok::r_brace);
      else
        TryConsumeToken(tok::semi);
      return nullptr;
    }
    add(Tok.getIdentifierInfo(), Tok.getLocation());
    ConsumeToken();
    if (TryConsumeToken(tok::colon))
      do {
        celta::Path path(*this);
        path.consume(*this);
        if (path.empty() || Tok.is(tok::coloncolon))
          return fail();
        auto *id = path.name();
        auto loc = path.begin();
        if (U.isSized(path.spaces(), id)) {
          bounds.emplace_back(Params.back(), &U.sized);
          continue;
        }
        auto *space = U.contractSpace(path.spaces(), id);
        if (!space) {
          Diag(loc, PP.getDiagnostics().getCustomDiagID(
                        DiagnosticsEngine::Error, "unknown namespace %0"))
              << celta::Path::text(path.spaces());
          return nullptr;
        }
        if (!space->contracts.count(id)) {
          Diag(loc, PP.getDiagnostics().getCustomDiagID(
                        DiagnosticsEngine::Error, "unknown interface %0"))
              << id->getName();
          return nullptr;
        }
        U.interfaceUse(path.location(), space->contracts.at(id));
        bounds.emplace_back(Params.back(), &space->contracts.at(id));
      } while (TryConsumeToken(tok::amp));
  }
  if (explicitList && ParseCeltaGenericClose(open, close))
    return fail();
  celta::Family *F = nullptr;
  // The interface of an impl I for F<T>, and what the family says about it.
  celta::Interface *I = nullptr;
  celta::Conformance conformance;
  SourceLocation implLoc, bodyOpen;
  auto report = [&](SourceLocation loc, const auto &text) {
    return Diag(loc, PP.getDiagnostics().getCustomDiagID(
                         DiagnosticsEngine::Error, text));
  };
  auto skipImpl = [&]() -> DeclGroupPtrTy {
    SkipUntil(tok::l_brace, tok::semi, StopBeforeMatch);
    if (TryConsumeToken(tok::l_brace))
      SkipUntil(tok::r_brace);
    else
      TryConsumeToken(tok::semi);
    return nullptr;
  };
  if (explicitList && Tok.is(tok::identifier) &&
      Tok.getIdentifierInfo()->isStr("impl")) {
    implLoc = ConsumeToken();
    SmallVector<celta::Id, 4> prefix;
    auto qualified = [&]() -> celta::Id {
      celta::Path path(*this);
      path.consume(*this);
      if (path.empty() || Tok.is(tok::coloncolon))
        return nullptr;
      prefix = path.spaces();
      return path.name();
    };
    SourceLocation contractLoc;
    auto start = Tok.getLocation();
    auto *name = qualified();
    if (name && Tok.is(tok::kw_for)) {
      auto *space = U.contractSpace(prefix, name);
      if (U.isSized(prefix, name)) {
        report(start, "std::Sized is provided by the compiler");
        return skipImpl();
      }
      if (!space || !space->contracts.count(name)) {
        report(start, "unknown interface %0") << name->getName();
        return skipImpl();
      }
      I = &space->contracts.at(name);
      contractLoc = PrevTokLocation;
      ConsumeToken();
      start = Tok.getLocation();
      name = qualified();
    }
    auto *space = prefix.empty() ? U.current : U.space(prefix);
    while (I && prefix.empty() && space->parent &&
           !U.families.count({space, name}))
      space = space->parent;
    if (!name || (!prefix.empty() && !I) || !space ||
        !U.families.count({space, name})) {
      report(start, "expected a generic type");
      return skipImpl();
    }
    F = &U.families.at({space, name});
    if (I && F->arity != Params.size()) {
      report(start, "an implementation takes exactly the parameters of %0")
          << name->getName();
      return skipImpl();
    }
    if (F->arity > Params.size() || Tok.isNot(tok::less))
      return fail();
    ConsumeToken();
    for (auto *Param : ArrayRef(Params).take_front(F->arity)) {
      if (Param != Params.front() && !TryConsumeToken(tok::comma))
        return fail();
      if (Tok.isNot(tok::identifier) ||
          Tok.getIdentifierInfo() != Param->getIdentifier()) {
        if (!I)
          return fail();
        report(Tok.getLocation(),
               "an implementation repeats the parameters of its type in order");
        return skipImpl();
      }
      ConsumeToken();
    }
    if (Tok.isNot(tok::greater))
      return fail();
    ConsumeToken();
    bool promise = I && Tok.is(tok::semi);
    if (Tok.isNot(tok::l_brace) && !promise)
      return fail();
    if (I) {
      add(&C.Idents.get("Self"), Start);
      U.interfaceUse(contractLoc, *I, !promise);
      auto *known = F->conformance(I);
      auto same = [](auto &a, auto &b) {
        return a.second == b.second &&
               celta::parameterIndex(a.first) == celta::parameterIndex(b.first);
      };
      bool separate = known && U.separate.count(
                                   F->methods.lookup(I->methods.front().first));
      if (known && (promise ? !separate : known->defined)) {
        report(start, "duplicate implementation");
        return skipImpl();
      }
      if (known && !llvm::equal(known->bounds, bounds, same)) {
        report(start,
               "%0 for %1 does not repeat the interfaces of its declaration")
            << I->name << F->alias->getName();
        return skipImpl();
      }
      if (auto other = known ? QualType() : celta::overlap(U, *F, I);
          !other.isNull()) {
        report(start, "%0 already implements %1") << other << I->name;
        return skipImpl();
      }
      for (auto &[id, required] : I->methods)
        if (!known && celta::taken(U, *F, id)) {
          report(start, "ambiguous operation on context");
          return skipImpl();
        }
      conformance = {I, bounds, start, !promise};
      if (promise) {
        ConsumeToken();
        if (known)
          return nullptr;
        for (auto &[id, required] : I->methods) {
          auto *fn = celta::prototype(Actions, required, Params.back(), start);
          if (!fn)
            return nullptr;
          U.addFunction(fn, Params, bounds, SourceRange(Start, close));
          if (!celta::declareGeneric(Actions, fn, id, F))
            return nullptr;
          F->methods.try_emplace(id, fn);
        }
        F->conformances.push_back(conformance);
        return nullptr;
      }
    }
    bodyOpen = ConsumeBrace();
  }
  const size_t sharedParams = Params.size(), sharedBounds = bounds.size();
  llvm::DenseSet<celta::Id> given;
  SmallVector<celta::Generic *> defined;
  auto rejected = [&]() -> DeclGroupPtrTy {
    if (F)
      SkipUntil(tok::r_brace);
    return nullptr;
  };
  // Completion skips bodies, and a generic without one is a prototype.
  llvm::SaveAndRestore<bool> bodies(SkipFunctionBodies, false);
  llvm::SaveAndRestore<celta::Family *> self(U.selfFamily, F);
  do {
    // An empty body only lacks operations.
    if (I && Tok.is(tok::r_brace))
      break;
    llvm::SaveAndRestore<bool> op(U.parsingOperation, F != nullptr);
    llvm::SaveAndRestore<IdentifierInfo *> savedName(U.operationName, nullptr);
    ParsedAttributes OpAttrs(AttrFactory), OpDeclSpecAttrs(AttrFactory);
    auto &OpA = F ? OpAttrs : Attrs;
    auto &OpB = F ? OpDeclSpecAttrs : DeclSpecAttrs;
    while (MaybeParseCXX11Attributes(OpA) || MaybeParseGNUAttributes(OpB))
      ;
    ParseScope methodScope(this, Scope::DeclScope, F && !I);
    if (explicitList && !I) {
      Params.resize(sharedParams);
      bounds.resize(sharedBounds);
      celta::implicitParameters(*this, Params, bounds);
      if (F)
        add(&C.Idents.get("Self"), Start);
    }
    auto Group =
        ParseDeclarationOrFunctionDefinition(OpA, OpB, F ? nullptr : DS);
    if (!Group || errors.hasErrorOccurred())
      return fail();
    for (auto *D : Group.get()) {
      if (auto *Alias = dyn_cast<TypedefDecl>(D); Alias && !F) {
        auto *R = Alias->getUnderlyingType()->getAsRecordDecl();
        if (!R || !R->isCompleteDefinition())
          return fail();
        auto &Family = U.families[{U.current, Alias->getIdentifier()}];
        Family.bounds = bounds;
        if (U.current->name)
          U.current->members[Alias->getIdentifier()] = Alias;
        Family.record = R;
        Family.space = U.current;
        Family.alias = Alias;
        Family.start = Start;
        Family.arity = Params.size();
        U.recordFamilies[R] = &Family;
        Parameters.Exit();
        Actions.PushOnScopeChains(Alias, getCurScope(), false);
        return nullptr;
      }
    }
    if (!Group.get().isSingleDecl())
      return fail();
    auto *Fn = dyn_cast<FunctionDecl>(Group.get().getSingleDecl());
    if (!Fn || Fn->isInvalidDecl() || (!F && !Fn->getNumParams()))
      return fail();
    bool body = Fn->hasBody();
    if (body && !celta::checkEnums(Actions, Fn))
      return F ? (SkipUntil(tok::r_brace), nullptr) : nullptr;
    bool receiver = false;
    if (F) {
      auto first = Fn->getNumParams() ? Fn->getParamDecl(0)->getType() : C.VoidTy;
      auto pointsTo = [&](QualType T) {
        return first->isPointerType() && ASTContext::hasSameUnqualifiedType(
                                             first->getPointeeType(), T);
      };
      receiver = pointsTo(Params.back()->getUnderlyingType());
      // A pointer to the type by its own name is a receiver written by mistake.
      if (!receiver) {
        SmallVector<QualType> types;
        for (auto *param : ArrayRef(Params).take_front(F->arity))
          types.push_back(param->getUnderlyingType());
        auto own = celta::familyType(Actions, *F, types, Start);
        if (own.isNull())
          return rejected();
        if (I || pointsTo(own)) {
          report(Fn->getLocation(), "expected Self pointer as first parameter");
          return rejected();
        }
      }
    }
    U.addFunction(Fn, Params, bounds, SourceRange(Start, close));
    if (F && !receiver)
      U.typeFunctions.insert(Fn);
    if (!F) {
      auto known = U.generics.find(celta::spaceSymbol(U.current->context) +
                                   Fn->getName().str());
      auto *separate = known == U.generics.end() ? nullptr : &known->second;
      if (separate) {
        if (!celta::defineGeneric(Actions, *separate, Fn, body))
          return nullptr;
      } else if (!body) {
        if (!celta::declareGeneric(Actions, Fn, Fn->getIdentifier(), nullptr))
          return nullptr;
      }
      if (U.current->name) {
        U.current->members[Fn->getIdentifier()] = Fn;
        U.owners[Fn] = U.current;
      }
      Parameters.Exit();
      Actions.PushOnScopeChains(Fn, getCurScope(), false);
      if (separate && body)
        celta::checkGeneric(Actions, *separate);
      return nullptr;
    }
    auto *name = U.operationName;
    if (!name)
      return fail();
    U.methodUse(Fn->getLocation(), name, Fn);
    if (I) {
      auto *required = I->methods.lookup(name);
      auto *expected =
          required ? celta::prototype(Actions, required, Params.back(),
                                      Fn->getLocation())
                   : nullptr;
      if (!expected) {
        report(Fn->getLocation(), "operation is not in interface");
        return rejected();
      }
      if (!body) {
        report(Fn->getLocation(), "invalid operation declaration or body");
        return rejected();
      }
      if (!C.hasSameType(expected->getType(), Fn->getType())) {
        report(Fn->getLocation(),
               "signature mismatch for %0.%1: expected %2, got %3")
            << I->name << name->getName() << expected->getType()
            << Fn->getType();
        return rejected();
      }
      given.insert(name);
    } else if (llvm::any_of(F->conformances, [&](auto &c) {
                 return c.interface->methods.contains(name);
               })) {
      report(Fn->getLocation(), "ambiguous operation on context");
      return rejected();
    }
    if (auto *separate = U.separate.lookup(F->methods.lookup(name))) {
      if (!celta::defineGeneric(Actions, *separate, Fn, body))
        return rejected();
      if (body)
        defined.push_back(separate);
      continue;
    }
    if (!body && !F->methods.contains(name) &&
        !celta::declareGeneric(Actions, Fn, name, F))
      return rejected();
    if (Params.size() > F->arity + 1)
      U.deducedMethods[Fn] = name;
    if (!F->methods.try_emplace(name, Fn).second)
      return fail();
  } while (Tok.isNot(tok::r_brace) && Tok.isNot(tok::eof));
  if (Tok.isNot(tok::r_brace))
    return fail();
  auto bodyClose = ConsumeBrace();
  if (I) {
    SmallVector<celta::Id, 4> missing;
    for (auto &[id, required] : I->methods)
      if (!given.contains(id))
        missing.push_back(id);
    if (!missing.empty()) {
      report(conformance.location, "missing operation %0.%1")
          << I->name << missing.front()->getName();
      if (U.references)
        U.incomplete.push_back({implLoc, bodyOpen, bodyClose, I, missing});
      return nullptr;
    }
    if (auto *known = F->conformance(I))
      known->defined = true;
    else
      F->conformances.push_back(conformance);
  }
  for (auto *separate : defined)
    celta::checkGeneric(Actions, *separate);
  return nullptr;
}
