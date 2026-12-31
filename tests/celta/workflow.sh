#!/bin/sh
set -eu
celta=$1
cc=$2
src=$3
ar="$(dirname "$cc")/llvm-ar"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"

# 1. Compile from stdin (-x c -).
cat <<'EOF' | "$celta" cc -fcelta -x c - -c -o from_stdin.o
generic<T>
T id(T x) { return x; }
int stdin_val(void) { return id(42); }
EOF
cat >main_stdin.c <<'EOF'
int stdin_val(void);
int main(void) { return stdin_val() != 42; }
EOF
"$celta" cc from_stdin.o main_stdin.c -o from_stdin
./from_stdin

# 2. -include header with Celta declarations.
cat >pre.h <<'EOF'
namespace pre {
  generic<T>
  T twice(T x) { return x + x; }
}
EOF
cat >use_pre.c <<'EOF'
int main(void) { return pre::twice(21) != 42; }
EOF
"$celta" cc -fcelta -include pre.h use_pre.c -o use_pre
./use_pre

# 3. Emit assembly (-S), assemble and link.
"$celta" cc -fcelta -O2 -S -include pre.h use_pre.c -o use_pre.s
test -s use_pre.s
"$celta" cc use_pre.s -o use_pre_asm
./use_pre_asm

# 4. -save-temps produces .i, .s, .o and runs cleanly.
mkdir temps
(
    cd temps
    "$celta" cc -fcelta -save-temps -c ../use_pre.c -include ../pre.h -o use_pre.o
    test -s use_pre.i && test -s use_pre.s && test -s use_pre.o
    "$celta" cc use_pre.o -o use_pre_temps
    ./use_pre_temps
)

# 5. Two-phase preprocessing (-E -> .i -> -c) for Celta and futures (ccache/sccache pattern).
"$celta" cc -fcelta -E -include pre.h use_pre.c -o two_phase.i
"$celta" cc -fcelta -c two_phase.i -o two_phase.o
"$celta" cc two_phase.o -o two_phase
./two_phase
"$celta" cc -fcelta -E "$src/tests/celta/futures/edges.c" -o futures_two_phase.i
"$celta" cc -fcelta -c futures_two_phase.i -o futures_two_phase.o
"$celta" cc futures_two_phase.o "$CELTA_STD" -o futures_two_phase
./futures_two_phase

# 6. Mixed static archive (.a), assembly (.S) and linker flag (-Wl,...).
cat >asm_helper.S <<'EOF'
#if defined(__APPLE__)
.globl _asm_seven
_asm_seven:
#else
.globl asm_seven
.type asm_seven, %function
asm_seven:
#endif
#if defined(__aarch64__)
    mov w0, #7
    ret
#elif defined(__x86_64__)
    movl $7, %eax
    ret
#else
#error unsupported arch
#endif
EOF
cat >lib_part.c <<'EOF'
namespace lib {
  int base(void) { return 35; }
}
EOF
cat >mix_main.c <<'EOF'
namespace lib {
  int base(void);
}
int asm_seven(void);
int main(void) { return lib::base() + asm_seven() != 42; }
EOF
"$celta" cc -c asm_helper.S -o asm_helper.o
"$celta" cc -fcelta -c lib_part.c -o lib_part.o
"$ar" rcs libpart.a lib_part.o
case $(uname) in
    Darwin) wl_flag=-Wl,-dead_strip ;;
    Linux) wl_flag=-Wl,--gc-sections ;;
esac
"$celta" cc -fcelta mix_main.c asm_helper.o libpart.a "$wl_flag" -o mixed
./mixed

# 7. Plain C23 PCH works with -fcelta; Celta state in PCH is not serialized.
cat >plain_pch.h <<'EOF'
typedef int PlainNum;
static inline PlainNum inc_num(PlainNum x) { return x + 1; }
EOF
cat >use_pch.c <<'EOF'
generic<T>
T id(T x) { return x; }
int main(void) { return id(inc_num(41)) != 42; }
EOF
"$celta" cc -fcelta -x c-header plain_pch.h -o plain_pch.h.pch
"$celta" cc -fcelta -include-pch plain_pch.h.pch use_pch.c -o use_pch
./use_pch
