#include "CeltaParameters.h"
#include "clang/Basic/DiagnosticParse.h"
#include "clang/Parse/Parser.h"
#include "clang/Parse/RAIIObjectsForParser.h"
#include "clang/Sema/Celta.h"
#include "clang/Sema/Scope.h"

using namespace clang;

TypeDecl *Parser::CeltaOwnerType(bool &Instance) {
  celta::Path path(*this);
  Instance = GetLookAheadToken(path.tokens()).is(tok::less);
  if (!Instance)
    return celta::ownerType(Actions, path.spaces());
  auto &U = celta::unit(Actions);
  auto *type =
      dyn_cast_or_null<TypedefDecl>(celta::ownerType(Actions, path.all()));
  if (type && U.recordFamilies.count(
                  type->getUnderlyingType()->getAsRecordDecl())) {
    // Find the :: after the arguments.
    unsigned nested = 0;
    int angles = 0;
    for (unsigned i = path.tokens();; ++i) {
      auto &token = GetLookAheadToken(i);
      if (token.isOneOf(tok::eof, tok::semi, tok::l_brace, tok::r_brace))
        break;
      if (token.isOneOf(tok::l_paren, tok::l_square))
        ++nested;
      else if (token.isOneOf(tok::r_paren, tok::r_square)) {
        if (!nested--)
          break;
      } else if (nested)
        continue;
      else if (token.is(tok::less))
        ++angles;
      else if (token.isOneOf(tok::greater, tok::greatergreater)) {
        angles -= token.is(tok::greater) ? 1 : 2;
        if (angles <= 0) {
          if (!angles && GetLookAheadToken(i + 1).is(tok::coloncolon))
            return type;
          break;
        }
      }
    }
  }
  // a::Type::f < b compares.
  Instance = false;
  return celta::ownerType(Actions, path.spaces());
}

bool Parser::IsCeltaTypeFunction() {
  bool instance;
  return getLangOpts().Celta && Tok.is(tok::identifier) &&
         NextToken().isOneOf(tok::coloncolon, tok::less) &&
         CeltaOwnerType(instance);
}

ExprResult Parser::ParseCeltaTypeFunction(TypeDecl *Owner, bool Instance) {
  auto error = [&](SourceLocation loc, const auto &text) {
    return Diag(loc, PP.getDiagnostics().getCustomDiagID(
                         DiagnosticsEngine::Error, text));
  };
  celta::Path path(*this);
  auto loc = path.location();
  if (Instance) {
    path.consumeSpaces(*this);
  } else {
    // Leave the parser on the last ::.
    for (unsigned i = 2; i < path.tokens(); ++i)
      loc = ConsumeToken();
  }
  bool isParameter = celta::isTypeParameter(Owner);
  auto T = isParameter ? cast<TypedefDecl>(Owner)->getUnderlyingType()
                       : Actions.Context.getTypeDeclType(Owner);
  if (auto *refs = celta::unit(Actions).references; refs && !isParameter)
    refs->push_back({loc, Owner->getLocation(),
                     Owner->getQualifiedNameAsString(), celta::Reference::Type,
                     Owner});
  if (Instance) {
    SourceLocation end;
    auto made = ParseCeltaType(ParsedType::make(T), loc, end);
    if (made.isInvalid())
      return ExprError();
    T = Sema::GetTypeFromParser(made.get());
  }
  ConsumeToken();
  if (Tok.isNot(tok::identifier)) {
    Diag(Tok, diag::err_expected) << tok::identifier;
    return ExprError();
  }
  auto *id = Tok.getIdentifierInfo();
  auto name = ConsumeToken();
  if (isParameter && !Owner->getIdentifier()->isStr("Self")) {
    error(name, "the functions of generic parameter %0 are not known here")
        << Owner->getName();
    return ExprError();
  }
  if (celta::unit(Actions).recordFamilies.count(T->getAsRecordDecl())) {
    error(loc, "%0 needs its generic arguments before ::") << Owner->getName();
    return ExprError();
  }
  if (!T->isDependentType())
    T = T.getCanonicalType();
  return celta::bindTypeFunction(Actions, T, id, name);
}

ExprResult Parser::ParseCeltaQualifiedName() {
  bool instance;
  if (auto *owner = CeltaOwnerType(instance))
    return ParseCeltaTypeFunction(owner, instance);
  celta::Path path(*this);
  path.consume(*this);
  if (TryConsumeToken(tok::coloncolon)) {
    Diag(Tok, diag::err_expected) << tok::identifier;
    return ExprError();
  }
  auto start = path.begin(), loc = path.location();
  auto *id = path.name();
  auto prefix = celta::Path::text(path.spaces());
  auto *space = celta::unit(Actions).space(path.spaces());
  if (!space) {
    Diag(start, PP.getDiagnostics().getCustomDiagID(DiagnosticsEngine::Error,
                                                    "unknown namespace %0"))
        << prefix;
    return ExprError();
  }
  auto *member = space->member(id);
  if (!member) {
    Diag(loc, PP.getDiagnostics().getCustomDiagID(DiagnosticsEngine::Error,
                                                  "unknown member %0::%1"))
        << prefix << id->getName();
    return ExprError();
  }
  if (auto *constant = dyn_cast<EnumConstantDecl>(member)) {
    return Actions.BuildDeclRefExpr(constant, constant->getType(), VK_PRValue,
                                    loc);
  }
  auto *value = dyn_cast<ValueDecl>(member);
  if (!value) {
    Diag(loc, PP.getDiagnostics().getCustomDiagID(
                  DiagnosticsEngine::Error,
                  "%0::%1 is not a function or variable"))
        << prefix << id->getName();
    return ExprError();
  }
  return Actions.BuildDeclRefExpr(value, value->getType(), VK_LValue, loc);
}

ExprResult Parser::ParseCeltaMethod(Expr *Base, bool Arrow,
                                     SourceLocation OpLoc,
                                     const UnqualifiedId &Name,
                                     Expr *&Receiver) {
  auto &U = celta::unit(Actions);
  auto dispatched = Tok.is(tok::l_paren)
                        ? celta::dispatches(Actions, Base, Arrow, Name.Identifier)
                        : 0;
  bool callable = U.callable && U.callable == ParenCount &&
                  Tok.isOneOf(tok::comma, tok::r_paren);
  if (U.active) {
    auto T = Base->getType();
    if (Arrow || T->isPointerType())
      T = T->getPointeeType();
    if (!T.isNull())
      if (auto *param = celta::parameter(T)) {
        bool hasBounds = false;
        bool allowed = dispatched;
        for (auto [p, iface] : *U.active) {
          if (p == param->getDecl()) {
            hasBounds = true;
            if (auto *method = iface->methods.lookup(Name.Identifier)) {
              U.methodUse(Name.getBeginLoc(), Name.Identifier, method);
              allowed = true;
            }
          }
        }
        if (hasBounds && (!allowed || !(callable || Tok.is(tok::l_paren)))) {
          Diag(Name.getBeginLoc(),
               PP.getDiagnostics().getCustomDiagID(
                   DiagnosticsEngine::Error,
                   "%0 is not an operation of the declared interfaces"))
              << Name.Identifier->getName();
          return ExprError();
        }
      }
  }
  if (dispatched)
    return ParseCeltaDispatch(Base, Arrow, OpLoc, Name, dispatched - 1);
  if (callable && celta::hasMethod(Actions, Base, Arrow, Name.Identifier))
    return celta::unboundMethod(Actions, Base, Arrow, OpLoc, Name.Identifier,
                                 Name.getBeginLoc());
  if (Tok.isNot(tok::l_paren))
    return ExprResult();
  return celta::bindMethod(Actions, getCurScope(), Base, Arrow, OpLoc,
                            Name.Identifier, Name.getBeginLoc(), Receiver);
}

// A generic is not a function until something chooses its types.
ExprResult Parser::CheckCeltaValue(Expr *E) {
  auto *ref = dyn_cast<DeclRefExpr>(E);
  if (!ref || !celta::genericCallee(Actions, ref) ||
      (celta::unit(Actions).callable &&
       celta::unit(Actions).callable == ParenCount &&
       Tok.isOneOf(tok::comma, tok::r_paren)))
    return E;
  Diag(E->getExprLoc(),
       PP.getDiagnostics().getCustomDiagID(
           DiagnosticsEngine::Error,
           "generic %0 has no address, call it to choose its types"))
      << ref->getDecl();
  // The editor still finds the name in the tree.
  return Actions.CreateRecoveryExpr(E->getBeginLoc(), E->getEndLoc(), E);
}

ExprResult Parser::ParseCeltaDispatch(Expr *Base, bool Arrow,
                                       SourceLocation OpLoc,
                                       const UnqualifiedId &Name,
                                       unsigned Position) {
  auto &U = celta::unit(Actions);
  BalancedDelimiterTracker Parens(*this, tok::l_paren);
  Parens.consumeOpen();
  ExprVector Args;
  bool failed = false;
  if (Tok.isNot(tok::r_paren)) {
    llvm::SaveAndRestore<unsigned> outer(U.callable, 0);
    failed = ParseExpressionList(Args, [&, next = 0u]() mutable {
      U.callable = next++ == Position ? ParenCount : 0;
    });
  }
  if (failed) {
    SkipUntil(tok::r_paren, StopAtSemi);
    return ExprError();
  }
  auto end = Tok.getLocation();
  if (Parens.consumeClose())
    return ExprError();
  auto *id = Name.Identifier;
  auto loc = Name.getBeginLoc();
  // A generic body waits for its types, even if this call does not need them.
  if (U.active)
    return CallExpr::Create(
        Actions.Context,
        celta::unboundMethod(Actions, Base, Arrow, OpLoc, id, loc), Args,
        Actions.Context.DependentTy, VK_PRValue, end, FPOptionsOverride());
  return celta::dispatch(Actions, Base, Arrow, OpLoc, id, loc, Args, end);
}
