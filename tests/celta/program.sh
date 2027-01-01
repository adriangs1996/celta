#!/bin/sh
set -eu
celta=$1
bin=$(dirname "$2")
src=$3
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
export CELTA_CACHE_DIR="$tmp/cache"
count() { find "$CELTA_CACHE_DIR" -name '*.o' | wc -l | tr -d ' '; }

echo 'int main(void) { return 0; }' >empty.c
"$celta" cc -### -c empty.c 2>flags
grep -q '"-O3"' flags
echo -O0 >debug.rsp
"$celta" cc -### -c @debug.rsp empty.c 2>flags
grep -q '"-O0"' flags
if grep -q '"-O3"' flags; then exit 1; fi

# An unselected member must not start an unbounded chain of specializations.
mkdir -p "$CELTA_CACHE_DIR"
"$celta" compile "$src/tests/celta/separate/deep.c" -Dmain=unused_entry -o unused.o
"$bin/llvm-ar" rcs libunused.a unused.o
"$celta" cc empty.c libunused.a "$CELTA_STD" -o empty
./empty
test "$(count)" = 0
echo 'int unused_entry(void); int main(void) { return unused_entry(); }' >live.c
if "$celta" cc live.c libunused.a -o live 2>log; then exit 1; fi
grep -q 'keeps asking for larger types' log

# An archive can supply a deferred main, but it may also stay unused.
"$celta" compile "$src/tests/celta/results/use.c" -o use.o
cp use.o saved.o
"$celta" compile "$src/tests/celta/results/use.c" -o use.o
cmp saved.o use.o
"$celta" compile "$src/tests/celta/results/parser.c" -o parser.o
"$bin/llvm-ar" rcs libconsumer.a use.o
export CELTA_CACHE_DIR="$tmp/consumer-cache"
"$celta" cc empty.c libconsumer.a -o other
./other
test "$(count)" = 0
"$celta" cc libconsumer.a parser.o -o consumer
./consumer

export CELTA_CACHE_DIR="$tmp/vector-cache"
"$celta" cc -fcelta "$src/examples/vector.c" "$CELTA_STD" -o vector
./vector
"$bin/llvm-nm" vector | awk '/ [tT] celta[.]g[.]/ {print $NF}' | sort >linked
"$bin/llvm-nm" "$CELTA_CACHE_DIR"/*.o | awk '/ T celta[.]g[.]/ {print $NF}' | sort >generated
test -s linked
diff -u linked generated

export CELTA_CACHE_DIR="$tmp/bodies"
cat >pair.h <<'EOF'
generic<T>
T first(T a, T b);
generic<T>
T second(T a, T b);
EOF
cat >pair.c <<'EOF'
#include "pair.h"
generic<T>
T first(T a, T b) {
  return a;
}
generic<T>
T second(T a, T b) {
  return b;
}
EOF
cat >client.c <<'EOF'
#include "pair.h"
int main(void) {
  return first(2, 1) + second(2, 1) - 3;
}
EOF
"$celta" compile client.c -o client.o
build() {
    "$celta" compile pair.c -o pair.o
    "$celta" cc client.o pair.o -o client
}
build
./client
test "$(count)" = 2
sed 's/return b;/return a;/' pair.c >changed.c
mv changed.c pair.c
build
status=0
./client || status=$?
test "$status" = 1
test "$(count)" = 3
test -z "$(find "$CELTA_CACHE_DIR" \( -name '*.batch' -o -name '*.i' \))"

# The same local name may occur in multiple inputs to one invocation.
echo '#define VALUE 11' >value.h
files=''
for i in 1 2 3 4 5 6 7 8 9 10 11 12; do
    echo "#include \"value.h\"" >"u$i.c"
    echo "static int n = $i; int f$i(void) { return n + VALUE; }" >>"u$i.c"
    files="$files u$i.c"
done
echo 'int f1(void), f2(void); int main(void) { return f1() + f2() - 25; }' >main.c
program() {
    # shellcheck disable=SC2086
    "$celta" cc -fcelta main.c $files -o multi
}
program
./multi
echo '#define VALUE 12' >value.h
program
status=0
./multi || status=$?
test "$status" = 2

# Search paths depend on misses too. Preserve size and mtime on the second edit.
export CELTA_CACHE_DIR="$tmp/headers"
mkdir first last
echo '#define VALUE 0' >last/choice.h
echo '#include <choice.h>' >choice.c
echo 'int main(void) { return VALUE; }' >>choice.c
check_choice() {
    "$celta" cc -Ifirst -Ilast choice.c -o choice
    status=0
    ./choice || status=$?
    test "$status" = "$1"
}
check_choice 0
test -n "$(find "$CELTA_CACHE_DIR" -name '*.inputs')"
check_choice 0
echo '#define VALUE 1' >first/choice.h
check_choice 1
touch -r first/choice.h saved
echo '#define VALUE 2' >first/choice.h
touch -r saved first/choice.h
check_choice 2
for file in "$CELTA_CACHE_DIR"/*.inputs; do echo truncated >"$file"; done
check_choice 2

# Options are dependencies. A hit must not suppress a new diagnostic.
echo 'int main(void) { int unused; return NUMBER; }' >options.c
"$celta" cc -DNUMBER=0 options.c -o options
./options
"$celta" cc -DNUMBER=3 options.c -o options
status=0
./options || status=$?
test "$status" = 3
if "$celta" cc -DNUMBER=0 -Werror=unused-variable options.c -o options 2>log; then exit 1; fi
grep -q unused log

export CELTA_CACHE_DIR="$tmp/time"
echo 'const char *now = __TIME__; int main(void) { return !*now; }' >time.c
"$celta" cc time.c -o clock
./clock
test -z "$(find "$CELTA_CACHE_DIR" -name '*.inputs')"

# A failed merge must leave the following batch command runnable.
if printf '%s\n' 'cc empty.c main.c -o bad' 'cc empty.c -o good' | "$celta" batch 2>log; then
    exit 1
fi
grep -q main log
./good

# Roots outside the defining group can change without invalidating its source files.
export CELTA_CACHE_DIR="$tmp/reach"
cat >hidden.c <<'END'
#define HIDDEN __attribute__((visibility("hidden")))
HIDDEN int odd(int);
HIDDEN int even(int x) { return x ? odd(x - 1) : 1; }
HIDDEN int callback(void) { return 6; }
HIDDEN int retained(void) __attribute__((used));
HIDDEN int retained(void) { return 7; }
HIDDEN int initial;
__attribute__((constructor)) static void start(void) { initial = 5; }
END
cat >odd.c <<'END'
int even(int);
__attribute__((visibility("hidden"))) int odd(int x) { return x ? even(x - 1) : 0; }
END
cat >root.c <<'END'
extern int initial;
int callback(void);
int (*volatile fp)(void) = callback;
int main(void) { return initial + fp() - 11; }
END
echo 'int other(void) { return 23; }' >other.c
graph() {
    "$celta" cc hidden.c other.c empty2.c odd.c root.c -o graph
    ./graph
    "$bin/llvm-nm" graph >names
    grep -q retained names
    grep -q callback names
}
echo 'int helper(void) { return 0; }' >empty2.c
graph
if grep -E ' (even|odd|_even|_odd)$' names; then exit 1; fi
cp root.c saved.c
echo 'int even(int), callback(void); int main(void) { return even(8) + callback() - 7; }' >root.c
graph
grep -q even names
grep -q odd names
mv saved.c root.c
graph
if grep -E ' (even|odd|_even|_odd)$' names; then exit 1; fi
echo 'int even(int); int main(void) { return even(6) - 1; }' >native.c
"$celta" cc -c native.c -o native.o
"$celta" cc hidden.c odd.c native.o -o foreign
./foreign

# Independent functions reuse code. Calls, recursive cycles and private state stay together.
export CELTA_CACHE_DIR="$tmp/parts-cache"
cat >parts.c <<'END'
int stable(int n) { return n * 13; }
static int sum;
static int recurse(int n) { return n ? recurse(n - 1) + 1 : sum; }
int change(int n) { sum = 3; return recurse(n); }
END
echo 'int stable(int), change(int); int main(void) { return stable(2) + change(2) - 31; }' >test.c
"$celta" cc -c test.c -o test.o
parts() {
    "$celta" cc -fcelta parts.c test.o -o parts
    find "$CELTA_CACHE_DIR" -name '*.obj' | wc -l | tr -d ' '
}
test "$(parts)" = 2
./parts
echo '/* No IR change. */' >>parts.c
test "$(parts)" = 2
sed 's/sum = 3/sum = 4/' parts.c >changed.c
mv changed.c parts.c
test "$(parts)" = 3
status=0
./parts || status=$?
test "$status" = 1
test "$(parts)" = 3

# Cache hits from other groups must not suppress a duplicate definition.
echo '__attribute__((visibility("hidden"))) int duplicate(void) { return 1; }' >one.c
"$celta" cc one.c other.c empty2.c empty.c -o single
cp one.c two.c
if "$celta" cc one.c other.c empty2.c two.c empty.c -o duplicate 2>log; then exit 1; fi
grep -q duplicate log

cat >visibility.c <<'END'
int discarded(void) { return 1; }
__attribute__((visibility("default"))) int published(void) { return 2; }
END
"$celta" cc -fvisibility=hidden empty.c visibility.c -o visibility
"$bin/llvm-nm" visibility >names
grep -q published names
if grep -q discarded names; then exit 1; fi
