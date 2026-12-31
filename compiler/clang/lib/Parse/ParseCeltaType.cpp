#include "CeltaParameters.h"
#include "clang/Basic/DiagnosticParse.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Parse/Parser.h"
#include "clang/Parse/RAIIObjectsForParser.h"
#include "clang/Sema/Celta.h"
#include "clang/Sema/Scope.h"

using namespace clang;

bool Parser::areTokensAdjacent(const Token &First, const Token &Second) {
  SourceManager &SM = PP.getSourceManager();
  SourceLocation FirstLoc = SM.getSpellingLoc(First.getLocation());
  SourceLocation FirstEnd = FirstLoc.getLocWithOffset(First.getLength());
  return FirstEnd == SM.getSpellingLoc(Second.getLocation());
}

bool Parser::ParseCeltaGenericClose(SourceLocation LAngleLoc,
                                    SourceLocation &RAngleLoc) {
  // What will be left once we've consumed the '>'.
  tok::TokenKind RemainingToken;
  bool MergeWithNextToken = false;

  switch (Tok.getKind()) {
  default:
    Diag(getEndOfPreviousToken(), diag::err_expected) << tok::greater;
    Diag(LAngleLoc, diag::note_matching) << tok::less;
    return true;

  case tok::greater:
    RAngleLoc = ConsumeToken();
    return false;

  case tok::greatergreater:
    RemainingToken = tok::greater;
    break;

  case tok::greatergreatergreater:
    RemainingToken = tok::greatergreater;
    break;

  case tok::greaterequal:
    RemainingToken = tok::equal;
    // A following '=' can complete the '==' after a generic argument list.
    if (NextToken().is(tok::equal) &&
        areTokensAdjacent(Tok, NextToken())) {
      RemainingToken = tok::equalequal;
      MergeWithNextToken = true;
    }
    break;

  case tok::greatergreaterequal:
    RemainingToken = tok::greaterequal;
    break;
  }

  SourceLocation TokLoc = Tok.getLocation();
  Token Next = NextToken();

  // Whether splitting the current token after the '>' would undesirably result
  // in the remaining token pasting with the token after it. This excludes the
  // MergeWithNextToken cases, which we've already handled.
  bool PreventMergeWithNextToken =
      (RemainingToken == tok::greater ||
       RemainingToken == tok::greatergreater) &&
      (Next.isOneOf(tok::greater, tok::greatergreater,
                    tok::greatergreatergreater, tok::equal, tok::greaterequal,
                    tok::greatergreaterequal, tok::equalequal)) &&
      areTokensAdjacent(Tok, Next);

  // Find the "length" of the resulting '>' token. This is not always 1, as it
  // can contain escaped newlines.
  unsigned GreaterLength = Lexer::getTokenPrefixLength(
      TokLoc, 1, PP.getSourceManager(), getLangOpts());

  // Annotate the source buffer to indicate that we split the token after the
  // '>'. This allows us to properly find the end of, and extract the spelling
  // of, the '>' token later.
  RAngleLoc = PP.SplitToken(TokLoc, GreaterLength);

  // Strip the initial '>' from the token.
  bool CachingTokens = PP.IsPreviousCachedToken(Tok);

  Token Greater = Tok;
  Greater.setLocation(RAngleLoc);
  Greater.setKind(tok::greater);
  Greater.setLength(GreaterLength);

  unsigned OldLength = Tok.getLength();
  if (MergeWithNextToken) {
    ConsumeToken();
    OldLength += Tok.getLength();
  }

  Tok.setKind(RemainingToken);
  Tok.setLength(OldLength - GreaterLength);

  // Split the second token if lexing it normally would lex a different token
  // (eg, the fifth token in 'A<B>>>' should re-lex as '>', not '>>').
  SourceLocation AfterGreaterLoc = TokLoc.getLocWithOffset(GreaterLength);
  if (PreventMergeWithNextToken)
    AfterGreaterLoc = PP.SplitToken(AfterGreaterLoc, Tok.getLength());
  Tok.setLocation(AfterGreaterLoc);

  // Update the token cache to match what we just did if necessary.
  if (CachingTokens) {
    // If the previous cached token is being merged, delete it.
    if (MergeWithNextToken)
      PP.ReplacePreviousCachedToken({});

    PP.ReplacePreviousCachedToken({Greater, Tok});
  }
  PrevTokLocation = RAngleLoc;
  return false;
}

void Parser::AnnotateCeltaQualifiedType() {
  auto &U = celta::unit(Actions);
  if (Tok.is(tok::identifier) && U.active)
    for (auto [param, contract] : *U.active)
      if (param->isImplicit() && param->getLocation() == Tok.getLocation()) {
        auto start = Tok.getLocation();
        celta::Path(*this).consumeSpaces(*this);
        Tok.setKind(tok::annot_typename);
        Tok.setAnnotationEndLoc(Tok.getLocation());
        Tok.setLocation(start);
        setTypeAnnotation(Tok, ParsedType::make(param->getUnderlyingType()));
        return;
      }
  if (Tok.is(tok::identifier) && Actions.CurContext->isFileContext() &&
      !U.parsingOperation &&
      NextToken().isOneOf(tok::identifier, tok::coloncolon)) {
    celta::Path path(*this);
    auto name = GetLookAheadToken(path.tokens());
    if (name.is(tok::identifier) &&
        GetLookAheadToken(path.tokens() + 1).is(tok::l_paren))
      if (auto *I = celta::visibleInterface(*this, path)) {
        U.interfaceUse(path.location(), *I);
        auto key = celta::spaceSymbol(U.current->context) +
                   name.getIdentifierInfo()->getName().str();
        auto T = celta::resultType(Actions, *I, key, path.begin());
        path.consumeSpaces(*this);
        Tok.setKind(tok::annot_typename);
        Tok.setAnnotationEndLoc(Tok.getLocation());
        Tok.setLocation(path.begin());
        setTypeAnnotation(Tok, ParsedType::make(T));
        return;
      }
  }
  if (Tok.isNot(tok::identifier) || NextToken().isNot(tok::coloncolon))
    return;
  celta::Path path(*this);
  if (!path.qualified())
    return;
  if (auto *space = U.space(path.spaces()))
    if (auto *A = dyn_cast_or_null<TypedefDecl>(space->member(path.name()))) {
      auto start = path.begin();
      path.consumeSpaces(*this);
      if (auto *refs = celta::unit(Actions).references)
        refs->push_back({Tok.getLocation(), A->getLocation(),
                         A->getQualifiedNameAsString(), celta::Reference::Type, A});
      Tok.setKind(tok::annot_typename);
      Tok.setAnnotationEndLoc(Tok.getLocation());
      Tok.setLocation(start);
      setTypeAnnotation(Tok,
                        ParsedType::make(Actions.Context.getTypedefType(
                            ElaboratedTypeKeyword::None, std::nullopt, A)));
    }
}

bool Parser::ParseCeltaTag(DeclSpec &DS, DeclSpec::TST Kind,
                            SourceLocation Start, ParsedAttributes &Attrs) {
  if (Tok.isNot(tok::identifier) || NextToken().isNot(tok::coloncolon))
    return false;
  ProhibitAttributes(Attrs);
  celta::Path path(*this);
  path.consume(*this);
  auto error = [&](SourceLocation loc, const auto &text) {
    return Diag(loc, PP.getDiagnostics().getCustomDiagID(
                         DiagnosticsEngine::Error, text));
  };
  auto name = celta::Path::text(path.all());
  auto policy = Actions.getPrintingPolicy();
  auto *keyword = DeclSpec::getSpecifierName(Kind, policy);
  celta::Space *space = nullptr;
  TagDecl *tag = nullptr;
  if (TryConsumeToken(tok::coloncolon))
    Diag(Tok, diag::err_expected) << tok::identifier;
  else if (!(space = celta::unit(Actions).space(path.spaces())))
    error(path.begin(), "unknown namespace %0")
        << celta::Path::text(path.spaces());
  else if (!(tag = space->tags.lookup(path.name())))
    error(path.location(), "unknown %0 %1") << keyword << name;
  else if (tag->getKindName() != keyword)
    error(path.location(), "%0 is not a %1") << name << keyword;
  else if (Tok.is(tok::l_brace))
    error(path.location(), "define %0 inside a block of its namespace") << name;
  else {
    const char *previous = nullptr;
    unsigned id;
    DS.SetRangeEnd(path.location());
    if (DS.SetTypeSpecType(Kind, Start, path.location(), previous, id, tag,
                           false, policy))
      Diag(Start, id) << previous;
    return true;
  }
  DS.SetTypeSpecError();
  if (TryConsumeToken(tok::l_brace))
    SkipUntil(tok::r_brace);
  return true;
}

TypeResult Parser::ParseCeltaType(ParsedType TypeRep, SourceLocation Loc,
                                   SourceLocation &End) {
  if (!TypeRep)
    return TypeResult();
  auto *Family = celta::unit(Actions).recordFamilies.lookup(
      Sema::GetTypeFromParser(TypeRep)->getAsRecordDecl());
  if (!Family)
    return TypeResult();
  auto &F = *Family;
  ConsumeAnyToken();
  SourceLocation open, close;
  if (!TryConsumeToken(tok::less, open)) {
    Diag(Tok, diag::err_expected) << tok::less;
    return TypeError();
  }
  SmallVector<QualType> types;
  do {
    auto Arg = ParseTypeName();
    if (Arg.isInvalid()) {
      return TypeError();
    }
    celta::typeUse(Actions, Arg.get());
    types.push_back(Sema::GetTypeFromParser(Arg.get()));
  } while (TryConsumeToken(tok::comma));
  if (ParseCeltaGenericClose(open, close)) {
    return TypeError();
  }
  if (types.size() != F.arity) {
    Diag(Loc,
         PP.getDiagnostics().getCustomDiagID(
             DiagnosticsEngine::Error, "wrong number of generic arguments"));
    return TypeError();
  }
  auto type = celta::familyType(Actions, F, types, Loc);
  if (type.isNull())
    return TypeError();
  End = close;
  return ParsedType::make(type);
}
