#!/bin/sh
set -eu
celta=$1
dir=$3/tests/celta/interface
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
nm="$(dirname "$2")/llvm-nm"
cat >promise.c <<'EOF'
typedef struct Item {
  int value;
} Item;

interface Value {
  int read(const Self* self);
}

impl Value for Item;
impl Value for Item;

int before(const Item* item) {
  return item.read();
}

impl Value for Item {
  int read(const Self* self) {
    return self.value;
  }
}

int main(void) {
  Item item = {42};
  return before(&item) != 42 || item.read() != 42;
}
EOF
"$celta" cc -fcelta promise.c -o promise
./promise
"$celta" check "$dir/invalid.c" -Xclang -verify -Xclang -verify-ignore-unexpected=note
# El SDK de Linux no trae el complemento LTO de GNU ld.
if [ "$(uname)" = Linux ]; then lld=-fuse-ld=lld; else lld=; fi
for opt in -O0 -O2 "-O2 -flto=thin"; do
    for unit in counter use; do
        # shellcheck disable=SC2086
        "$celta" cc -fcelta $opt -Wall -Wextra -Werror -Wmissing-prototypes -c "$dir/$unit.c" -o "$unit.o"
    done
    # shellcheck disable=SC2086
    "$celta" cc $opt $lld use.o counter.o "$CELTA_STD" -o use
    ./use
done
"$celta" cc -fcelta -c "$dir/counter.c" -o counter.o
"$nm" -g --defined-only counter.o >symbols
for name in Counter.get Counter.add 3_net_Connection.write 5_other_Counter.get; do
    grep -Fq "celta.op.$name" symbols
done
if grep -q twice symbols; then exit 1; fi

# A body that is missing or repeated is a link error that names the operation.
# shellcheck disable=SC2086
if "$celta" cc $lld use.o "$CELTA_STD" -o broken 2>log; then exit 1; fi
grep -Fq 'celta.op.Counter.get' log
cp counter.o again.o
# shellcheck disable=SC2086
if "$celta" cc $lld use.o counter.o again.o "$CELTA_STD" -o broken 2>log; then exit 1; fi
grep -Fq 'celta.op.Counter.get' log
