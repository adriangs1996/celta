#!/bin/sh
# Build the host compiler with ThinLTO. Keep training separate from the timed runs.
set -eu
: "${TELAR:?Set TELAR to the Telar C23 tree}"
: "${CELTA_LLVM_ROOT:?Set CELTA_LLVM_ROOT to the pinned LLVM SDK}"
export PATH="$CELTA_LLVM_ROOT/bin:$PATH"
export CC="$CELTA_LLVM_ROOT/bin/clang" CXX="$CELTA_LLVM_ROOT/bin/clang++"
case $(uname -m) in
    arm64|aarch64) cpu=-mcpu=native ;;
    *) cpu=-march=native ;;
esac
mkdir -p "$1"
work=$(cd "$1" && pwd)
train=$work/training
profile=$(mktemp -d "$work/profile.XXXXXX")
export CELTA_CACHE_DIR="$profile/cache"
configure() {
    cmake -S . -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_AR="$CELTA_LLVM_ROOT/bin/llvm-ar" \
        -DCMAKE_RANLIB="$CELTA_LLVM_ROOT/bin/llvm-ranlib" "$@"
}
configure -B "$train" -DBUILD_TESTING=OFF -DCELTA_BUILD_TESTING=ON \
    -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -flto=thin $cpu" \
    -DCELTA_PGO_MODE=GENERATE -DCELTA_PGO_PROFILE="$train/raw"
export LLVM_PROFILE_FILE="$profile/%m.profraw"
cmake --build "$train" --target celta_std
CELTA="$train/bin/celta" CELTA_STD="$train/libcelta_std.a" python3 tests/perf/compile.py --train
unset LLVM_PROFILE_FILE
llvm-profdata merge "$profile"/*.profraw -o "$profile/celta.profdata"
llvm-profdata show "$profile/celta.profdata"
llvm-profdata show --showcs "$profile/celta.profdata"
# Keep the frontend's ProfileSummary separate from the SDK's profiled LLVM bitcode.
configure -B "$work/optimized" -DBUILD_TESTING=ON -DCELTA_BUNDLE_SDK=ON \
    -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG $cpu" \
    -DCELTA_PGO_MODE=USE -DCELTA_PGO_PROFILE="$profile/celta.profdata"
cmake --build "$work/optimized"
