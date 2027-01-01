#define _POSIX_C_SOURCE 200809L
#include "bridge.h"
#include <celta/build.h>
#include <std/memory.h>
#include <std/vector.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace celta {
  typedef std::Vector<const char*> Strings;
  typedef std::Vector<Product*> Products;

  typedef struct {
    const char* file;
    Strings flags;
  } Source;

  struct Product {
    const char* name;
    int kind;
    bool plain, test, optional, keep;
    Strings outputs, inputs, order, args, flags, visible, linker, members;
    std::Vector<Source> sources;
    Products links, exported, imports, predecessors;
    size_t visited;
    Product* parent;
    bool active;
  };

  static std::VirtualArena arena;
  static std::MovingArena memory = {&arena};
  static Products products;
  static Build project;
  static const char* header = "";
  static bool share;
  static size_t generation;

  static void fail(const char* message, const char* name) {
    fprintf(stderr, "celta: %s: %s\n", message, name);
    exit(1);
  }

  static void* allocate(size_t size) {
    void* data = arena.alloc(size, alignof(max_align_t)).data;
    if (!data) {
      fail("out of memory", "build.c");
    }

    return data;
  }

  std::Bytes bytes(const char* text) {
    return (std::Bytes){(const uint8_t*)text, strlen(text)};
  }

  const char* format(const char* pattern, ...) {
    va_list args;

    va_start(args, pattern);
    int size = vsnprintf(nullptr, 0, pattern, args);

    va_end(args);
    if (size < 0) {
      fail("invalid format", pattern);
    }

    char* result = allocate((size_t)size + 1);

    va_start(args, pattern);
    int used = vsnprintf(result, (size_t)size + 1, pattern, args);

    va_end(args);
    if (used != size) {
      fail("format failed", pattern);
    }

    return result;
  }

  static const char* copy(std::Bytes value) {
    if (value.len > UINT32_MAX || (value.len && (!value.data || memchr(value.data, 0, value.len)))) {
      fail("invalid string", "build.c");
    }

    char* result = allocate(value.len + 1);

    if (value.len) {
      memcpy(result, value.data, value.len);
    }

    result[value.len] = 0;
    return result;
  }

  static const char* absolute(const char* file) {
    return *file == '/' ? file : format("%s/%s", project.root, file);
  }

  static void require(std::Status result) {
    if (result != std::OK) {
      fail("out of memory", "build.c");
    }
  }

  static void add(Strings* list, const char* item) {
    require(list.push(&memory, item));
  }

  static void extend(Strings* list, Strings other) {
    for (size_t i = 0; i < other.len; ++i) {
      add(list, other.data[i]);
    }
  }

  static Target create(std::Bytes name, int kind) {
    Product* p = allocate(sizeof(Product));

    p.name = copy(name);
    if (!*p.name || strchr(p.name, '/')) {
      fail("invalid target", p.name);
    }

    for (size_t i = 0; i < products.len; ++i) {
      if (!strcmp(products.data[i].name, p.name)) {
        fail("duplicate target", p.name);
      }
    }

    p.kind = kind;
    require(products.push(&memory, p));
    return (Target){p};
  }

  impl Build {
    Target executable(Self* self, std::Bytes name) {
      return create(name, Link);
    }

    Target static_library(Self* self, std::Bytes name) {
      return create(name, Archive);
    }

    Target module(Self* self, std::Bytes name) {
      auto target = create(name, Link);

      target.link_flag(b"-shared");
      target.output(bytes(format("lib%s.so", target.product.name)));
      return target;
    }

    Target test(Self* self, std::Bytes name) {
      auto target = create(name, Link);

      target.product.test = true;
      // Adding tests must not change the representation of production libraries.
      target.product.keep = true;
      return target;
    }

    Target command(Self* self, std::Bytes name, std::Bytes tool) {
      auto target = create(name, Tool);

      target.arg(tool);
      return target;
    }

    Target group(Self* self, std::Bytes name) {
      return create(name, Group);
    }

    void precompile(Self* self, std::Bytes file) {
      header = absolute(copy(file));
    }

    void share_native(Self* self) {
      share = true;
    }
  }

  static const char* path_of(Product* p) {
    if (p.outputs.len) {
      return p.outputs.data[0];
    }

    if (p.kind == Tool) {
      fail("missing output", p.name);
    }

    if (p.kind == Archive) {
      return format("%s/lib%s.a", project.out, p.name);
    }

    if (p.kind == Group) {
      return format("%s/.groups/%s", project.out, p.name);
    }

    return format("%s/%s", project.out, p.name);
  }

  static const char* object_of(Product* p, const char* file) {
    const char* base = strrchr(file, '/');

    for (size_t i = 0; i < p.sources.len; ++i) {
      if (!strcmp(p.sources.data[i].file, file)) {
        return format("%s/obj/%s/%zu/%s.o", project.out, p.name, i, base ? base + 1 : file);
      }
    }

    fail("unknown object", file);
    return nullptr;
  }

  impl Target {
    void source(const Self* self, std::Bytes file) {
      require(self.product.sources.push(&memory, (Source){.file = copy(file)}));
    }

    void source_flag(const Self* self, std::Bytes file, std::Bytes option) {
      const char* path = copy(file);

      for (size_t i = 0; i < self.product.sources.len; ++i) {
        Source* source = self.product.sources.at(i);
        if (!strcmp(path, source.file)) {
          add(&source.flags, copy(option));
          return;
        }
      }

      fail("unknown source", path);
    }

    void flag(const Self* self, std::Bytes option) {
      add(&self.product.flags, copy(option));
    }

    void public_flag(const Self* self, std::Bytes option) {
      const char* value = copy(option);

      add(&self.product.flags, value);
      add(&self.product.visible, value);
    }

    void link_flag(const Self* self, std::Bytes option) {
      add(&self.product.linker, copy(option));
    }

    void headers(const Self* self, Target lib, bool exported) {
      require(self.product.imports.push(&memory, lib.product));
      if (exported) {
        require(self.product.exported.push(&memory, lib.product));
      }
    }

    void link(const Self* self, Target lib) {
      self.headers(lib, false);
      require(self.product.links.push(&memory, lib.product));
    }

    void public_link(const Self* self, Target lib) {
      self.link(lib);
      require(self.product.exported.push(&memory, lib.product));
    }

    void objects(const Self* self, Target lib, std::Bytes file) {
      if (file.len) {
        add(&self.product.members, lib.object(file));
      } else {
        for (size_t i = 0; i < lib.product.sources.len; ++i) {
          add(&self.product.members, object_of(lib.product, lib.product.sources.data[i].file));
        }
      }
    }

    void after(const Self* self, Target producer) {
      require(self.product.predecessors.push(&memory, producer.product));
    }

    void input(const Self* self, std::Bytes file) {
      add(&self.product.inputs, absolute(copy(file)));
    }

    void output(const Self* self, std::Bytes file) {
      add(&self.product.outputs, format("%s/%s", project.out, copy(file)));
    }

    void arg(const Self* self, std::Bytes argument) {
      add(&self.product.args, copy(argument));
    }

    void c23(const Self* self) {
      self.product.plain = true;
    }

    void keep_thin(const Self* self) {
      self.product.keep = true;
    }

    void optional(const Self* self) {
      self.product.optional = true;
    }

    const char* path(const Self* self) {
      return path_of(self.product);
    }

    const char* object(const Self* self, std::Bytes file) {
      return object_of(self.product, copy(file));
    }
  }

  static FILE* stream;

  static void number(uint32_t n) {
    if (fwrite(&n, sizeof(n), 1, stream) != 1) {
      fail("writing build graph", "build.c");
    }
  }

  static void string(const char* word) {
    size_t n = strlen(word);
    if (n > UINT32_MAX) {
      fail("argument too long", "build.c");
    }

    number((uint32_t)n);
    if (fwrite(word, 1, n, stream) != n) {
      fail("writing build graph", "build.c");
    }
  }

  static void strings(Strings list) {
    number((uint32_t)list.len);
    for (size_t i = 0; i < list.len; ++i) {
      string(list.data[i]);
    }
  }

  static void action(Product* p, int kind, bool selected, Strings outputs, Strings inputs, Strings order, Strings args) {
    number(kind + 1);
    number(selected);
    number(p.keep);
    string(p.name);
    strings(outputs);
    strings(inputs);
    strings(order);
    strings(args);
  }

  static void includes(Products libs, Strings* flags) {
    for (size_t i = 0; i < libs.len; ++i) {
      Product* lib = libs.data[i];
      if (lib.visited == generation) {
        continue;
      }

      lib.visited = generation;
      extend(flags, lib.visible);
      includes(lib.exported, flags);
    }
  }

  static void dependencies(Product* p, Products* result, Product* parent) {
    if (p.active) {
      fprintf(stderr, "celta: dependency cycle: %s", p.name);
      for (auto item = parent; item != p; item = item.parent) {
        fprintf(stderr, " <- %s", item.name);
      }

      fprintf(stderr, " <- %s\n", p.name);
      exit(1);
    }

    p.parent = parent;
    if (p.visited == generation) {
      return;
    }

    p.active = true;
    for (size_t i = p.links.len; i; --i) {
      dependencies(p.links.data[i - 1], result, p);
    }

    p.active = false;
    p.visited = generation;
    require(result.push(&memory, p));
  }

  static Strings one(const char* file) {
    Strings list = {};

    add(&list, file);
    return list;
  }

  static void expand(Product* p, bool selected) {
    for (size_t i = 0; i < p.predecessors.len; ++i) {
      add(&p.order, path_of(p.predecessors.data[i]));
    }

    if (!p.outputs.len) {
      add(&p.outputs, path_of(p));
    }

    if (p.kind == Tool || p.kind == Group) {
      action(p, p.kind, selected, p.outputs, p.inputs, p.order, p.args);
      return;
    }

    Strings flags = {};

    add(&flags, "cc");
    add(&flags, "-std=c23");
    add(&flags, "-fPIC");
    add(&flags, project.release ? "-O3" : "-O0");
    add(&flags, project.release ? "-DNDEBUG" : "-g");
    if (strcmp(project.triple, "")) {
      add(&flags, format("--target=%s", project.triple));
    }

    extend(&flags, p.flags);
    ++generation;
    includes(p.imports, &flags);
    Strings members = {};

    if (p.kind == Archive) {
      extend(&members, p.members);
    }

    for (size_t i = 0; i < p.sources.len; ++i) {
      Source source = p.sources.data[i];
      const char* file = absolute(source.file);
      const char* obj = object_of(p, source.file);
      Strings args = {};

      extend(&args, flags);
      const char* suffix = strrchr(file, '.');
      if (suffix && !strcmp(suffix, ".m")) {
        args.data[0] = project.objc ? project.objc : "clang";
        add(&args, "-fobjc-arc");
      } else if (!p.plain) {
        add(&args, "-fcelta");
      }

      extend(&args, source.flags);
      add(&args, "-o");
      add(&args, obj);
      add(&args, "-c");
      add(&args, file);
      Strings inputs = one(file);

      extend(&inputs, p.inputs);
      action(p, Object, false, one(obj), inputs, p.order, args);
      add(&members, obj);
    }

    if (p.kind == Link) {
      extend(&members, p.members);
    }

    if (!members.len) {
      fail("target without objects", p.name);
    }

    Strings args = {};
    Strings inputs = {};

    extend(&inputs, members);
    extend(&inputs, p.inputs);
    if (p.kind == Link) {
      add(&args, project.compiler);
      add(&args, "cc");
      add(&args, project.release ? "-O3" : "-O0");
      if (*project.triple) {
        add(&args, format("--target=%s", project.triple));
      }

      extend(&args, members);
      Products deps = {};

      ++generation;
      dependencies(p, &deps, nullptr);
      for (size_t i = 0; i < p.links.len; ++i) {
        if (p.links.data[i].kind == Group) {
          continue;
        }

        const char* path = path_of(p.links.data[i]);

        add(&args, path);
        add(&inputs, path);
      }

      for (size_t i = deps.len - 1; i; --i) {
        Product* lib = deps.data[i - 1];
        bool direct = false;

        for (size_t j = 0; j < p.links.len; ++j) {
          direct |= p.links.data[j] == lib;
        }

        if (!direct && lib.kind != Group) {
          const char* path = path_of(lib);

          add(&args, path);
          add(&inputs, path);
        }

        extend(&args, lib.linker);
      }

      extend(&args, p.linker);
      if (!p.plain) {
        const char* variant = "";

        for (size_t i = 0; i < args.len; ++i) {
          if (strstr(args.data[i], "-fsanitize=address")) {
            variant = ".address";
          }

          if (strstr(args.data[i], "-fsanitize=thread")) {
            variant = ".thread";
          }
        }

        add(&args, format("%s/libcelta_std%s.a", project.library, variant));
      }

      add(&args, "-o");
      add(&args, path_of(p));
    } else {
      extend(&args, members);
    }

    action(p, p.kind, selected && !(p.test && project.testing), p.outputs, inputs, p.order, args);
    if (p.test && project.testing) {
      Strings run = {};

      if (project.test_runner) {
        add(&run, project.test_runner);
      }

      add(&run, path_of(p));
      extend(&run, p.args);
      action(p, Test, selected, {}, p.outputs, {}, run);
    }
  }

  int configure(int argc, char** argv) {
    if (argc != 10 || arena.init((size_t)1 << 30) != std::OK) {
      return 1;
    }

    defer {
      (void)arena.close();
    }

    project = (Build){*argv[1] == '1', *argv[2] == '1', argv[3], argv[4], argv[5], argv[6], argv[7], argv[8]};
    build(&project);
    Products checked = {};

    ++generation;
    for (size_t i = 0; i < products.len; ++i) {
      dependencies(products.data[i], &checked, nullptr);
    }

    stream = fdopen(atoi(argv[9]), "wb");
    if (!stream) {
      return 1;
    }

    number(CELTA_PLAN_VERSION);
    string(header);
    number(share);
    bool found = false;

    for (size_t i = 0; i < products.len; ++i) {
      Product* p = products.data[i];
      bool selected = *project.target ? !strcmp(p.name, project.target) : !p.optional && p.test == project.testing;
      if (selected && project.testing && !p.test) {
        fail("not a test", p.name);
      }

      found |= selected;
      expand(p, selected);
    }

    if (!found && (*project.target || !products.len)) {
      fail("unknown or empty target", project.target);
    }

    number(0);
    return fclose(stream) != 0;
  }
}

int main(int argc, char** argv) {
  return celta::configure(argc, argv);
}
