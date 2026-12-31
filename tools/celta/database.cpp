#include "database.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include <vector>

using namespace llvm;
namespace fs = llvm::sys::fs;

static std::vector<std::string> folders(StringRef parent) {
  std::vector<std::string> found;
  std::error_code error;
  for (fs::directory_iterator it(parent, error), end; it != end && !error; it.increment(error))
    if (fs::is_directory(it->path()))
      found.push_back(it->path());
  return found;
}

std::string findDatabase(StringRef root) {
  constexpr StringRef name = "/compile_commands.json";
  if (fs::exists(root + name))
    return root.str();
  std::vector<std::pair<sys::TimePoint<>, std::string>> trees;
  auto add = [&](const std::string &folder) {
    fs::file_status status;
    if (!fs::status(folder + name, status))
      trees.push_back({status.getLastModificationTime(), folder});
  };
  for (auto &folder : folders(root)) {
    auto kind = sys::path::filename(folder);
    if (!kind.starts_with("build") && !kind.starts_with("out") && !kind.starts_with("cmake-build"))
      continue;
    add(folder);
    for (auto &tree : folders(folder))
      add(tree);
  }
  llvm::sort(trees, std::greater());
  SmallString<256> real;
  if (fs::real_path(root, real))
    return {};
  for (auto &[time, folder] : trees) {
    // A tree can build another project, or have no Celta.
    auto text = MemoryBuffer::getFile(folder + name);
    if (text && (*text)->getBuffer().contains("-fcelta") &&
        ((*text)->getBuffer().contains((root + "/").str()) ||
         (*text)->getBuffer().contains((real + "/").str())))
      return folder;
  }
  return {};
}
