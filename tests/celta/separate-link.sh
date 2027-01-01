#!/bin/sh
set -eu
celta=$1
cc=$2
src=$3/tests/celta/separate
std=$CELTA_STD
bin=$(dirname "$cc")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export CELTA_CACHE_DIR="$tmp/cache"
cp -R "$src" "$tmp/src"
cd "$tmp"
compile() { "$celta" cc -fcelta -c "src/$1.c" -o "$1.o"; }
count() { find cache -name '*.o' | wc -l | tr -d ' '; }
reject() {
    pattern=$1
    shift
    if "$celta" cc "$@" -o broken 2>log; then cat log; exit 1; fi
    grep -q "$pattern" log || { cat log; exit 1; }
}
for unit in game team ranking; do compile "$unit"; done
"$celta" cc game.o team.o ranking.o "$std" -o game
./game

# Varios enlaces a la vez comparten una caché vacía.
serial=$(count)
rm -rf cache
jobs=
for n in 1 2 3 4 5 6; do
    "$celta" cc game.o team.o ranking.o "$std" -o "game$n" &
    jobs="$jobs $!"
done
for job in $jobs; do wait "$job"; done
for n in 1 2 3 4 5 6; do "./game$n"; done
test "$(count)" = "$serial"
# Una referencia sin objeto debe reconstruirse incluso tras adquirir el bloqueo.
for ref in cache/*.ref; do
    rm "cache/llvmcache-$(cat "$ref").o"
    break
done
"$celta" cc game.o team.o ranking.o "$std" -o recovered
./recovered
# Al regenerar una sola instancia pueden quedar llamadas que antes se integraron.
test -s "cache/llvmcache-$(cat "$ref").o"

# El programa enlazado no conserva los datos del paso de enlace.
"$bin/llvm-readobj" --sections game >sections
if grep -Eq 'celta[_.](req|mod|bodies)' sections; then exit 1; fi

# Enlazar otra vez no compila nada.
before=$(count)
"$celta" cc game.o team.o ranking.o "$std" -o game
test "$(count)" = "$before"

# Cambiar un cuerpo solo recompila su módulo y las versiones que lo usan.
cp game.o game.before
sed 's/return n ? n \* 2/return n ? n * 3/' "$src/ranking.c" >src/ranking.c
compile game
cmp game.o game.before
compile ranking
if "$celta" cc game.o team.o ranking.o "$std" -o game && ./game; then exit 1; fi
cp "$src/ranking.c" src/ranking.c
compile ranking
"$celta" cc game.o team.o ranking.o "$std" -o game
./game

reject 'celta.g.Ranking.add' game.o team.o "$std"
sed 's/growths/count/g' "$src/ranking.c" >src/again.c
compile again
reject 'second body for' game.o team.o ranking.o again.o "$std"
compile deep
reject 'keeps asking for larger types' deep.o

# Un objeto reubicable conserva los datos o se rechaza.
case $(uname) in
    Darwin) reject 'use a static library' -r game.o ranking.o ;;
    *)
        "$celta" cc -r game.o team.o ranking.o -o all.o
        "$celta" cc all.o "$std" -o all
        ./all ;;
esac

# Una biblioteca estática lleva sus cuerpos: no necesita las fuentes.
"$bin/llvm-ar" rc libranking.a ranking.o team.o
mv src moved
"$celta" cc game.o -L. -lranking "$std" -o static
./static
"$celta" cc game.o libranking.a libranking.a "$std" -o static
./static
mv moved src

# Una dinámica también, salvo si el genérico usa estado privado.
"$celta" cc -fcelta -fPIC -c src/ranking.c -o shared.o
"$celta" cc -shared shared.o "$std" -o libshared.so
reject 'celta.private' game.o team.o libshared.so "$std"
cat >pure.c <<'EOF'
#include "src/ranking.h"
int main(void) {
  int a = 1, b = 2;
  pick::swap(&a, &b);
  return a != 2 || b != 1;
}
EOF
"$celta" cc -fcelta pure.c libshared.so -Wl,-rpath,"$tmp" -o pure
LD_LIBRARY_PATH=$tmp ./pure

# Un programa con C++ se enlaza con el modo de driver de clang++.
cat >extra.cc <<'EOF'
#include <string>
extern "C" int extra() { return std::to_string(42).size() != 2; }
EOF
cat >mixed.c <<'EOF'
#include "src/ranking.h"
int extra(void);
int main(void) {
  int a = 1, b = 2;
  pick::swap(&a, &b);
  return a != 2 || b != 1 || extra();
}
EOF
"$celta" cc -fcelta -c mixed.c -o mixed.o
"$bin/clang++" -c extra.cc -o extra.o
"$celta" cc --driver-mode=g++ mixed.o extra.o ranking.o "$std" -o mixed
./mixed
