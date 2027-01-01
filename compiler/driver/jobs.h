#pragma once
#include "bridge.h"
#include "build.h"
#include <set>

namespace celta::jobs {
using Args = std::vector<std::string>;
struct Job {
  std::string output, command, target;
  Args args, outputs, files, order;
  size_t priority = SIZE_MAX;
  int kind = Tool;
  bool selected = true, keep = false;
  std::set<size_t> inputs;
};
bool shareNativeObjects(std::vector<Job> &jobs, llvm::ArrayRef<llvm::StringRef> keepThin);
size_t precompile(std::vector<Job> &jobs, llvm::StringRef header, llvm::StringRef root = "");
int schedule(std::vector<Job> &jobs, unsigned workers, llvm::function_ref<int(size_t)> current,
             llvm::function_ref<int(size_t, unsigned)> run);
} // namespace celta::jobs
