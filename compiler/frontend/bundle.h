#pragma once
#include <llvm/ADT/StringRef.h>
#include <llvm/TargetParser/Triple.h>
#include <string>
#include <vector>

namespace llvm {
class Module;
}
namespace celta {
// A module with separate bodies carries what the linker needs to compile them
// for other shapes: its preprocessed text and its options.
struct Bundle {
  std::string unit;
  std::vector<std::string> options, generics;
  std::string text;

  std::string pack() const;
  // Consumes one bundle. Several can follow each other in a section.
  static bool unpack(llvm::StringRef &data, Bundle &bundle);
};

enum class Section { Requests, Bodies, Exported };
llvm::StringRef sectionName(const llvm::Triple &, Section);
void embed(llvm::Module &, Section, llvm::StringRef data);
} // namespace celta
