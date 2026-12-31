#include "consumers.h"
#include "index.h"
#include <clang/Frontend/MultiplexConsumer.h>

namespace celta {
namespace {
using namespace clang;

bool emitsCode(frontend::ActionKind kind) {
  switch (kind) {
  case frontend::EmitAssembly:
  case frontend::EmitBC:
  case frontend::EmitLLVM:
  case frontend::EmitLLVMOnly:
  case frontend::EmitObj:
    return true;
  default:
    return false;
  }
}

class Action final : public WrapperFrontendAction {
  Session *session;

public:
  Action(std::unique_ptr<FrontendAction> action, Session *session)
      : WrapperFrontendAction(std::move(action)), session(session) {}
  std::unique_ptr<ASTConsumer> CreateASTConsumer(CompilerInstance &compiler,
                                                 StringRef file) override {
    std::vector<std::unique_ptr<ASTConsumer>> consumers;
    // It changes the options that the code generator copies next.
    if (session && compiler.getLangOpts().Celta &&
        emitsCode(compiler.getFrontendOpts().ProgramAction))
      consumers.push_back(separateBodies(compiler, *session, *WrappedAction));
    auto main = WrapperFrontendAction::CreateASTConsumer(compiler, file);
    if (!main || !compiler.getLangOpts().Celta)
      return main;
    consumers.push_back(internalFields());
    // The code generator can free the tree, so the index reads it before.
    if (session && !session->indexed.empty())
      if (auto index = writeIndex(compiler, file, session->indexed))
        consumers.push_back(std::move(index));
    consumers.push_back(std::move(main));
    return std::make_unique<MultiplexConsumer>(std::move(consumers));
  }
};
} // namespace

std::unique_ptr<FrontendAction>
withDialect(std::unique_ptr<FrontendAction> action, Session *session) {
  return action ? std::make_unique<Action>(std::move(action), session) : nullptr;
}
} // namespace celta
