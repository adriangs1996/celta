#!/bin/sh
set -eu
celta=$1
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
reject() {
    status=0
    "$celta" "$@" 2>log || status=$?
    test "$status" = 1 && test -s log || { cat log; exit 1; }
}
"$celta" cc --version | grep -i clang
cat >client.c <<'EOF'
#ifndef __CELTA__
#error missing dialect
#endif
#include <std/span.h>
int value(void);
int main(void) {
  int n=value();
  std::Span<int> a={&n,1};
  return *a.at(0)!=42;
}
EOF
cat >plain.c <<'EOF'
#ifdef __CELTA__
#error unwanted dialect
#endif
#define b "C"
static_assert(sizeof(b"23") == 4, "ordinary C preprocessing");
int value(void){return 42;}
EOF
"$celta" cc -std=c23 -c plain.c -o plain.o
"$celta" cc -fcelta -E client.c >client.i
grep -q 'int main' client.i
"$celta" cc -fcelta -fsyntax-only client.c
"$celta" cc -fcelta -fPIC -O2 -MMD -MF client.d -c client.c -o client.o
grep -q 'std/span.h' client.d
"$celta" cc plain.o client.o "$CELTA_STD" -o client
./client
"$celta" cc -fcelta client.c plain.o "$CELTA_STD" -o direct
./direct
reject cc -fcelta client.c -o missing
reject cc -std=c23 -fsyntax-only client.c
echo 'struct S { int x; }; int get(struct S *p) { return p.x; }' >member.c
"$celta" cc -fcelta -fsyntax-only member.c
reject cc -std=c23 -fsyntax-only member.c
grep -q 'is a pointer' log
reject cc -fcelta -x c++ -fsyntax-only plain.c
reject cc -fcelta -x objective-c -fsyntax-only plain.c
cp plain.c unit.cpp
reject cc -fcelta -fsyntax-only unit.cpp
echo 'int n;' >valid.c
"$celta" cc -### -std=c23 -c plain.c valid.c 2>log
test "$(grep -c '(in-process)' log)" = 2
reject cc -fno-integrated-cc1 -c valid.c
for language in c++ objective-c objective-c++ cl cuda hip; do
    reject cc -x "$language" -fsyntax-only valid.c
    grep -q 'Celta does not compile' log
done
for option in --analyze --ssaf-list-formats -fmodules-driver -fopenmp -fopenacc; do
    reject cc -fcelta "$option" -c valid.c
done
reject check valid.c -Xclang --ssaf-list-extractors
reject cc -fcelta -E -frewrite-includes valid.c
reject cc -fcelta --target=x86_64-pc-windows-msvc -fsyntax-only valid.c
grep -q 'Darwin or Linux' log
"$celta" cc --target=aarch64-unknown-linux-musl -dumpmachine | grep -q linux-musl
"$celta" cc --target=x86_64-apple-darwin -dumpmachine | grep -q darwin
printf '%s\n' '-fcelta' '-fsyntax-only' >dialect.rsp
"$celta" cc @dialect.rsp client.c
cat >iso_a.c <<'EOF'
namespace shared {
  generic<T>
  typedef struct { T a; } Box;
}
int fa(void) { shared::Box<int> b = {1}; return b.a; }
EOF
cat >iso_b.c <<'EOF'
namespace shared {
  generic<T>
  typedef struct { T b; } Box;
}
int fb(void) { shared::Box<int> b = {2}; return b.b; }
EOF
"$celta" cc -fcelta -c iso_a.c iso_b.c
test -f iso_a.o && test -f iso_b.o
reject cc -fcelta -fsyntax-only "$3/tests/celta/invalid.c"
grep -q "no member named 'find'" log
reject check "$3/tests/celta/invalid.c"
grep -q "no member named 'find'" log
