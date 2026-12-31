#!/bin/sh
set -eu
celta=$1
cc=$2
dwarfdump="$(dirname "$cc")/llvm-dwarfdump"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"

cat >debug_unit.c <<'EOF'
#include <std/task.h>

namespace calc {
  generic<T>
  typedef struct {
    T value;
  } Box;

  generic<T>
  impl Box<T> {
    T read(const Self* self) {
      return self->value;
    }
  }

  generic<T>
  T identity(T x) {
    return x;
  }

  int add(int a, int b) {
    return a + b;
  }
}

typedef struct {
  int base;
} Offset;

impl Offset {
  int shift(const Self* self, int delta) {
    return self->base + delta;
  }
}

interface Meter {
  int measure(const Self* self);
}

impl Meter for Offset {
  int measure(const Self* self) {
    return self->shift(1);
  }
}

generic<M: Meter>
int sample(const M* m) {
  return m->measure();
}

static int job(int x) {
  return x * 2;
}

int main(void) {
  calc::Box<int> b = {calc::identity(10)};
  Offset off = {calc::add(b.read(), 5)};
  std::Direct io = {};
  auto f = io.async(job, sample(&off));
  if (f.await() != 32) {
    return 1;
  }
  return 0;
}
EOF

"$celta" compile debug_unit.c -g -O0 -o debug_unit.o
"$dwarfdump" --verify debug_unit.o >/dev/null
"$dwarfdump" --debug-info debug_unit.o >info.txt
"$dwarfdump" --debug-line debug_unit.o >line.txt

grep -q 'DW_TAG_subprogram' info.txt
grep -q 'DW_AT_decl_line' info.txt
grep -q 'debug_unit\.c' line.txt
for sym in celta.ns.4_calc_add celta_read_ celta_shift_ celta_measure_ celta_sample_ celta_run_ main; do
    grep -q "$sym" info.txt || {
        echo "missing DWARF symbol $sym" >&2
        exit 1
    }
done

"$celta" cc -fcelta -g -O0 debug_unit.c "$CELTA_STD" -o debug_prog
./debug_prog
