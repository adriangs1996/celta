#pragma once
#include <llvm/ADT/StringRef.h>
#include <optional>
#include <string>
#include <system_error>

// The files that celta keeps for later runs, in CELTA_CACHE_DIR or in the user's cache.
namespace celta {
std::string digest(llvm::StringRef text);
// The folder, which exists. On failure, error says why.
std::optional<std::string> cacheDirectory(std::string &error);
// Identifies this compiler, or is empty.
std::string compilerStamp();
std::string programPath();
// Readers see the previous file or the whole new one.
std::error_code replaceFile(llvm::StringRef file, llvm::StringRef content);
} // namespace celta
