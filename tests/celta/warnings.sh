#!/bin/sh
set -eu
celta=$1
src=$3/tests/celta/strict/negative.c
log=$(mktemp)
trap 'rm -f "$log"' EXIT
reject() {
    status=0
    "$celta" check "$src" -Werror "$@" 2>"$log" || status=$?
    test "$status" = 1 || { cat "$log"; exit 1; }
}
reject -Wmissing-prototypes
grep -q 'no previous prototype' "$log"
reject -Wlifetime-safety -Xclang=-fexperimental-lifetime-safety-c
grep -q 'lifetime-safety-return-stack-addr' "$log"
reject -Wmissing-prototypes -Wunsafe-buffer-usage -Wlifetime-safety -Xclang=-fexperimental-lifetime-safety-c
grep -q 'no previous prototype' "$log"
grep -q 'unsafe buffer access' "$log"
grep -q 'lifetime-safety-return-stack-addr' "$log"
grep -q 'in instantiation of Celta function' "$log"

tmp=$(mktemp -d)
trap 'rm -rf "$log" "$tmp"' EXIT
cat >"$tmp/pattern_vs_instance.c" <<'EOF'
generic<T>
T dead_generic(T unused) {
  T uninit;
  if (unused > 0) {
    return uninit;
  }
}

generic<T>
T live_generic(T unused, int cond) {
  T uninit;
  if (cond) {
    return uninit;
  }
}

int main(void) {
  return live_generic(1, 1);
}
EOF
"$celta" check "$tmp/pattern_vs_instance.c" -Wmissing-prototypes -Wno-return-type -Wno-uninitialized -Werror
for flag in return-type uninitialized; do
    status=0
    "$celta" check "$tmp/pattern_vs_instance.c" "-W$flag" "-Werror=$flag" 2>"$log" || status=$?
    test "$status" = 1 || { cat "$log"; exit 1; }
    grep -q 'in instantiation of Celta function' "$log"
    if grep -q 'dead_generic' "$log"; then cat "$log"; exit 1; fi
done
status=0
"$celta" check "$tmp/pattern_vs_instance.c" -Wunused-parameter -Werror=unused-parameter 2>"$log" || status=$?
test "$status" = 1 || { cat "$log"; exit 1; }
grep -q "unused parameter 'unused'" "$log"

cat >"$tmp/static.c" <<'EOF'
generic<T>
static T identity(T value) {
  return value;
}

typedef struct {
  int n;
} Value;

impl Value {
  static int get(Self* self) {
    return self.n;
  }
}

static int unused(void) { // expected-warning {{unused function 'unused'}}
  return 0;
}

int main(void) {
  Value v = {0};

  return v.get();
}
EOF
"$celta" check "$tmp/static.c" -Wunused-function -Xclang -verify
