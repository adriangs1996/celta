#include "database.h"
#include "clang/Basic/Version.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/raw_ostream.h"
#include <cerrno>
#include <cstring>
#include <unistd.h>

int formatFiles(llvm::ArrayRef<char *> paths);
int initProject(llvm::StringRef installation, llvm::ArrayRef<char *> arguments);

int main(int argc, char **argv) {
  llvm::StringRef command = argc > 1 ? argv[1] : "";
  if (command == "format")
    return formatFiles({argv + 2, static_cast<size_t>(argc - 2)});
  if (command == "--version") {
    llvm::outs() << "Celta " CELTA_VERSION " · Clang " CLANG_VERSION_STRING
                    "\n";
    return 0;
  }
  std::string self = llvm::sys::fs::getMainExecutable(argv[0], (void *)&main);
  llvm::SmallString<256> compiler;
  if (llvm::sys::fs::real_path(self, compiler))
    compiler = self;
  if (command == "init")
    return initProject(llvm::sys::path::parent_path(llvm::sys::path::parent_path(compiler)),
                       {argv + 2, static_cast<size_t>(argc - 2)});
  // An editor asks before it trusts the commands.
  if (command == "lsp" && argc > 2 && llvm::StringRef(argv[2]) == "--where") {
    llvm::SmallString<256> root(argc > 3 ? argv[3] : ".");
    if (llvm::sys::fs::make_absolute(root))
      return 1;
    llvm::sys::path::remove_dots(root, true);
    auto found = findDatabase(root);
    if (!found.empty())
      llvm::outs() << found << '\n';
    return found.empty();
  }
  if ((command != "check" && command != "compile" && command != "emit-llvm" &&
       command != "cc" && command != "lsp" && command != "batch" && command != "build" && command != "test") ||
      ((command == "lsp" || command == "batch") ? argc > 3 : (command != "build" && command != "test" && argc < 3))) {
    llvm::errs()
        << "Uso: celta init [--update] [carpeta]\n"
           "     celta {check|compile|emit-llvm} archivo.c [opciones]\n"
           "     celta cc [-fcelta [-fcelta-index]] [opciones]\n"
           "     celta {build|test} [--release] [-jN] [--target nombre] [--triple=destino]\n"
           "     celta build [-jN] [--shared-native [--keep-thin=archivo.a]] [--pch=cabecera] directorio-de-compilación\n"
           "     celta batch [-jN] < comandos.txt\n"
           "     celta lsp [--where] [directorio-de-compilación]\n"
           "     celta format [--check] archivo... | -\n"
           "     celta --version\n";
    return command == "--help" ? 0 : 2;
  }
  llvm::sys::path::remove_filename(compiler);
  llvm::sys::path::append(compiler, "..", CELTA_LIBEXEC_DIR, "celta-compiler");
  llvm::SmallVector<char *, 16> args;
  args.reserve(static_cast<size_t>(argc) + 1);
  args.push_back(const_cast<char *>(compiler.c_str()));
  for (int i = 1; i < argc; ++i)
    args.push_back(argv[i]);
  args.push_back(nullptr);
  execv(compiler.c_str(), args.data());
  llvm::errs() << "celta: cannot execute " << compiler << ": "
               << std::strerror(errno) << '\n';
  return 2;
}
