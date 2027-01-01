#!/bin/sh
set -eu
celta=$1
src=$3
lib=$CELTA_STD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"

# Early pruning must retain startup and indirect calls before function passes.
cat >roots.c <<'EOF'
static int state;
__attribute__((constructor)) static void start(void) { state = 42; }
static int read_state(void) { return state; }
int (*volatile callback)(void) = read_state;
int main(void) { return callback() != 42; }
EOF
"$celta" cc -fcelta -c roots.c -Xclang -fdebug-pass-manager -o roots.o 2>passes
awk '/Running pass: GlobalDCEPass/ { pruned = 1 }
     /Running pass: SROAPass/ { seen = pruned; exit }
     END { exit !seen }' passes
"$celta" cc roots.o -o roots
./roots

cat >api.h <<'EOF'
#ifndef CG_API_H
#define CG_API_H
#include <std/span.h>

namespace math {
  int combine(std::Span<const int> values);
}
#endif
EOF

cat >provider.c <<'EOF'
#include "api.h"

namespace math {
  generic<T>
  T sum_span(std::Span<const T> s) {
    T total = 0;
    for (size_t i = 0; i < s.len; ++i) {
      total += *s.at(i);
    }
    return total;
  }

  int combine(std::Span<const int> values) {
    return sum_span(values);
  }
}
EOF

cat >main.c <<'EOF'
#include "api.h"
#include <std/memory.h>
#include <std/vector.h>

int main(void) {
  std::Heap heap = {};
  std::Vector<int> items = {};
  for (int i = 1; i <= 10; ++i) {
    if (items.push(&heap, i) != std::OK) {
      return 1;
    }
  }
  std::Span<const int> view = {items.data, items.len};
  int result = math::combine(view);
  items.close(&heap);
  return result != 55;
}
EOF

for opt in -Os -O3; do
    "$celta" cc -fcelta "$opt" -c provider.c -o provider.o
    "$celta" cc -fcelta "$opt" -c main.c -o main.o
    "$celta" cc provider.o main.o "$lib" -o client
    ./client
done

# LTO across two Celta translation units.
"$celta" cc -fcelta -O2 -flto -c provider.c -o provider.lto.o
"$celta" cc -fcelta -O2 -flto -c main.c -o main.lto.o
# El SDK de Linux no trae el complemento LTO de GNU ld.
if [ "$(uname)" = Linux ]; then lld=-fuse-ld=lld; else lld=; fi
# shellcheck disable=SC2086
"$celta" cc -flto $lld provider.lto.o main.lto.o "$lib" -o client.lto
./client.lto

# Client ASan + UBSan on Celta code (clean pass + deliberate fault detection).
"$celta" cc -fcelta -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined \
    provider.c main.c "$lib" -o client.asan
./client.asan

# hash_bytes con ASan. Compila sus fuentes porque la biblioteca no lleva instrumentación.
"$celta" cc -fcelta -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all \
    "$src/tests/celta/std/hash.c" "$src/src/std/collections.c" "$src/src/std/text.c" \
    "$src/src/std/memory.c" "$src/src/std/virtual_arena.c" -o hash.asan
./hash.asan

cat >ub_oob.c <<'EOF'
generic<T>
T bad_add(T a, T b) {
  return a + b;
}

int main(void) {
  volatile int x = 2147483647;
  return bad_add((int)x, 1) == 0;
}
EOF
"$celta" cc -fcelta -O1 -g -fno-omit-frame-pointer -fsanitize=undefined -fno-sanitize-recover=all \
    ub_oob.c -o ub_oob
status=0
./ub_oob 2>ub.log || status=$?
test "$status" != 0
grep -qi 'signed integer overflow' ub.log

# Client TSan on multithreaded task test.
"$celta" cc -fcelta -O1 -g -fno-omit-frame-pointer -fsanitize=thread -pthread \
    "$src/tests/celta/std/task.c" "$lib" -o task.tsan
./task.tsan
