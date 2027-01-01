#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/raw_ostream.h"
#include <string>
#include <vector>

using namespace llvm;
namespace fs = llvm::sys::fs;
namespace path = llvm::sys::path;

namespace {
struct Init {
  std::string source, target, name;
  bool update = false, failed = false;
  std::vector<std::string> different;

  static std::string join(const Twine &folder, const Twine &file) {
    return (folder + "/" + file).str();
  }
  static std::string read(const std::string &file) {
    auto text = MemoryBuffer::getFile(file);
    return text ? (*text)->getBuffer().str() : std::string();
  }
  static std::string version() { return StringRef(CELTA_VERSION).rsplit('.').first.str(); }
  void fail(StringRef file, std::error_code error) {
    errs() << "celta: " << file << ": " << error.message() << '\n';
    failed = true;
  }

  // The file of a person is never lost. Those of Celta change only on request.
  void copy(const std::string &from, StringRef to, bool ours) {
    auto original = MemoryBuffer::getFile(from);
    if (!original)
      return fail(from, original.getError());
    auto text = (*original)->getBuffer().str();
    // A program asks for the versions that do not break it.
    for (auto &[mark, value] : {std::pair{StringRef("@NAME@"), name}, {"@VERSION@", version()}})
      for (size_t at = 0; (at = text.find(mark, at)) != std::string::npos;)
        text.replace(at, mark.size(), value);
    auto file = join(target, to);
    bool there = fs::exists(file);
    if (there && (!ours || read(file) == text))
      return;
    if (there && !update)
      return different.push_back(to.str());
    std::error_code error = fs::create_directories(path::parent_path(file));
    if (!error) {
      raw_fd_ostream out(file, error);
      if (!error) {
        out << text;
        out.close();
        error = out.error();
        out.clear_error();
      }
    }
    if (error)
      return fail(file, error);
    outs() << (there ? "  actualizado  " : "  creado       ") << to << '\n';
  }

  void copyFolder(StringRef from, StringRef to) {
    std::error_code error;
    std::vector<std::string> files;
    for (fs::recursive_directory_iterator it(from, error), end; it != end && !error; it.increment(error))
      if (it->type() == fs::file_type::regular_file)
        files.push_back(it->path());
    if (error)
      return fail(from, error);
    llvm::sort(files);
    for (auto &file : files)
      copy(file, join(to, StringRef(file).drop_front(from.size() + 1)), true);
  }

  // Claude Code looks for the guides in a folder of its own.
  void linkSkills() {
    auto own = join(target, ".claude/skills");
    auto add = [&](const std::string &link, const Twine &to) {
      if (fs::exists(link) || fs::is_symlink_file(link))
        return;
      if (auto error = fs::create_directories(path::parent_path(link)))
        return fail(link, error);
      if (auto error = fs::create_link(to, link))
        return fail(link, error);
      outs() << "  enlazado     " << StringRef(link).drop_front(target.size() + 1) << '\n';
    };
    if (!fs::exists(own))
      return add(own, "../.agents/skills");
    if (fs::equivalent(own, join(target, ".agents/skills")))
      return;
    std::error_code error;
    for (fs::directory_iterator it(join(source, "skills"), error), end; it != end && !error; it.increment(error)) {
      auto skill = path::filename(it->path());
      add(join(own, skill), "../../.agents/skills/" + skill);
    }
  }

  int run() {
    if (auto error = fs::create_directories(target)) {
      fail(target, error);
      return 1;
    }
    bool legacy = fs::exists(join(target, "CMakeLists.txt"));
    if (legacy)
      copy(join(source, "init/celta.cmake"), "cmake/celta.cmake", true);
    if (!legacy && !fs::exists(join(target, "build.c"))) {
      copy(join(source, "init/build.c"), "build.c", false);
      copy(join(source, "init/main.c"), "src/main.c", false);
      copy(join(source, "init/gitignore"), ".gitignore", false);
    }
    copyFolder(join(source, "skills"), ".agents/skills");
    linkSkills();
    if (failed)
      return 1;
    if (!different.empty()) {
      outs() << "\nTienen cambios o son de otra versión. `celta init --update` los sustituye:\n";
      for (auto &file : different)
        outs() << "  " << file << '\n';
    }
    if (legacy && !StringRef(read(join(target, "CMakeLists.txt"))).contains("celta.cmake"))
      outs() << "\nEn CMakeLists.txt añade\n\n"
                "  include(cmake/celta.cmake)                      # antes de project()\n"
                "  find_package(CELTA "
             << version() << " REQUIRED)                # después de project()\n"
                "  target_link_libraries(tu_objetivo PRIVATE CELTA::std)\n\n"
                "Los objetivos que no enlazan CELTA::std siguen siendo C.\n";
    if (legacy && !StringRef(read(join(target, ".gitignore"))).contains("compile_commands.json"))
      outs() << "\nEn .gitignore añade /compile_commands.json, que CMake enlaza en la raíz.\n";
    outs() << "\nCompila con\n\n  "
           << (legacy ? "cmake --fresh -B build && cmake --build build" : "celta build") << '\n';
    return 0;
  }
};
} // namespace

int initProject(StringRef installation, ArrayRef<char *> arguments) {
  Init init;
  SmallString<256> target;
  for (StringRef argument : arguments) {
    if (argument == "--update")
      init.update = true;
    else if (argument.starts_with("-") || !target.empty()) {
      errs() << "Uso: celta init [--update] [carpeta]\n";
      return 2;
    } else
      target = argument;
  }
  if (target.empty())
    target = ".";
  if (auto error = fs::make_absolute(target)) {
    errs() << "celta: " << error.message() << '\n';
    return 1;
  }
  path::remove_dots(target, true);
  init.source = (installation + "/share/celta").str();
  init.target = target.str().str();
  for (char c : path::filename(target))
    init.name += isAlnum(c) || c == '_' || c == '-' ? c : '_';
  // CMake reserves these names for targets of its own.
  if (init.name.empty() || is_contained({"test", "all", "install", "clean", "help", "package"}, init.name))
    init.name = "app";
  return init.run();
}
