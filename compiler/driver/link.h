#pragma once
#include "consumers.h"
#include <llvm/Option/ArgList.h>
#include <optional>
#include <string>
#include <vector>

namespace clang::driver {
class Command;
class Compilation;
} // namespace clang::driver

namespace celta {
// The options that a module's object records to compile its generics later.
std::vector<std::string> moduleOptions(const llvm::opt::ArgList &args);
using Prepare = llvm::function_ref<bool(InstanceModule &, llvm::StringRef)>;
bool addInstances(clang::driver::Compilation &, clang::driver::Command &link, Prepare);
std::optional<int> buildProgram(clang::driver::Compilation &, Prepare,
                                llvm::ArrayRef<const char *> commandLine, const Session &);
} // namespace celta
