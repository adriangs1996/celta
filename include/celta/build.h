#pragma once
#include <std/span.h>

namespace celta {
  typedef struct Product Product;

  typedef struct {
    [[celta::internal]] Product* product;
  } Target;

  typedef struct {
    bool release;
    bool testing;
    const char* target;
    const char* triple;
    const char* root;
    const char* out;
    const char* compiler;
    const char* library;
    const char* objc;
    const char* test_runner;
  } Build;

  impl Build {
    Target executable(Self* self, std::Bytes name);
    Target static_library(Self* self, std::Bytes name);
    Target module(Self* self, std::Bytes name);
    Target test(Self* self, std::Bytes name);
    Target command(Self* self, std::Bytes name, std::Bytes tool);
    Target group(Self* self, std::Bytes name);
    void precompile(Self* self, std::Bytes header);
    void share_native(Self* self);
  }

  impl Target {
    void source(const Self* self, std::Bytes file);
    void source_flag(const Self* self, std::Bytes file, std::Bytes option);
    void flag(const Self* self, std::Bytes option);
    void public_flag(const Self* self, std::Bytes option);
    void link_flag(const Self* self, std::Bytes option);
    void link(const Self* self, Target library);
    void headers(const Self* self, Target library, bool exported);
    void public_link(const Self* self, Target library);
    void objects(const Self* self, Target library, std::Bytes file);
    void after(const Self* self, Target producer);
    void input(const Self* self, std::Bytes file);
    void output(const Self* self, std::Bytes file);
    void arg(const Self* self, std::Bytes argument);
    void c23(const Self* self);
    void keep_thin(const Self* self);
    void optional(const Self* self);
    const char* path(const Self* self);
    const char* object(const Self* self, std::Bytes file);
  }

  std::Bytes bytes(const char* text);
  const char* format(const char* pattern, ...);
}

void build(celta::Build* b);
