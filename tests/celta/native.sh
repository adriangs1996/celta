#!/bin/sh
set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
celta=$1
export CELTA_CACHE_DIR="$d/cache"
cd "$d"
mkdir 'my project'
cd 'my project'
mkdir first second
echo '#define VALUE 5' >second/value.h
echo '#define NAME b"app"' >project.h
cat >build.c <<'C'
#include <celta/build.h>
#include "project.h"
void build(celta::Build* b) {
  auto core = b.static_library(b"core");
  core.source(b"core.c");
  core.flag(b"-Ifirst");
  core.flag(b"-Isecond");
  auto make = b.command(b"generate", b"sh");
  make.input(b"generate.sh");
  make.output(b"a.h");
  make.output(b"b.h");
  make.arg(b"generate.sh");
  make.arg(celta::bytes(make.path()));
  make.arg(celta::bytes(celta::format("%s/b.h",b.out)));
  core.input(celta::bytes(make.path()));
  auto app = b.executable(NAME);
  app.source(b"main.c");
  app.link(core);
  app.link(core);
  auto other = b.executable(b"other");
  other.source(b"main.c");
  other.link(core);
  auto test = b.test(b"example");
  test.source(b"test.c");
  test.link(core);
}
C
cat >generate.sh <<'SH'
echo one >> runs
echo '/* generated */' >"$1"
cp "$1" "$2"
SH
printf '#include <value.h>\nint number(void) { return VALUE; }\n' >core.c
printf '#include <stdio.h>\nint number(void);\nint main(void) { printf("%%d\\n", number()); }\n' >main.c
printf '#include <stdio.h>\nint main(void) { puts("test ran"); }\n' >test.c
out=out/celta-debug
"$celta" build -j1 >log
test "$("$out/app")" = 5
test "$("$out/other")" = 5
test ! -f "$out/example"
test "$(cat runs)" = one
"$celta" build -j8 | grep '0 actions'
"$celta" test -j8 | grep 'test ran'
"$celta" test -j1 | grep 'test ran'
touch -r second/value.h saved
echo '#define VALUE 6' >second/value.h
touch -r saved second/value.h
"$celta" build -j8 --target app
test "$("$out/app")" = 6
test "$("$out/other")" = 5
echo '#define VALUE 8' >first/value.h
"$celta" build -j8
test "$("$out/app")" = 8
rm "$out/b.h"
"$celta" build -j8 | grep '1 actions'
test -f "$out/b.h"
test "$(wc -l <runs)" -eq 2
echo 'int missing(void); int main(void) { return missing(); }' >main.c
if "$celta" build --target app; then exit 1; fi
test "$("$out/app")" = 8
echo 'int main(void) {return 0;}' >main.c
echo '#define NAME b"renamed"' >project.h
"$celta" build -j8 &
pid=$!
"$celta" build -j1
wait "$pid"
"$out/renamed"
if "$celta" build --target missing; then exit 1; fi
echo 'int main(void) {return 9;}' >test.c
rc=0
"$celta" test || rc=$?
test "$rc" = 9
bad() {
    printf '#include <celta/build.h>\n#include <stdlib.h>\n#include <unistd.h>\n#include <signal.h>\nvoid build(celta::Build* b) { %s }\n' "$1" >build.c
    if "$celta" build -j2 >log 2>&1; then cat log; exit 1; fi
    test -s log
}
bad 'exit(0);'
bad 'exit(7);'
bad 'raise(SIGTERM);'
bad 'uint32_t header[3] = {UINT32_MAX}; (void)write(3, header, sizeof header); exit(0);'
grep 'could not load' log
bad 'auto a=b.executable(b"a"); a.source(b"main.c"); a.output(b"../escape");'
test ! -e out/escape
echo mine >"$out/foreign"
bad 'auto a=b.executable(b"foreign"); a.source(b"main.c");'
test "$(cat "$out/foreign")" = mine
ln -s "$d" "$out/symlink"
bad 'auto a=b.executable(b"a"); a.source(b"main.c"); a.output(b"symlink/escape");'
test ! -e "$d/escape"
bad 'auto a=b.executable(b"a"); a.source(b"main.c"); auto c=b.executable(b"c"); c.source(b"main.c"); c.output(b"a");'
bad 'auto a=b.group(b"a"); auto c=b.group(b"c"); a.after(c); c.after(a);'
grep 'cycle' log
bad 'auto a=b.static_library(b"a"); auto c=b.static_library(b"c"); a.link(c); c.link(a);'
grep 'a <- c <- a' log
bad 'auto a=b.executable(b"a"); a.source(b"main.c"); auto c=b.executable(b"c"); c.source(b"main.c"); c.output(b"a/c");'
cat >build.c <<'C'
#include <celta/build.h>
void build(celta::Build* b) {
  auto app = b.executable(b"clock");
  app.source(b"clock.c");
}
C
echo '#include <stdio.h>
int main(void) { puts(__TIME__); }' >clock.c
"$celta" build
if "$celta" build | grep '0 actions'; then exit 1; fi
echo 'int main(void) {return 0;}' >clock.c
"$celta" build
"$celta" build | grep '0 actions'
echo damaged >"$out/clock"
"$celta" build | grep '1 actions'
"$out/clock"
printf 'mine\n' >compile_commands.json
"$celta" build
test "$(cat compile_commands.json)" = mine
if "$celta" build --triple=invalid-test-unknown; then exit 1; fi
"$out/clock"

if [ "$(uname -s)" = Linux ]; then
    if (ulimit -v 131072 && "$out/.celta/configure" 0 0 '' '' "$(pwd -P)" "$out" "$celta" . 3 3>plan); then exit 1; fi
    test ! -s plan
fi

# The linker takes the first library that defines number. Only the order changes.
echo 'int number(void) { return VALUE; }' >value.c
echo '#include <stdio.h>
int number(void); int main(void) { printf("%d", number()); }' >print.c
cat >build.c <<'C'
#include <celta/build.h>
#include "order.h"
void build(celta::Build* b) {
  auto a = b.static_library(b"first");
  auto c = b.static_library(b"second");
  a.source(b"value.c");
  c.source(b"value.c");
  a.flag(b"-DVALUE=42");
  c.flag(SECOND);
  auto app = b.executable(b"print");
  app.source(b"print.c");
  app.link(REVERSE ? c : a);
  app.link(REVERSE ? a : c);
}
C
order() {
    printf '#define SECOND b"-DVALUE=%s"\n#define REVERSE %s\n' "$1" "$2" >order.h
    "$celta" build
}
order 7 false
test "$("$out/print")" = 42
order 7 true | grep '1 actions'
test "$("$out/print")" = 7
order 9 true
test "$("$out/print")" = 9
for f in "$out"/.celta/????????????????????????????????; do printf damaged >"$f"; done
"$celta" build
test "$("$out/print")" = 9
"$celta" build | grep '0 actions'

# A unity build publishes the flags for the included source and tracks edits to it.
cat >build.c <<'C'
#include <celta/build.h>
void build(celta::Build* b) {
  auto tool = b.executable(b"combined");
  tool.source(b"print.c");
  tool.source_flag(b"print.c", b"-include");
  tool.source_flag(b"print.c", celta::bytes(celta::format("%s/value.c", b.root)));
  tool.source_flag(b"print.c", b"-DVALUE=42");
}
C
"$celta" build
test "$("$out/combined")" = 42
grep -Fq -- '"-DVALUE=42","-fsyntax-only","' "$out/compile_commands.json"
grep -q '"file":"[^"]*/my project/value\.c"' "$out/compile_commands.json"
"$celta" build | grep '0 actions'
echo 'int number(void) { return VALUE + 1; }' >value.c
"$celta" build
test "$("$out/combined")" = 43
