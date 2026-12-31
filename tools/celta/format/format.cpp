#include "separate.h"
#include "clang/Format/Format.h"
#include "clang/Lex/Lexer.h"
#include "clang/Tooling/Core/Replacement.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/raw_ostream.h"
#include <climits>
#include <optional>
#include <utility>

using namespace clang;
using namespace llvm;
namespace fs = llvm::sys::fs;

namespace {
#include "telar-style.inc"

struct BaseStyle {
  format::FormatStyle style;
  bool insertBraces = false;
  format::FormatStyle::EnumTrailingCommaStyle enumTrailingComma =
      format::FormatStyle::ETC_Leave;
  LangOptions lexOpts;
};

struct DialectScan {
  bool hasGeneric = false;
  bool hasEnum = false;
  bool needsBracesCheck = false;
  std::string layout;
  std::optional<format::FormatStyle> style;
};

Expected<BaseStyle> makeBaseStyle() {
  BaseStyle base;
  base.style = format::getLLVMStyle(format::FormatStyle::LK_Cpp);
  if (auto ec = format::parseConfiguration(TelarStyle, &base.style))
    return errorCodeToError(ec);
  // C23 + Celta no tiene declaraciones using ni raw strings de C++.
  base.style.SortUsingDeclarations = format::FormatStyle::SUD_Never;
  base.style.RawStringFormats.clear();
  base.style.StatementMacros.emplace_back("__cdgen");
  base.style.TypeNames.emplace_back("Self");
  base.insertBraces = base.style.InsertBraces;
  base.enumTrailingComma = base.style.EnumTrailingComma;
  base.style.InsertBraces = false;
  base.style.EnumTrailingComma = format::FormatStyle::ETC_Leave;
  base.lexOpts = format::getFormattingLangOpts(base.style);
  base.lexOpts.Celta = true;
  return base;
}

// Clang interpreta & como referencia y : como operador dentro de generic<...>.
template <class Visit>
void scanGenericLists(StringRef code, const LangOptions &opts, Visit visit) {
  Lexer lexer(SourceLocation(), opts, code.begin(), code.begin(), code.end());
  Token tok;
  bool directive = false;
  bool haveTok = false;
  while (true) {
    if (haveTok)
      haveTok = false;
    else
      lexer.LexFromRawLexer(tok);
    if (tok.is(tok::eof))
      return;
    if (tok.isAtStartOfLine())
      directive = tok.is(tok::hash);
    if (directive || !tok.is(tok::raw_identifier) ||
        tok.getRawIdentifier() != "generic")
      continue;
    lexer.LexFromRawLexer(tok);
    if (!tok.is(tok::less)) {
      haveTok = true;
      continue;
    }
    SmallVector<Token, 16> params;
    do {
      lexer.LexFromRawLexer(tok);
      params.push_back(tok);
    } while (tok.isOneOf(tok::raw_identifier, tok::colon, tok::coloncolon,
                         tok::amp, tok::comma));
    if (tok.is(tok::greater) && params.size() > 1)
      visit(ArrayRef<Token>(params));
    else if (!tok.is(tok::greater))
      haveTok = true;
  }
}

DialectScan analyzeDialect(StringRef code, const BaseStyle &base) {
  DialectScan scan;
  auto ensureStyle = [&]() -> format::FormatStyle & {
    if (!scan.style)
      scan.style = base.style;
    return *scan.style;
  };
  SmallDenseSet<StringRef, 16> seenTypes;
  seenTypes.insert("Self");


  Lexer lexer(SourceLocation(), base.lexOpts, code.begin(), code.begin(),
              code.end());
  Token tok;
  bool directive = false;
  bool afterHash = false;
  bool inDefine = false;
  bool inImpl = false;
  bool haveTok = false;
  tok::TokenKind previous = tok::unknown;
  int controlParen = 0; // 1: expecting '(', 2: inside (...)
  int parenDepth = 0;
  bool expectBrace = false;
  bool expectBraceOrIf = false;

  while (true) {
    if (haveTok)
      haveTok = false;
    else
      lexer.LexFromRawLexer(tok);
    if (tok.is(tok::eof))
      break;
    // Clang-format recognizes u"..." as one token of the same length.
    if (tok.is(tok::string_literal) && *tok.getLiteralData() == 'b') {
      if (scan.layout.empty())
        scan.layout.assign(code.data(), code.size());
      scan.layout[tok.getLocation().getRawEncoding()] = 'u';
    }
    if (tok.isAtStartOfLine()) {
      if (inDefine) {
        inImpl = false;
        previous = tok::unknown;
      }
      directive = tok.is(tok::hash);
      afterHash = directive;
      inDefine = false;
      if (directive && (controlParen || expectBrace || expectBraceOrIf)) {
        scan.needsBracesCheck = true;
        controlParen = 0;
        expectBrace = false;
        expectBraceOrIf = false;
      }
    }
    if (directive) {
      if (afterHash) {
        if (tok.is(tok::hash))
          continue;
        afterHash = false;
        inDefine =
            tok.is(tok::raw_identifier) && tok.getRawIdentifier() == "define";
        if (!inDefine)
          continue;
        // El cuerpo empieza tras el nombre y sus parámetros.
        lexer.LexFromRawLexer(tok);
        lexer.LexFromRawLexer(tok);
        if (tok.is(tok::l_paren) && !tok.hasLeadingSpace())
          while (!tok.isOneOf(tok::r_paren, tok::eof))
            lexer.LexFromRawLexer(tok);
        else
          haveTok = true;
        previous = tok::unknown;
        continue;
      }
      if (!inDefine)
        continue;
    }

    auto prior = previous;
    previous = tok.getKind();
    if (expectBrace) {
      expectBrace = false;
      if (!tok.is(tok::l_brace))
        scan.needsBracesCheck = true;
    } else if (expectBraceOrIf) {
      expectBraceOrIf = false;
      if (!tok.is(tok::l_brace) &&
          !(tok.is(tok::raw_identifier) && tok.getRawIdentifier() == "if"))
        scan.needsBracesCheck = true;
    } else if (controlParen == 1) {
      if (tok.is(tok::l_paren)) {
        controlParen = 2;
        parenDepth = 1;
      } else {
        controlParen = 0;
        scan.needsBracesCheck = true;
      }
    } else if (controlParen == 2) {
      if (tok.is(tok::l_paren))
        ++parenDepth;
      else if (tok.is(tok::r_paren) && --parenDepth == 0) {
        controlParen = 0;
        expectBrace = true;
      }
    }

    if (tok.is(tok::coloncolon))
      continue;
    if (!tok.is(tok::raw_identifier)) {
      inImpl = false;
      continue;
    }
    StringRef name = tok.getRawIdentifier();
    // «for» en una implementación no abre un bucle. Conserva los offsets.
    bool implFor = inImpl && name == "for";
    if (implFor) {
      if (scan.layout.empty())
        scan.layout.assign(code.data(), code.size());
      scan.layout[tok.getLocation().getRawEncoding()] = '_';
      inImpl = false;
    }
    if (name == "enum")
      scan.hasEnum = true;
    else if (inDefine)
      scan.needsBracesCheck |= (name == "for" && !implFor) || name == "if" ||
                               name == "else" || name == "while" ||
                               name == "do";
    else if (!scan.needsBracesCheck && controlParen == 0) {
      if (name == "if" || name == "while" || (name == "for" && !implFor))
        controlParen = 1;
      else if (name == "do")
        expectBrace = true;
      else if (name == "else")
        expectBraceOrIf = true;
    }
    if (name == "impl")
      inImpl = true;
    if (controlParen != 0 || name != "generic" ||
        (prior != tok::unknown && prior != tok::l_brace &&
         prior != tok::r_brace && prior != tok::semi &&
         !(prior == tok::r_paren && tok.isAtStartOfLine())))
      continue;
    auto keyword = tok.getLocation().getRawEncoding();
    lexer.LexFromRawLexer(tok);
    if (!tok.is(tok::less)) {
      haveTok = true;
      continue;
    }
    auto open = tok.getLocation().getRawEncoding();
    SmallVector<Token, 16> params;
    do {
      lexer.LexFromRawLexer(tok);
      params.push_back(tok);
    } while (tok.isOneOf(tok::raw_identifier, tok::colon, tok::coloncolon,
                         tok::amp, tok::comma));
    if (tok.is(tok::greater) && params.size() > 1) {
      // Aplica las reglas de StatementMacros solo al diseño, sin cambiar el texto.
      if (scan.layout.empty())
        scan.layout.assign(code.data(), code.size());
      scan.layout.replace(keyword, name.size(), "__cdgen");
      scan.layout[open] = '(';
      scan.layout[tok.getLocation().getRawEncoding()] = ')';
      // Los espacios de los límites cuentan para alinear las barras de la macro.
      for (auto &param : params)
        if (inDefine && param.isOneOf(tok::colon, tok::amp))
          scan.layout[param.getLocation().getRawEncoding()] =
              param.is(tok::colon) ? ',' : '|';
      scan.hasGeneric |= !inDefine;
      for (size_t i = 0; i < params.size(); ++i) {
        if ((!i || params[i - 1].is(tok::comma)) &&
            params[i].is(tok::raw_identifier)) {
          StringRef id = params[i].getRawIdentifier();
          if (seenTypes.insert(id).second)
            ensureStyle().TypeNames.push_back(id.str());
        }
      }
    } else if (!tok.is(tok::greater)) {
      haveTok = true;
    }
  }
  if (controlParen || expectBrace || expectBraceOrIf)
    scan.needsBracesCheck = true;
  if (scan.hasEnum && base.enumTrailingComma != format::FormatStyle::ETC_Leave)
    ensureStyle().EnumTrailingComma = base.enumTrailingComma;
  if (scan.needsBracesCheck && base.insertBraces)
    ensureStyle().InsertBraces = true;
  return scan;
}

// Clang toma el * de Type::of(T* x) por un producto si no sabe que T es un tipo.
void markPointers(StringRef code, const BaseStyle &base, DialectScan &scan) {
  Lexer lexer(SourceLocation(), base.lexOpts, code.begin(), code.begin(),
              code.end());
  Token tok;
  int depth = 0, members = -1, parens = 0;
  bool directive = false, impl = false, prototype = false;
  auto previous = tok::unknown;
  auto next = [&] {
    previous = tok.getKind();
    lexer.LexFromRawLexer(tok);
    if (tok.isAtStartOfLine())
      directive = tok.is(tok::hash);
  };
  for (next(); tok.isNot(tok::eof); next()) {
    if (directive)
      continue;
    if (tok.is(tok::raw_identifier))
      impl |= tok.getRawIdentifier() == "impl";
    else if (tok.is(tok::semi))
      impl = false;
    else if (tok.is(tok::r_paren))
      --parens;
    else if (tok.is(tok::r_brace)) {
      if (depth-- == members)
        members = -1;
    } else if (tok.is(tok::l_brace)) {
      ++depth;
      if (std::exchange(impl, false)) {
        members = depth;
        parens = 0;
      }
    }
    // Repite el examen si tras el tipo hay otro paréntesis u otro parámetro.
    while (tok.isOneOf(tok::l_paren, tok::comma)) {
      if (tok.is(tok::l_paren) && !parens++)
        prototype = depth == members && previous == tok::raw_identifier;
      if (parens != 1 || !prototype)
        break;
      next();
      size_t start = tok.getLocation().getRawEncoding(), end = start;
      int angles = 0;
      while (tok.isOneOf(tok::raw_identifier, tok::coloncolon, tok::less,
                         tok::greater, tok::greatergreater) ||
             (angles && tok.isOneOf(tok::comma, tok::star))) {
        if (!angles && tok.is(tok::raw_identifier) &&
            previous == tok::raw_identifier)
          break;
        angles += tok.is(tok::less)             ? 1
                  : tok.is(tok::greater)        ? -1
                  : tok.is(tok::greatergreater) ? -2
                                                : 0;
        end = tok.getEndLoc().getRawEncoding();
        next();
      }
      if (tok.is(tok::star) && end > start) {
        if (scan.layout.empty())
          scan.layout.assign(code.data(), code.size());
        for (size_t i = start; i < end; ++i)
          if (!isAlnum(code[i]))
            scan.layout[i] = '_';
        if (!scan.style)
          scan.style = base.style;
        scan.style->TypeNames.push_back(scan.layout.substr(start, end - start));
      }
      if (tok.is(tok::r_paren))
        --parens;
    }
  }
}

std::optional<std::string> fixBounds(StringRef code, const LangOptions &opts) {
  std::string result;
  size_t cursor = 0;
  bool edited = false;
  auto emit = [&](size_t start, size_t end, StringRef replacement) {
    if (!edited) {
      result.reserve(code.size());
      edited = true;
    }
    result += code.slice(cursor, start);
    result += replacement;
    cursor = end;
  };
  scanGenericLists(code, opts, [&](ArrayRef<Token> params) {
    for (size_t i = 1; i < params.size(); ++i) {
      size_t start = params[i - 1].getEndLoc().getRawEncoding();
      size_t end = params[i].getLocation().getRawEncoding();
      StringRef gap = code.slice(start, end);
      if (!gap.trim(" \t").empty())
        continue;
      if (params[i].isOneOf(tok::amp, tok::colon) ||
          params[i - 1].is(tok::amp)) {
        StringRef want = params[i].is(tok::colon) ? "" : " ";
        if (gap != want)
          emit(start, end, want);
      }
    }
    size_t end = params.back().getEndLoc().getRawEncoding();
    StringRef tail = code.drop_front(end);
    if (tail.starts_with("\n\n") || tail.starts_with("\r\n\r\n"))
      emit(end, end + (tail.front() == '\r' ? 2 : 1), "");
  });
  if (!edited)
    return std::nullopt;
  result += code.drop_front(cursor);
  return result;
}

Expected<std::optional<std::string>> formatted(StringRef code, StringRef path,
                                               const BaseStyle &base,
                                               int passes = 4) {
  if (code.contains('\0') || code.size() > UINT_MAX)
    return createStringError("expected a text source file");
  std::optional<std::string> sortedStorage;
  StringRef sorted = code;
  if (code.contains("include")) {
    auto includes = format::sortIncludes(
        base.style, code, {tooling::Range(0, code.size())}, path);
    if (!includes.empty()) {
      auto applied = tooling::applyAllReplacements(code, includes);
      if (!applied)
        return applied.takeError();
      sortedStorage = std::move(*applied);
      sorted = *sortedStorage;
    }
  }
  DialectScan scan = analyzeDialect(sorted, base);
  if (sorted.contains("impl"))
    markPointers(sorted, base, scan);
  StringRef layout = scan.layout.empty() ? sorted : StringRef(scan.layout);
  const format::FormatStyle &activeStyle =
      scan.style ? *scan.style : base.style;
  format::FormattingAttemptStatus status;
  auto edits = format::reformat(
      activeStyle, layout, {tooling::Range(0, sorted.size())}, path, &status);
  if (!status.FormatComplete)
    return createStringError("incomplete format at line %u", status.Line);
  std::optional<std::string> outputStorage;
  StringRef output = sorted;
  if (!edits.empty()) {
    auto applied = tooling::applyAllReplacements(sorted, edits);
    if (!applied)
      return applied.takeError();
    outputStorage = std::move(*applied);
    output = *outputStorage;
  }
  if (scan.hasGeneric) {
    if (auto fixed = fixBounds(output, base.lexOpts)) {
      outputStorage = std::move(*fixed);
      output = *outputStorage;
    }
  }
  if (auto separated = Separator::run(output, base.lexOpts))
    outputStorage = std::move(*separated);
  else if (!outputStorage)
    outputStorage = std::move(sortedStorage);
  // Clang decide según los saltos que ya hay, repite hasta que nada cambie.
  if (outputStorage && passes > 1) {
    auto again = formatted(*outputStorage, path, base, passes - 1);
    if (!again || *again)
      return again;
  }
  return outputStorage;
}

Error replaceFile(StringRef path, StringRef text, fs::perms permissions) {
  auto temp = fs::TempFile::create(path + ".tmp-%%%%%%",
                                   fs::owner_read | fs::owner_write);
  if (!temp)
    return temp.takeError();
  raw_fd_ostream os(temp->FD, false);
  os << text;
  os.flush();
  auto ec = os.error();
  os.clear_error();
  if (!ec)
    ec = fs::setPermissions(temp->FD, permissions);
  if (ec)
    return joinErrors(errorCodeToError(ec), temp->discard());
  return temp->keep(path);
}

Error formatFile(StringRef path, bool check, bool &changed,
                 const BaseStyle &base) {
  fs::file_status info;
  if (path != "-") {
    if (auto ec = fs::status(path, info, false))
      return errorCodeToError(ec);
    if (!fs::is_regular_file(info))
      return createStringError("expected a regular file");
  }
  auto input = MemoryBuffer::getFileOrSTDIN(path);
  if (!input)
    return errorCodeToError(input.getError());
  auto code = (*input)->getBuffer();
  auto output = formatted(code, path, base);
  if (!output)
    return output.takeError();
  if (path == "-" && !check)
    outs() << (*output ? StringRef(**output) : code);
  else if (*output && code != **output) {
    if (!check)
      return replaceFile(path, **output, info.permissions());
    errs() << path << ": needs formatting\n";
    changed = true;
  }
  return Error::success();
}
} // namespace

int formatFiles(ArrayRef<char *> paths) {
  bool check = !paths.empty() && StringRef(paths.front()) == "--check";
  if (paths.size() == 1 && StringRef(paths.front()) == "--help") {
    outs() << "Uso: celta format [--check] archivo... | -\n";
    return 0;
  }
  if (check)
    paths = paths.drop_front();
  if (paths.empty() || llvm::any_of(paths, [&](StringRef p) {
        return p == "-" ? paths.size() > 1 : p.starts_with("-");
      })) {
    errs() << "Uso: celta format [--check] archivo... | -\n";
    return 2;
  }
  auto base = makeBaseStyle();
  if (!base) {
    errs() << "celta: " << toString(base.takeError()) << '\n';
    return 2;
  }
  bool changed = false;
  for (StringRef path : paths) {
    if (auto err = formatFile(path, check, changed, *base)) {
      errs() << path << ": " << toString(std::move(err)) << '\n';
      return 2;
    }
  }
  return changed ? 1 : 0;
}

llvm::Expected<std::optional<std::string>> formatDocument(llvm::StringRef code) {
  auto base = makeBaseStyle();
  if (!base)
    return base.takeError();
  return formatted(code, "-", *base);
}
