#pragma once
#include "clang/Basic/Celta.h"
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/FrontendAction.h>
#include <llvm/IR/ValueHandle.h>

namespace celta {
// An instance is a C++ record for Clang, but offsetof follows the rules of C.
inline constexpr const char *dialectFlags[] = {"-std=c23", "-fcelta",
                                               "-Wno-invalid-offsetof"};

// What the driver knows about a compilation that may own separate bodies.
struct Session {
  std::vector<std::string> options;
  std::string unit;
  std::string results;
  // The arguments of a compilation that leaves an index for the editor.
  std::vector<std::string> indexed;
  // Not empty while generating instances for the linker.
  std::vector<Request> requests;
  std::map<std::string, std::string> generated;

  // Private state and functions of the module that its generics use.
  std::vector<std::pair<llvm::WeakTrackingVH, std::string>> shared;
  // Public functions those generics call.
  std::vector<llvm::WeakTrackingVH> known;
  std::vector<llvm::WeakTrackingVH> deferred;
};

std::unique_ptr<clang::ASTConsumer> internalFields();
std::unique_ptr<clang::ASTConsumer>
separateBodies(clang::CompilerInstance &, Session &, clang::FrontendAction &main);
std::unique_ptr<clang::FrontendAction>
withDialect(std::unique_ptr<clang::FrontendAction> action,
            Session *session = nullptr);
// Compile session.requests, each one to its own output.
bool generateInstances(clang::CompilerInstance &, Session &);
} // namespace celta
