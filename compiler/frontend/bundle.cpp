#include "bundle.h"
#include <llvm/ADT/StringExtras.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/Compression.h>
#include <llvm/Support/Error.h>
#include <llvm/Transforms/Utils/ModuleUtils.h>

namespace celta {
using namespace llvm;

std::string Bundle::pack() const {
  SmallVector<uint8_t> packed;
  auto raw = arrayRefFromStringRef(text);
  bool zstd = compression::zstd::isAvailable();
  if (zstd)
    compression::zstd::compress(raw, packed);
  else
    packed.assign(raw.begin(), raw.end());
  std::string out;
  raw_string_ostream os(out);
  os << "celta 1\n" << unit << "\n" << options.size() << "\n";
  for (auto &option : options)
    os << option << "\n";
  os << generics.size() << "\n";
  for (auto &generic : generics)
    os << generic << "\n";
  os << text.size() << "\n" << packed.size() << "\n" << zstd << "\n"
     << toStringRef(packed);
  return out;
}

bool Bundle::unpack(StringRef &data, Bundle &bundle) {
  auto line = [&] {
    auto [first, rest] = data.split('\n');
    data = rest;
    return first;
  };
  auto number = [&](size_t &n) { return !line().getAsInteger(10, n); };
  if (line() != "celta 1")
    return false;
  bundle.unit = line();
  for (auto *list : {&bundle.options, &bundle.generics}) {
    size_t n;
    if (!number(n) || n > data.size())
      return false;
    while (n--)
      list->push_back(line().str());
  }
  size_t size, packed, zstd;
  if (!number(size) || !number(packed) || !number(zstd) || packed > data.size())
    return false;
  bundle.payload = data.take_front(packed);
  bundle.size = size;
  bundle.compressed = zstd;
  data = data.drop_front(packed);
  return true;
}

bool Bundle::expand() {
  if (!text.empty())
    return true;
  if (!compressed) {
    text = std::move(payload);
    return true;
  }
  SmallVector<uint8_t> raw;
  if (auto error = compression::zstd::decompress(arrayRefFromStringRef(payload), raw, size)) {
    consumeError(std::move(error));
    return false;
  }
  text = toStringRef(raw);
  payload.clear();
  return true;
}

StringRef sectionName(const Triple &triple, Section section) {
  bool macho = triple.isOSBinFormatMachO();
  switch (section) {
  case Section::Requests:
    return macho ? "__celta_req" : ".celta.requests";
  case Section::Bodies:
    return macho ? "__celta_mod" : ".celta.bodies";
  case Section::Exported:
    return macho ? "__celta_exp" : ".celta.exported";
  }
  llvm_unreachable("unknown section");
}

void embed(Module &M, Section section, StringRef data) {
  auto &triple = M.getTargetTriple();
  auto name = sectionName(triple, section).str();
  auto *value = ConstantDataArray::getString(M.getContext(), data, false);
  auto *global = new GlobalVariable(M, value->getType(), true, GlobalValue::PrivateLinkage,
                                    value, "celta.embedded");
  global->setAlignment(Align(1));
  // A red zone would become part of the data.
  GlobalValue::SanitizerMetadata plain;
  plain.NoAddress = plain.NoHWAddress = true;
  global->setSanitizerMetadata(plain);
  // Only a library keeps them after linking.
  bool keep = section == Section::Exported;
  if (triple.isOSBinFormatMachO())
    name = keep ? "__TEXT," + name + ",regular,no_dead_strip"
                : "__DWARF," + name + ",regular,debug";
  else if (!keep)
    global->setMetadata(LLVMContext::MD_exclude, MDNode::get(M.getContext(), {}));
  global->setSection(name);
  appendToCompilerUsed(M, global);
}
} // namespace celta
