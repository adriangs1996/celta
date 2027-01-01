#pragma once
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/ADT/StringRef.h"
#include <string>
#include <vector>

namespace celta {
std::vector<std::string> commandArgs(llvm::StringRef line);
int buildProject(llvm::StringRef directory, llvm::StringRef compiler, llvm::StringRef header,
                 unsigned workers, bool sharedNative, llvm::ArrayRef<llvm::StringRef> keepThin,
                 llvm::function_ref<int(llvm::ArrayRef<std::string>)> compile);
} // namespace celta
