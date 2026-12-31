#pragma once

#include "clang/Format/Format.h"
#include "clang/Lex/Lexer.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringExtras.h"
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

// Ajusta los accesos a miembros y la separación de bloques sobre los tokens
// del texto ya formateado por Clang.
class Separator {
  using Kind = clang::tok::TokenKind;
  using StringRef = llvm::StringRef;

  struct Tok {
    Kind kind;
    size_t start, end;
    size_t tail; // incluye los comentarios que empiezan en la misma línea
    bool directive, disabled;
  };
  using Names = llvm::SmallVector<StringRef, 4>;
  struct Function {
    size_t first, open, close, last;
  };
  struct Item {
    size_t first = 0, open = 0, close = 0;
    bool started = false;
    bool params = false;
    bool hasLead = false;
    bool sawParen = false;
    bool function = false;
    bool assigned = false;
    bool body = false;
    bool dialect = false;
    StringRef lead;
    std::optional<size_t> gap;
  };
  struct Scope {
    Item owner, previous;
    bool impl = false;
  };

  StringRef code;
  std::vector<Tok> toks; // termina en eof
  struct Edit {
    size_t start, end;
    StringRef replacement = {};
  };
  std::vector<Edit> edits; // un rango vacío inserta una línea
  llvm::SmallVector<Function, 8> methods;
  llvm::SmallVector<StringRef, 8> directiveNames;
  Names aliases;
  std::vector<size_t> ends; // cierre de cada cuerpo ya recorrido, o 0

  bool is(size_t i, Kind kind) const {
    return i < toks.size() && toks[i].kind == kind;
  }
  bool eof(size_t i) const { return i + 1 >= toks.size(); }
  bool opens(size_t i) const {
    return is(i, clang::tok::l_paren) || is(i, clang::tok::l_square) ||
           is(i, clang::tok::l_brace);
  }
  bool closes(size_t i) const {
    return is(i, clang::tok::r_paren) || is(i, clang::tok::r_square) ||
           is(i, clang::tok::r_brace);
  }
  StringRef text(size_t i) const {
    return is(i, clang::tok::raw_identifier)
               ? code.slice(toks[i].start, toks[i].end)
               : StringRef();
  }

  void lex(const clang::LangOptions &opts) {
    clang::Lexer lexer(clang::SourceLocation(), opts, code.begin(),
                       code.begin(), code.end());
    lexer.SetCommentRetentionState(true);
    clang::Token tok;
    bool inDirective = false, afterDirective = false, disabled = false;
    do {
      lexer.LexFromRawLexer(tok);
      size_t start = tok.getLocation().getRawEncoding();
      size_t end = tok.getEndLoc().getRawEncoding();
      if (tok.is(clang::tok::comment)) {
        StringRef comment = code.slice(start, end);
        if (clang::format::isClangFormatOff(comment))
          disabled = true;
        else if (clang::format::isClangFormatOn(comment))
          disabled = false;
        if (!toks.empty() && !afterDirective &&
            !code.slice(toks.back().tail, start).contains('\n'))
          toks.back().tail = end;
        continue;
      }
      if (tok.isAtStartOfLine())
        inDirective = tok.is(clang::tok::hash);
      if (inDirective && tok.isNot(clang::tok::eof)) {
        if (tok.is(clang::tok::raw_identifier))
          directiveNames.push_back(code.slice(start, end));
        afterDirective = true;
        continue;
      }
      toks.push_back(
          {tok.getKind(), start, end, end, afterDirective, disabled});
      afterDirective = false;
    } while (tok.isNot(clang::tok::eof));
  }

  // Principio de la línea donde falta la separación entre dos elementos.
  std::optional<size_t> gap(size_t previous, size_t next) const {
    const Tok &before = toks[previous], &after = toks[next];
    if (after.directive || before.disabled || after.disabled)
      return std::nullopt;
    StringRef space = code.slice(before.tail, after.start);
    size_t line = space.find('\n');
    if (line == StringRef::npos || space.contains("\n\n") ||
        space.contains("\n\r\n"))
      return std::nullopt;
    return before.tail + line + 1;
  }

  // Último token del elemento que empieza en i. Un grupo termina en su cierre.
  size_t skip(size_t i) {
    using namespace clang;
    if (is(i, tok::caret)) {
      size_t body = is(i + 1, tok::l_paren) ? skip(i + 1) + 1 : i + 1;
      return is(body, tok::l_brace) ? block(body) : i;
    }
    if (!opens(i))
      return i;
    if (is(i, tok::l_paren) && is(i + 1, tok::l_brace))
      i = block(i + 1);
    for (++i; !eof(i) && !closes(i); ++i)
      i = skip(i);
    return i;
  }

  // Posición tras los argumentos de tipo que abre «<», o i si no lo son.
  size_t typeArguments(size_t i) {
    using namespace clang;
    int depth = 0;
    for (size_t j = i; !eof(j); ++j) {
      if (is(j, tok::less))
        ++depth;
      else if (is(j, tok::greater))
        --depth;
      else if (is(j, tok::greatergreater))
        depth -= 2;
      else if (is(j, tok::l_paren))
        j = skip(j);
      else if (!is(j, tok::raw_identifier) && !is(j, tok::coloncolon) &&
               !is(j, tok::comma) && !is(j, tok::star) &&
               !is(j, tok::numeric_constant))
        return i;
      if (depth <= 0)
        return j + 1;
    }
    return i;
  }

  size_t attributes(size_t i) {
    while (is(i, clang::tok::l_square) && is(i + 1, clang::tok::l_square))
      i = skip(i) + 1;
    return i;
  }

  static bool specifierWithArguments(StringRef name) {
    return llvm::is_contained({"typeof", "typeof_unqual", "__typeof__",
                               "alignas", "_Alignas", "_Atomic", "_BitInt",
                               "__attribute__", "__declspec"},
                              name);
  }

  // Nombres que declara la sentencia, o nada si no es una declaración.
  // «a * b;» declara: como expresión no haría nada.
  std::optional<Names> declared(size_t i) {
    using namespace clang;
    Names names;
    if (llvm::is_contained({"static_assert", "_Static_assert"}, text(i)))
      return names;
    if (llvm::is_contained({"if", "for", "while", "do", "switch", "return",
                            "break", "continue", "goto", "defer", "_Defer",
                            "asm", "__asm__"},
                           text(i)))
      return std::nullopt;
    auto pointerName = [&](size_t j) {
      return is(j, tok::l_paren) && is(j + 1, tok::star) &&
                     !text(j + 2).empty()
                 ? text(j + 2)
                 : StringRef();
    };
    bool type = false;
    while (true) {
      StringRef name = text(i);
      if (specifierWithArguments(name) && is(i + 1, tok::l_paren)) {
        i = skip(i + 1) + 1;
        type = true;
      } else if (llvm::is_contained({"struct", "union", "enum"}, name)) {
        i = attributes(i + 1);
        if (!text(i).empty())
          ++i;
        while (is(i, tok::coloncolon) && !text(i + 1).empty())
          i += 2;
        if (is(i, tok::l_brace))
          i = skip(i) + 1;
        type = true;
      } else if (!name.empty()) {
        size_t next = i + 1;
        while (true) {
          if (is(next, tok::less))
            next = typeArguments(next);
          if (!is(next, tok::coloncolon) || text(next + 1).empty())
            break;
          next += 2;
        }
        if (type && (is(next, tok::equal) || is(next, tok::semi) ||
                     is(next, tok::comma) || is(next, tok::l_square) ||
                     is(next, tok::l_paren))) {
          names.push_back(name);
          i = next;
          break;
        }
        if (is(next, tok::less))
          return std::nullopt;
        type = true;
        i = next;
      } else if (type && is(i, tok::star)) {
        ++i;
      } else if (type && is(i, tok::semi)) {
        return names;
      } else if (StringRef pointer = pointerName(i);
                 type && !pointer.empty() && opens(skip(i) + 1)) {
        names.push_back(pointer);
        i = skip(i) + 1;
        break;
      } else {
        return std::nullopt;
      }
    }
    for (; !eof(i) && !is(i, tok::semi); ++i) {
      if (is(i, tok::comma)) {
        size_t next = i + 1;
        while (is(next, tok::star) ||
               (!text(next).empty() && !text(next + 1).empty()))
          ++next;
        StringRef name = text(next).empty() ? pointerName(next) : text(next);
        if (!name.empty())
          names.push_back(name);
      }
      i = skip(i);
    }
    return names;
  }

  // Un if que comprueba la variable recién declarada sigue unido a ella.
  bool checks(size_t i, const Names &names) {
    using namespace clang;
    if (text(i) != "if")
      return false;
    size_t open = text(i + 1) == "constexpr" ? i + 2 : i + 1;
    for (size_t j = open, end = skip(open); j < end; ++j)
      if (!text(j).empty() && !is(j - 1, tok::period) &&
          !is(j - 1, tok::arrow) && llvm::is_contained(names, text(j)))
        return true;
    return false;
  }

  size_t unlabeled(size_t i) {
    using namespace clang;
    while (true) {
      i = attributes(i);
      if (text(i) == "case")
        while (!eof(i) && !is(i, tok::colon))
          i = skip(i + 1);
      else if (!text(i).empty() && is(i + 1, tok::colon))
        ++i;
      else
        return i;
      ++i;
    }
  }

  // Último token de la sentencia que empieza en i.
  size_t statement(size_t i) {
    using namespace clang;
    size_t first = i;
    i = unlabeled(i);
    if (is(i, tok::r_brace))
      return i > first ? i - 1 : i;
    if (is(i, tok::l_brace))
      return block(i);
    StringRef name = text(i);
    size_t open = name == "if" && text(i + 1) == "constexpr" ? i + 2 : i + 1;
    if (llvm::is_contained({"if", "for", "while", "switch"}, name) &&
        is(open, tok::l_paren)) {
      size_t last = statement(skip(open) + 1);
      return name == "if" && text(last + 1) == "else" ? statement(last + 2)
                                                      : last;
    }
    if (name == "defer" || name == "_Defer")
      return statement(i + 1);
    if (name == "do") {
      size_t last = statement(i + 1);
      return is(last + 2, tok::l_paren) ? skip(last + 2) + 1 : last;
    }
    // Una macro como EACH(item, list) { ... } introduce un cuerpo.
    if (!name.empty() && is(i + 1, tok::l_paren)) {
      size_t next = skip(i + 1) + 1;
      if (is(next, tok::l_brace))
        return block(next);
      // Sola en su línea y sin punto y coma, la macro es la sentencia.
      if (!text(next).empty() &&
          code.slice(toks[next - 1].end, toks[next].start).contains('\n'))
        return next - 1;
    }
    for (; !eof(i) && !is(i, tok::semi); ++i) {
      if (is(i, tok::r_brace))
        return i - 1;
      i = skip(i);
    }
    return i;
  }

  // Recorre el cuerpo que abre i y devuelve la llave que lo cierra.
  size_t block(size_t i) {
    using namespace clang;
    size_t open = i;
    if (ends[open])
      return ends[open];
    std::optional<size_t> previous;
    std::optional<Names> declares;
    for (++i; !eof(i) && !is(i, tok::r_brace); ++i) {
      size_t first = i, head = unlabeled(i);
      auto names = declared(head);
      i = std::max(i, statement(i));
      if (previous && text(first) != "case" && text(first) != "default" &&
          !(declares && checks(head, *declares)) &&
          (closesBlock(*previous, first - 1) || (declares && !names)))
        if (auto line = gap(first - 1, first))
          edits.emplace_back(*line, *line);
      previous = first;
      declares = std::move(names);
    }
    return ends[open] = i;
  }

  // La sentencia ocupa varias líneas y la última empieza por su llave.
  bool closesBlock(size_t first, size_t last) const {
    size_t line = code.rfind('\n', toks[last].start) + 1;
    return toks[first].start < line &&
           code.drop_front(line).ltrim(" \t").starts_with("}");
  }

  // Un uso dentro de otro tipo o de la firma de un callback no es directo.
  bool directParameter(Function f, size_t use, const Names &explicitTypes) {
    using namespace clang;
    if (use <= f.open || use >= f.close)
      return false;
    size_t i = f.open + 1;
    while (i < use) {
      // Un tipo desconocido anterior podría ser otra interfaz implícita.
      if ((i == f.open + 1 || is(i - 1, tok::comma)) && text(i) == "const")
        ++i;
      if (i == use)
        break;
      if ((i == f.open + 1 || is(i - 1, tok::comma) || text(i - 1) == "const") &&
          !is(i + 1, tok::less) && !llvm::is_contained(explicitTypes, text(i)) &&
          !llvm::is_contained(aliases, text(i)) &&
          !llvm::is_contained({"Self", "void", "bool", "char", "short", "int",
                               "long", "signed", "unsigned", "float", "double",
                               "struct", "enum", "union"}, text(i)))
        return false;
      if (is(i, tok::less)) {
        auto next = typeArguments(i);
        if (next == i)
          return false;
        i = next;
      } else {
        i = skip(i) + 1;
      }
    }
    if (i != use)
      return false;
    size_t before = use - 1, after = use + 1;
    if (text(before) == "const")
      --before;
    if (text(after) == "const")
      ++after;
    if (is(after, tok::star))
      ++after;
    if (!text(after).empty())
      ++after;
    return (before == f.open || is(before, tok::comma)) &&
           (after == f.close || is(after, tok::comma));
  }

  // Solo se puede omitir un sufijo: los parámetros implícitos se deducen
  // después de los explícitos, en orden de aparición en la firma.
  void shorten(size_t first, llvm::ArrayRef<Function> functions) {
    using namespace clang;
    if (functions.empty() || text(first) != "generic" ||
        !is(first + 1, tok::less))
      return;
    size_t close = first + 2;
    while (close < functions.front().open && !is(close, tok::greater))
      ++close;
    ++close;
    if (close >= functions.front().open || text(close) == "typedef")
      return;
    for (size_t j = first; j <= functions.back().last; ++j)
      if (toks[j].disabled || (j != first && toks[j].directive) ||
          (j < close &&
           !code.slice(toks[j].end, toks[j + 1].start).trim().empty()))
        return;
    Names explicitTypes;
    for (size_t j = first + 2; j < close - 1; ++j)
      if (j == first + 2 || is(j - 1, tok::comma))
        explicitTypes.push_back(text(j));
    size_t end = close - 1;
    llvm::SmallVector<Edit, 8> changes;
    llvm::SmallVector<size_t, 8> limit;
    while (end > first + 2) {
      size_t start = end - 1;
      while (start > first + 2 && !is(start - 1, tok::comma))
        --start;
      // «T: a::b::I», con cualquier número de espacios.
      bool bound = (end - start) % 2 && end >= start + 3 &&
                   is(start + 1, tok::colon) && !text(start).empty() &&
                   text(end - 1) != "Sized";
      for (size_t j = start + 2; bound && j < end; j += 2)
        bound = !text(j).empty() && (j + 1 == end || is(j + 1, tok::coloncolon));
      if (!bound)
        break;
      StringRef name = text(start);
      if (llvm::is_contained(directiveNames, name) ||
          llvm::is_contained(aliases, text(end - 1)) ||
          (end == start + 3 && llvm::is_contained(explicitTypes, text(end - 1))))
        break;
      bool valid = true;
      for (size_t j = close; j < functions.front().first; ++j)
        if (text(j) == name || text(j) == "for")
          valid = false;
      llvm::SmallVector<size_t, 8> uses;
      for (auto f : functions) {
        size_t use = 0;
        for (size_t j = std::max(close, f.first); j <= f.last; ++j)
          if (text(j) == name) {
            if (use)
              valid = false;
            use = j;
          }
        if (!valid || !directParameter(f, use, explicitTypes)) {
          valid = false;
          break;
        }
        if (!limit.empty() && use >= limit[uses.size()])
          return;
        uses.push_back(use);
      }
      if (!valid)
        break;
      StringRef contract = code.slice(toks[start + 2].start, toks[end - 1].end);
      for (size_t use : uses)
        changes.push_back({toks[use].start, toks[use].end, contract});
      limit = std::move(uses);
      end = start - 1;
    }
    if (changes.empty())
      return;
    if (end == first + 1)
      edits.push_back({toks[first].start, toks[close].start});
    else
      edits.push_back({toks[end].start, toks[close - 1].start});
    llvm::append_range(edits, changes);
  }

  // Aplica SeparateDefinitionBlocks a impl, interface y generic<...>, que Clang
  // no reconoce como definiciones, y entra en el cuerpo de cada función.
  bool definitions() {
    using namespace clang;
    llvm::SmallVector<Scope, 4> scopes(1);
    Item item, previous;
    auto finish = [&](size_t last) {
      if (item.lead == "typedef" && last && !text(last - 1).empty())
        aliases.push_back(text(last - 1));
      if (item.function && !item.assigned) {
        Function fn{item.first, item.open, item.close, last};
        if (scopes.back().impl)
          methods.push_back(fn);
        else if (item.dialect)
          shorten(item.first, fn);
      } else if (item.lead == "impl" && item.body) {
        shorten(item.first, methods);
        methods.clear();
      }
      if (item.gap && (item.body || previous.body) &&
          (item.dialect || previous.dialect || scopes.back().impl))
        edits.emplace_back(*item.gap, *item.gap);
      previous = item;
      item = {};
    };
    // Tras formatear, solo un cuerpo que termina el elemento acaba su línea.
    auto endsLine = [&](size_t i) {
      StringRef rest = code.drop_front(toks[i].tail).ltrim(" \t");
      return rest.empty() || rest.starts_with("\n") || rest.starts_with("\r");
    };
    for (size_t i = 0; !eof(i); ++i) {
      if (is(i, tok::r_brace)) {
        if (scopes.size() == 1)
          return false;
        auto scope = scopes.pop_back_val();
        item = scope.owner;
        previous = scope.previous;
        finish(i);
        continue;
      }
      if (!item.started) {
        item.started = true;
        item.first = i;
        if (toks[i].directive)
          previous = {};
        if (previous.started)
          item.gap = gap(i - 1, i);
      }
      if (item.params) {
        item.params = !is(i, tok::greater);
        continue;
      }
      if (!item.hasLead) {
        item.lead = text(i);
        if (item.lead == "generic" && !item.dialect && is(i + 1, tok::less)) {
          item.dialect = item.params = true;
          continue;
        }
        item.hasLead = true;
      }
      if (is(i, tok::equal)) {
        item.assigned = true;
      } else if (is(i, tok::semi)) {
        finish(i);
      } else if (is(i, tok::l_brace)) {
        item.body |= !item.assigned;
        bool impl = item.lead == "impl" && !item.sawParen;
        item.dialect |= impl || (item.lead == "interface" && !item.sawParen);
        if (impl || item.lead == "namespace" ||
            (item.lead == "extern" && is(i - 1, tok::string_literal))) {
          scopes.push_back({item, previous, impl});
          item = previous = {};
          continue;
        }
        i = item.function && !item.assigned ? block(i) : skip(i);
        if (eof(i))
          return false;
        if (endsLine(i))
          finish(i);
      } else if (opens(i)) {
        item.sawParen = true;
        if (is(i, tok::l_paren) && !text(i - 1).empty() &&
            !specifierWithArguments(text(i - 1))) {
          item.function = true;
          item.open = i;
          item.close = skip(i);
          i = item.close;
          // Una macro sola en su línea no forma parte de lo que sigue.
          if (item.first == item.open - 1 && !text(i + 1).empty() &&
              code.slice(toks[i].end, toks[i + 1].start).contains('\n')) {
            auto before = item.gap;
            item = {};
            item.started = true;
            item.first = i + 1;
            item.gap = before;
          }
        } else {
          i = skip(i);
        }
      }
    }
    return scopes.size() == 1;
  }

public:
  // Si las llaves se reparten entre ramas de #if, omite la separación de bloques.
  static std::optional<std::string> run(StringRef code,
                                        const clang::LangOptions &opts) {
    Separator self;
    self.code = code;
    self.lex(opts);
    self.ends.resize(self.toks.size());
    if (!self.definitions())
      self.edits.clear();
    for (size_t i = 0; !self.eof(i); ++i) {
      const auto &tok = self.toks[i];
      if (tok.kind == clang::tok::arrow && !tok.disabled &&
          self.is(i + 1, clang::tok::raw_identifier))
        self.edits.emplace_back(tok.start, tok.end, ".");
    }
    if (self.edits.empty())
      return std::nullopt;
    // Si coinciden, inserta la línea antes de borrar el prefijo generic.
    llvm::sort(self.edits, [](auto a, auto b) {
      return std::tie(a.start, a.end) < std::tie(b.start, b.end);
    });
    std::string result;
    result.reserve(code.size());
    size_t cursor = 0;
    for (auto [start, end, replacement] : self.edits) {
      result += code.slice(cursor, start);
      if (start == end)
        result += start > 1 && code[start - 2] == '\r' ? "\r\n" : "\n";
      else
        result += replacement;
      cursor = end;
    }
    result += code.drop_front(cursor);
    return result;
  }
};
