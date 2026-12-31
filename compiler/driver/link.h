#pragma once
#include "consumers.h"
#include <llvm/Option/ArgList.h>
#include <string>
#include <vector>

namespace clang::driver {
class Command;
class Compilation;
} // namespace clang::driver

namespace celta {
// The options that a module's object records to compile its generics later.
std::vector<std::string> moduleOptions(const llvm::opt::ArgList &args);
// Compile the generic bodies that the inputs of a link request and add them to it.
bool addInstances(clang::driver::Compilation &, clang::driver::Command &link);

// One run of the compiler over one module, as the linker step describes it.
struct Batch {
  std::string unit, text, results;
  std::vector<std::string> options;
  std::vector<Request> requests;
  std::string write() const;
  static bool read(llvm::StringRef path, Batch &batch);
};
} // namespace celta
