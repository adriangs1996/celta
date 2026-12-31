#include "panel.h"
namespace panel {
  int read(const std::Span<int>* values) {
    return *values->at(0);
  }
}
