#include "CeltaParameters.h"
#include "clang/Basic/DiagnosticParse.h"
#include "clang/Parse/Parser.h"
#include "clang/Parse/RAIIObjectsForParser.h"
#include "clang/Sema/Celta.h"
#include "clang/Sema/Scope.h"

using namespace clang;

Parser::DeclGroupPtrTy Parser::ParseCeltaNamespace() {
  auto loc = ConsumeToken();
  celta::Path path(*this);
  path.consume(*this);
  auto &U = celta::unit(Actions);
  if (Tok.isNot(tok::l_brace)) {
    Diag(Tok, diag::err_expected) << tok::l_brace;
    if (SkipUntil(tok::l_brace, StopAtSemi))
      SkipUntil(tok::r_brace);
    return nullptr;
  }
  ConsumeBrace();
  llvm::SaveAndRestore<celta::Space *> restore(U.current, U.current);
  // namespace a::b { … } opens a and then b.
  SmallVector<std::unique_ptr<ParseScope>> opened;
  for (auto *id : path.all()) {
    // Type::f would be ambiguous.
    for (auto *D : Actions.CurContext->lookup(id))
      if (isa<TypedefDecl>(D)) {
        Diag(path.location(), diag::err_redefinition_different_kind) << id;
        Diag(D->getLocation(), diag::note_previous_definition);
        break;
      }
    auto &space = U.current->open(id);
    U.current = &space;
    opened.push_back(std::make_unique<ParseScope>(this, Scope::DeclScope));
    if (!space.context)
      space.context = NamespaceDecl::Create(
          Actions.Context, Actions.CurContext, false, loc, path.location(),
          const_cast<IdentifierInfo *>(id), nullptr, false);
    Actions.PushDeclContext(getCurScope(), space.context);
    for (auto [name, member] : space.members)
      Actions.PushOnScopeChains(member, getCurScope(), false);
    for (auto [name, tag] : space.tags)
      Actions.PushOnScopeChains(tag, getCurScope(), false);
  }
  auto &N = *U.current;
  SmallVector<Decl *> group;
  // C publica también las etiquetas y constantes anidadas en una estructura.
  auto addTag = [&](auto &self, TagDecl *tag) -> void {
    if (tag->getIdentifier())
      N.tags[tag->getIdentifier()] = tag;
    for (auto *D : tag->decls())
      if (auto *constant = dyn_cast<EnumConstantDecl>(D))
        N.members[constant->getIdentifier()] = constant;
      else if (auto *nested = dyn_cast<TagDecl>(D))
        self(self, nested);
  };
  while (Tok.isNot(tok::r_brace) && Tok.isNot(tok::eof)) {
    ParsedAttributes A(AttrFactory), B(AttrFactory);
    while (MaybeParseCXX11Attributes(A) || MaybeParseGNUAttributes(B))
      ;
    auto item = ParseExternalDeclaration(A, B);
    if (!item)
      continue;
    for (auto *D : item.get()) {
      group.push_back(D);
      // An inner namespace has already published its own.
      if (D->getLexicalDeclContext() != N.context)
        continue;
      if (auto *tag = dyn_cast<TagDecl>(D))
        addTag(addTag, tag);
      auto *member = dyn_cast<NamedDecl>(D);
      if (!member || !member->getIdentifier() || member->isInvalidDecl())
        continue;
      if (isa<FunctionDecl, VarDecl>(D))
        D->addAttr(AsmLabelAttr::CreateImplicit(
            Actions.Context, N.symbol(member->getIdentifier())));
      else if (!isa<TypedefDecl>(D))
        continue;
      N.members[member->getIdentifier()] = member;
    }
  }
  while (!opened.empty()) {
    Actions.PopDeclContext();
    opened.pop_back();
  }
  if (Tok.is(tok::r_brace))
    ConsumeBrace();
  else
    Diag(loc, diag::err_expected) << tok::r_brace;
  if (group.empty())
    return nullptr;
  return DeclGroupPtrTy::make(
      DeclGroupRef::Create(Actions.Context, group.data(), group.size()));
}
