#include "CeltaParameters.h"
#include "clang/Basic/DiagnosticParse.h"
#include "clang/Parse/Parser.h"
#include "clang/Parse/RAIIObjectsForParser.h"
#include "clang/Sema/Celta.h"
#include "clang/Sema/Scope.h"

using namespace clang;

// Only Self* needs substitution. Check dependent layouts and attributes now,
// even when no caller ever selects the method.
static bool simpleReceiver(const FunctionDecl *fn) {
  if (fn->hasAttrs() || fn->getReturnType()->isInstantiationDependentType())
    return false;
  for (auto [i, param] : llvm::enumerate(fn->parameters())) {
    auto T = param->getType();
    if (param->hasAttrs() || T->isVariablyModifiedType() ||
        (i && T->isInstantiationDependentType()))
      return false;
  }
  return true;
}

Parser::DeclGroupPtrTy Parser::ParseCeltaContract() {
  bool defining = Tok.getIdentifierInfo()->isStr("interface");
  auto start = ConsumeToken();
  bool inherent = !defining && NextToken().is(tok::l_brace);
  auto &C = Actions.Context;
  auto &d = PP.getDiagnostics();
  bool inBody = false;
  auto fail = [&](StringRef text) -> DeclGroupPtrTy {
    Diag(start, d.getCustomDiagID(DiagnosticsEngine::Error, "%0")) << text;
    if (!inBody) {
      SkipUntil(tok::l_brace, tok::semi, StopBeforeMatch);
      if (!TryConsumeToken(tok::l_brace))
        return nullptr;
    }
    SkipUntil(tok::r_brace);
    return nullptr;
  };
  auto &U = celta::unit(Actions);
  auto *space = U.current;
  celta::Path path(*this);
  auto *id = path.name();
  auto memberLoc = path.location();
  if (!inherent)
    path.consume(*this);
  if (!defining && !inherent)
    space = Tok.is(tok::coloncolon) ? nullptr
                                    : U.contractSpace(path.spaces(), id);
  if (!space)
    return fail("unknown interface namespace");
  if (!inherent && U.isSized(path.spaces(), id))
    return fail("std::Sized is provided by the compiler");
  if (defining && space->contracts.count(id))
    return fail("duplicate interface");
  if (!defining && !inherent && !space->contracts.count(id))
    return fail("unknown interface");
  celta::Interface pending;
  pending.location = memberLoc;
  auto &I = defining || inherent ? pending : space->contracts.at(id);
  if (defining)
    I.name = space->path() + id->getName().str();
  RecordDecl *record = nullptr;
  QualType Self;
  bool promised = false;
  auto field = [&](celta::Id name) {
    auto *def = record ? record->getDefinition() : nullptr;
    auto *family = U.family(Self);
    return (def && !def->lookup(DeclarationName(name)).empty()) ||
           (family && llvm::any_of(family->conformances, [&](auto &c) {
              return c.interface->methods.contains(name);
            }));
  };
  auto mismatch = [&](FunctionDecl *found, FunctionDecl *expected,
                      celta::Id name) {
    Diag(found->getLocation(),
         d.getCustomDiagID(
             DiagnosticsEngine::Error,
             "%0 does not match its declaration: expected %1, got %2"))
        << name->getName() << expected->getType() << found->getType();
    Diag(expected->getLocation(),
         d.getCustomDiagID(DiagnosticsEngine::Note, "declared here"));
  };
  if (!defining) {
    if (!inherent && !TryConsumeToken(tok::kw_for))
      return fail("expected for after interface name");
    auto Ty = ParseTypeName();
    if (Ty.isInvalid())
      return fail("expected context type");
    celta::typeUse(Actions, Ty.get());
    Self = Sema::GetTypeFromParser(Ty.get()).getCanonicalType();
    record = Self->getAsRecordDecl();
    if (Self.hasQualifiers() ||
        !(record || (!inherent && Self->isScalarType())))
      return fail("expected unqualified context type");
    if (!inherent) {
      U.interfaceUse(memberLoc, I, Tok.is(tok::l_brace));
      auto *family = U.family(Self);
      if (family && family->conformance(&I)) {
        Diag(start, d.getCustomDiagID(DiagnosticsEngine::Error,
                                      "%0 already implements %1 for every %2"))
            << Self << I.name << family->alias->getName();
        Diag(family->conformance(&I)->location,
             d.getCustomDiagID(DiagnosticsEngine::Note, "declared here"));
        SkipUntil(tok::l_brace, tok::semi, StopBeforeMatch);
        if (TryConsumeToken(tok::l_brace))
          SkipUntil(tok::r_brace);
        else
          TryConsumeToken(tok::semi);
        return nullptr;
      }
      auto it = U.implements.find(celta::typeKey(Self));
      if (it != U.implements.end() && it->second.contains(&I)) {
        auto *first = U.operation(Self, I.methods.front().first);
        promised = first && first->isPublic() && !first->defined;
        if (!promised || Tok.isNot(tok::l_brace))
          if (!first || !first->isPublic() || Tok.isNot(tok::semi))
            return fail("duplicate implementation");
      }
    }
  }
  if (!defining && !inherent && Tok.is(tok::semi)) {
    ConsumeToken();
    auto &ops = U.operations[celta::typeKey(Self)];
    for (auto [name, required] : I.methods) {
      auto prior = ops.find(name);
      if (field(name) || (prior != ops.end() && prior->second.owner != &I)) {
        Diag(start, d.getCustomDiagID(DiagnosticsEngine::Error,
                                      "ambiguous operation on context"));
        return nullptr;
      }
      if (prior != ops.end())
        continue;
      celta::Operation op{required, nullptr, &I, start};
      if ((!record || !record->getIdentifier() || U.references ||
           !simpleReceiver(required)) &&
          !op.prototype(Actions, Self, name))
        return nullptr;
      ops.try_emplace(name, std::move(op));
    }
    U.implements[celta::typeKey(Self)].insert(&I);
    return nullptr;
  }
  if (Tok.isNot(tok::l_brace))
    return fail("expected interface or implementation body");
  ParseScope scope(this, Scope::DeclScope);
  auto open = ConsumeBrace();
  inBody = true;
  // Completion skips bodies, and an operation without one is an error.
  llvm::SaveAndRestore<bool> bodies(SkipFunctionBodies, false);
  llvm::SaveAndRestore<QualType> self(U.self, Self);
  auto *type = celta::makeParameter(Actions, &C.Idents.get("Self"), start, 0);
  Actions.PushOnScopeChains(type, getCurScope(), false);

  llvm::SmallMapVector<celta::Id, FunctionDecl *, 8> methods;
  unsigned prototypes = 0;
  SmallVector<celta::Generic *> defined;
  while (Tok.isNot(tok::r_brace) && Tok.isNot(tok::eof)) {
    llvm::SaveAndRestore<bool> op(U.parsingOperation, true);
    llvm::SaveAndRestore<IdentifierInfo *> savedName(U.operationName, nullptr);
    ParsedAttributes OpAttrs(AttrFactory), OpDeclSpecAttrs(AttrFactory);
    while (MaybeParseCXX11Attributes(OpAttrs) ||
           MaybeParseGNUAttributes(OpDeclSpecAttrs))
      ;
    SmallVector<TypedefDecl *> params;
    celta::Bounds bounds;
    if (inherent)
      celta::implicitParameters(*this, params, bounds);
    bool generic = !params.empty();
    ParseScope methodScope(this, Scope::DeclScope, generic);
    llvm::SaveAndRestore<celta::Bounds *> active(U.active, &bounds);
    if (generic) {
      auto *alias = TypedefDecl::Create(
          C, Actions.CurContext, start, start, type->getIdentifier(),
          C.getTrivialTypeSourceInfo(Self, start));
      Actions.PushOnScopeChains(alias, getCurScope(), false);
    } else {
      params.push_back(type);
    }
    auto Group = ParseDeclarationOrFunctionDefinition(OpAttrs, OpDeclSpecAttrs);
    if (!Group || !Group.get().isSingleDecl() || !U.operationName)
      return fail("expected one operation");
    auto *Fn = dyn_cast<FunctionDecl>(Group.get().getSingleDecl());
    auto *name = U.operationName;
    if (!Fn || Fn->isInvalidDecl() || Fn->isVariadic() ||
        (!inherent && !Fn->getNumParams()) ||
        (defining ? Fn->hasBody() : !inherent && !Fn->hasBody()))
      return fail("invalid operation declaration or body");
    auto pointsTo = [&](QualType T) {
      auto P = Fn->getNumParams() ? Fn->getParamDecl(0)->getType() : QualType();
      return !P.isNull() && P->isPointerType() &&
             ASTContext::hasSameUnqualifiedType(P->getPointeeType(), T);
    };
    bool receiver = pointsTo(generic ? Self : type->getUnderlyingType());
    // A pointer to the type by its own name is a receiver written by mistake.
    if (!receiver && (!inherent || pointsTo(Self)))
      return fail("expected Self pointer as first parameter");
    U.addFunction(Fn, params, bounds, SourceRange(start, Tok.getLocation()));
    if (!receiver)
      U.typeFunctions.insert(Fn);
    U.methodUse(Fn->getLocation(), name, Fn);
    if (defining) {
      if (!I.methods.insert({name, Fn}).second)
        return fail("duplicate interface operation");
      continue;
    }
    auto *prior = U.operation(Self, name);
    if (generic) {
      if (field(name) || methods.contains(name) ||
          (prior && !U.deducedMethods.contains(prior->pattern)))
        return fail("ambiguous operation on context");
      U.deducedMethods[Fn] = name;
      ++prototypes;
      if (prior) {
        auto *decl = U.separate.lookup(prior->pattern);
        if (!decl)
          return fail("ambiguous operation on context");
        if (!celta::defineGeneric(Actions, *decl, Fn, Fn->hasBody())) {
          SkipUntil(tok::r_brace);
          return nullptr;
        }
        if (Fn->hasBody())
          defined.push_back(decl);
      } else {
        if (!Fn->hasBody() &&
            !celta::declareGeneric(Actions, Fn, name, nullptr, Self))
          return fail("invalid operation declaration");
        U.operations[celta::typeKey(Self)].try_emplace(
            name, celta::Operation{Fn, nullptr, nullptr, Fn->getLocation(),
                                   Fn->hasBody()});
      }
      continue;
    }
    auto actual = celta::operationType(Actions, Fn, Self, Fn->getLocation());
    if (!inherent) {
      auto *required = I.methods.lookup(name);
      if (!required)
        return fail("operation is not in interface");
      auto expected = celta::operationType(Actions, required, Self,
                                           required->getLocation());
      if (expected.isNull() || actual.isNull() ||
          !C.hasSameType(actual, expected)) {
        Diag(Fn->getLocation(),
             d.getCustomDiagID(
                 DiagnosticsEngine::Error,
                 "signature mismatch for %0.%1: expected %2, got %3"))
            << I.name << name->getName() << expected << actual;
        SkipUntil(tok::r_brace);
        return nullptr;
      }
    }
    if (field(name) || methods.contains(name) ||
        (prior && (!prior->isPublic() || (Fn->hasBody() && prior->defined) ||
                   prior->owner != (inherent ? nullptr : &I))))
      return fail("ambiguous operation on context");
    if (prior && !prior->prototype(Actions, Self, name)) {
      SkipUntil(tok::r_brace);
      return nullptr;
    }
    if (prior && !C.hasSameType(actual, prior->external->getType())) {
      auto *found = celta::declareOperation(Actions, Fn, Self, start, name);
      if (found)
        mismatch(found, prior->external, name);
      SkipUntil(tok::r_brace);
      return nullptr;
    }
    if (Fn->hasBody()) {
      methods.insert({name, Fn});
      continue;
    }
    ++prototypes;
    if (prior)
      continue;
    auto *external = celta::declareOperation(Actions, Fn, Self, start, name);
    if (!external)
      return fail("invalid operation declaration or body");
    U.operations[celta::typeKey(Self)].try_emplace(
        name, celta::Operation{Fn, external, nullptr, Fn->getLocation()});
  }
  if (Tok.isNot(tok::r_brace) ||
      (inherent ? methods.empty() && !prototypes : I.methods.empty()))
    return fail("expected nonempty interface");
  auto close = ConsumeBrace();
  if (defining) {
    auto entry = space->contracts.emplace(id, std::move(pending));
    U.interfaceUse(memberLoc, entry.first->second);
  } else {
    for (auto [name, fn] : I.methods)
      if (!methods.contains(name)) {
        if (U.references) {
          U.incomplete.push_back({start, open, close, &I, {}});
          auto &impl = U.incomplete.back();
          for (auto [id, op] : I.methods)
            if (!methods.contains(id))
              impl.missing.push_back(id);
        }
        Diag(start, d.getCustomDiagID(DiagnosticsEngine::Error,
                                      "missing operation %0.%1"))
            << I.name << name->getName();
        return nullptr;
      }
    DiagnosticErrorTrap errors(d);
    SmallVector<celta::Id> added;
    for (auto [name, G] : methods) {
      auto [it, fresh] = U.operations[celta::typeKey(Self)].try_emplace(
          name, celta::Operation{G, nullptr, inherent ? nullptr : &I});
      if (fresh)
        added.push_back(name);
      else
        it->second.pattern = G;
      U.definitions.push_back({it->second.declared, G->getLocation()});
      it->second.defined = true;
    }
    for (auto [name, G] : methods) {
      auto *spec =
          celta::declareInstance(Actions, G, ArrayRef<QualType>(Self), start);
      auto *external = U.operation(Self, name)->external;
      auto symbol = external ? celta::operationSymbol(U, Self, name)
                             : ("celta_" + name->getName()).str();
      if (!celta::instantiateBody(Actions, spec, start, symbol, external) ||
          errors.hasErrorOccurred()) {
        for (auto key : added)
          U.operations[celta::typeKey(Self)].erase(key);
        return nullptr;
      }
    }
    for (auto *decl : defined)
      celta::checkGeneric(Actions, *decl);
    if (!inherent)
      U.implements[celta::typeKey(Self)].insert(&I);
  }
  return nullptr;
}
