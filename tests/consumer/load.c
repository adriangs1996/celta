#include <dlfcn.h>
#include <stdio.h>

int main(int argc, char** argv) {
  if (argc != 2) {
    return 1;
  }

  void* module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  if (!module) {
    fprintf(stderr, "%s\n", dlerror());
    return 1;
  }

  int (*capture)(int*) = (int (*)(int*))dlsym(module, "celta_capture");
  int value = 40;
  int failed = !capture || capture(&value) != 42 || value != 42;

  return dlclose(module) || failed;
}
