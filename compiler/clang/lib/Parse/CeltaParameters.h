#pragma once

#include "clang/Parse/Parser.h"
#include "clang/Sema/Celta.h"
#include "llvm/ADT/StringExtras.h"

namespace celta {
// A name with the spaces written before it, as in a::b::name.
class Path {
  SmallVector<Token, 4> names;

public:
  explicit Path(Parser &P, unsigned at = 0) {
    for (;; at += 2) {
      auto token = P.GetLookAheadToken(at);
      if (token.isNot(tok::identifier))
        return;
      names.push_back(token);
      if (P.GetLookAheadToken(at + 1).isNot(tok::coloncolon))
        return;
    }
  }
  bool empty() const { return names.empty(); }
  bool qualified() const { return names.size() > 1; }
  unsigned tokens() const { return empty() ? 0 : 2 * names.size() - 1; }
  Id name() const { return names.back().getIdentifierInfo(); }
  SourceLocation begin() const { return names.front().getLocation(); }
  SourceLocation location() const { return names.back().getLocation(); }
  SmallVector<Id, 4> all() const {
    SmallVector<Id, 4> ids;
    for (auto &token : names)
      ids.push_back(token.getIdentifierInfo());
    return ids;
  }
  SmallVector<Id, 4> spaces() const {
    auto ids = all();
    ids.pop_back();
    return ids;
  }
  static std::string text(ArrayRef<Id> ids) {
    return llvm::join(
        llvm::map_range(ids, [](Id id) { return id->getName(); }), "::");
  }
  void consume(Parser &P) const {
    for (unsigned i = 0; i < tokens(); ++i)
      P.ConsumeToken();
  }
  // Leaves the parser on the name.
  void consumeSpaces(Parser &P) const {
    for (unsigned i = 1; i < tokens(); ++i)
      P.ConsumeToken();
  }
};

inline Interface *visibleInterface(Parser &P, const Path &path) {
  auto &S = P.getActions();
  auto *id = path.name();
  auto *space = unit(S).contractSpace(path.spaces(), id);
  if (!space || !space->contracts.count(id))
    return nullptr;
  if (path.qualified()
          ? isa_and_nonnull<TypedefNameDecl>(space->member(id))
          : bool(S.getTypeName(*id, path.begin(), P.getCurScope())))
    return nullptr;
  return &space->contracts.at(id);
}

// Determine the type parameters before entering the declaration scope.
// Self follows all deduced arguments, even when methods share an impl.
inline void implicitParameters(Parser &P, SmallVectorImpl<TypedefDecl *> &params,
                               Bounds &bounds) {
  auto &S = P.getActions();
  auto &U = unit(S);
  if (U.global.contracts.empty() && U.global.children.empty())
    return;
  auto token = [&](unsigned i) { return P.GetLookAheadToken(i); };
  unsigned i = 0;
  for (;; ++i) {
    auto t = token(i);
    if (t.isOneOf(tok::eof, tok::semi, tok::equal, tok::l_brace, tok::r_brace,
                  tok::kw_typedef) ||
        t.isAnnotation())
      return;
    if (t.is(tok::identifier) && token(i + 1).is(tok::l_paren)) {
      i += 2;
      break;
    }
  }
  unsigned depth = 0, angles = 0;
  bool first = true;
  for (;; ++i) {
    auto t = token(i);
    if (t.isOneOf(tok::eof, tok::semi, tok::l_brace, tok::r_brace))
      return;
    if (t.is(tok::l_paren))
      first = false;
    if (t.isOneOf(tok::l_paren, tok::l_square))
      ++depth;
    if (t.isOneOf(tok::r_paren, tok::r_square)) {
      if (!depth)
        return;
      --depth;
      continue;
    }
    if (depth)
      continue;
    if (t.is(tok::less))
      ++angles;
    if (angles) {
      if (t.is(tok::greater))
        --angles;
      else if (t.is(tok::greatergreater))
        angles = angles > 1 ? angles - 2 : 0;
      continue;
    }
    if (t.is(tok::comma)) {
      first = true;
      continue;
    }
    if (!first || t.isOneOf(tok::kw_const, tok::kw_volatile, tok::kw_register))
      continue;
    first = false;
    if (t.isNot(tok::identifier))
      continue;
    Path path(P, i);
    i += path.tokens() - 1;
    auto loc = path.begin();
    auto *contract = visibleInterface(P, path);
    if (!contract)
      continue;
    auto &I = *contract;
    auto *param = makeParameter(S, &S.Context.Idents.get(I.name), loc,
                                params.size());
    param->setImplicit();
    params.push_back(param);
    bounds.emplace_back(param, &I);
    U.interfaceUse(path.location(), I);
  }
}
} // namespace celta
