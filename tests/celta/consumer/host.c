#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    void *module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!module) {
        fprintf(stderr, "%s\n", dlerror());
        return 2;
    }
    int (*render)(uint64_t, uint8_t*) = (int (*)(uint64_t, uint8_t*))dlsym(module, "render");
    uint8_t slot = 0;
    int failed = !render || render(UINT64_MAX, &slot) != 1 || slot != 42 ||
                 render(1, &slot) != 1 || slot || render(2, &slot) != -1;
    return dlclose(module) || failed;
}
