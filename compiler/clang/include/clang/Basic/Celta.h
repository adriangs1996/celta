#pragma once
#include <string>

namespace celta {
inline constexpr char ResultPrefix[] = "result of ";

// A generic body needed for one shape of its arguments.
struct Request {
  std::string generic, shapes, output;
  std::string symbol() const;
};
} // namespace celta
