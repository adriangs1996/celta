#include "cache.h"
#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/Process.h>
#include <llvm/Support/VCSRevision.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Support/xxhash.h>

namespace celta {
using namespace llvm;
namespace path = sys::path;
namespace fs = sys::fs;

std::string digest(StringRef text) {
  auto hash = xxh3_128bits(arrayRefFromStringRef(text));
  return utohexstr(hash.high64, true, 16) + utohexstr(hash.low64, true, 16);
}

std::optional<std::string> cacheDirectory(std::string &error) {
  SmallString<256> directory;
  if (auto chosen = sys::Process::GetEnv("CELTA_CACHE_DIR"))
    directory = *chosen;
  else if (path::cache_directory(directory))
    path::append(directory, "celta");
  else {
    error = "set CELTA_CACHE_DIR to a directory for generic code";
    return std::nullopt;
  }
  auto code = fs::create_directories(directory);
  if (!code)
    code = fs::make_absolute(directory);
  if (!code)
    return directory.str().str();
  error = (directory + ": " + code.message()).str();
  return std::nullopt;
}

std::string programPath() { return fs::getMainExecutable(nullptr, (void *)&digest); }

std::string compilerStamp() {
  fs::file_status status;
  if (fs::status(programPath(), status))
    return {};
  return LLVM_REVISION + std::to_string(status.getSize()) + "." +
         std::to_string(status.getLastModificationTime().time_since_epoch().count());
}

std::error_code replaceFile(StringRef file, StringRef content) {
  auto temporary = (file + ".tmp" + Twine(sys::Process::getProcessId())).str();
  std::error_code error;
  {
    raw_fd_ostream out(temporary, error);
    if (error)
      return error;
    out << content;
    out.close();
    error = out.error();
    out.clear_error();
  }
  if (!error)
    error = fs::rename(temporary, file);
  if (error)
    fs::remove(temporary);
  return error;
}
} // namespace celta
