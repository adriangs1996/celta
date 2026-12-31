#include "consumers.h"
#include "clang/Basic/DiagnosticSema.h"
#include "clang/Sema/Celta.h"
#include "clang/AST/RecursiveASTVisitor.h"
#include "clang/Sema/ParsedAttr.h"
#include "clang/Sema/SemaConsumer.h"
#include "llvm/Support/Path.h"

namespace celta {
namespace {
constexpr char annotation[] = "celta.internal";

struct InternalAttribute : ParsedAttrInfo {
  InternalAttribute() {
    static constexpr Spelling spelling[] = {
        {ParsedAttr::AS_C23, "celta::internal"},
        {ParsedAttr::AS_CXX11, "celta::internal"}};
    Spellings = spelling;
  }
  AttrHandling handleDeclAttribute(Sema &S, Decl *D,
                                   const ParsedAttr &attr) const override {
    if (!isa<FieldDecl>(D)) {
      S.Diag(attr.getLoc(),
             S.getDiagnostics().getCustomDiagID(
                 DiagnosticsEngine::Error,
                 "[[celta::internal]] only applies to fields"));
      return AttributeNotApplied;
    }
    D->addAttr(AnnotateAttr::CreateImplicit(S.Context, annotation, nullptr, 0,
                                            attr.getRange()));
    return AttributeApplied;
  }
};
ParsedAttrInfoRegistry::Add<InternalAttribute> attribute("celta-internal", "");

const AnnotateAttr *internalAttribute(const FieldDecl *field) {
  for (auto *attr : field->specific_attrs<AnnotateAttr>())
    if (attr->getAnnotation() == annotation)
      return attr;
  return nullptr;
}

class Internal final : public SemaConsumer,
                       public RecursiveASTVisitor<Internal> {
  Sema *sema = nullptr;
  SmallVector<Decl *> roots;
  llvm::DenseSet<std::pair<FileID, FileID>> owners;
  llvm::DenseSet<SourceLocation> reported;

  FileID file(SourceLocation loc) {
    auto &sm = sema->getSourceManager();
    return sm.getFileID(sm.getExpansionLoc(loc));
  }

  void own(SourceLocation declared, SourceLocation defined) {
    if (declared.isValid() && defined.isValid())
      owners.insert({file(defined), file(declared)});
  }

  void use(const FieldDecl *field, SourceLocation loc) {
    auto *attr = internalAttribute(field);
    if (!attr || loc.isInvalid())
      return;
    auto &sm = sema->getSourceManager();
    auto declared = attr->getLocation();
    auto user = file(loc);
    if (user == file(declared) || owners.contains({user, file(declared)}) ||
        !reported.insert(sm.getExpansionLoc(loc)).second)
      return;
    sema->Diag(loc, diag::warn_celta_internal)
        << field << llvm::sys::path::filename(sm.getFilename(sm.getExpansionLoc(declared)));
  }

public:
  bool shouldVisitImplicitCode() const { return true; }
  bool VisitMemberExpr(MemberExpr *E) {
    if (auto *field = dyn_cast<FieldDecl>(E->getMemberDecl()))
      use(field, E->getMemberLoc());
    return true;
  }
  bool VisitInitListExpr(InitListExpr *E) {
    auto *list = E->isSemanticForm() ? E : E->getSemanticForm();
    auto *record = list ? list->getType()->getAsRecordDecl() : nullptr;
    if (!record || record->isUnion())
      return true;
    unsigned i = 0;
    for (auto *field : record->fields()) {
      if (field->isUnnamedBitField())
        continue;
      if (i == list->getNumInits())
        break;
      auto *init = list->getInit(i++);
      if (init && !isa<ImplicitValueInitExpr>(init))
        use(field, init->getBeginLoc());
    }
    return true;
  }

  void InitializeSema(Sema &S) override { sema = &S; }
  bool HandleTopLevelDecl(DeclGroupRef group) override {
    llvm::append_range(roots, group);
    return true;
  }
  void HandleTranslationUnit(ASTContext &) override {
    if (!sema)
      return;
    for (auto [declared, defined] : unit(*sema).definitions)
      own(declared, defined);
    for (auto *root : roots)
      if (auto *fn = dyn_cast<FunctionDecl>(root); fn && fn->doesThisDeclarationHaveABody())
        for (auto *prior = fn->getPreviousDecl(); prior; prior = prior->getPreviousDecl())
          own(prior->getLocation(), fn->getLocation());
    for (auto *root : roots)
      TraverseDecl(root);
  }
};
} // namespace

std::unique_ptr<ASTConsumer> internalFields() {
  return std::make_unique<Internal>();
}
} // namespace celta
