#pragma once
#include <llvm/ADT/StringRef.h>
#include <string>

// The folder with the compile_commands.json of a project: its root, or else the build tree that was
// configured last. Empty if there is none.
std::string findDatabase(llvm::StringRef root);
