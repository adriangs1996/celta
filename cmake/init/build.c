#include <celta/build.h>

void build(celta::Build* b) {
  auto app = b.executable(b"@NAME@");

  app.source(b"src/main.c");
}
