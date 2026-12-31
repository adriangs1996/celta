#!/bin/sh
# LLVM no publica un SDK musl. Compila las bibliotecas estáticas para que el
# prefijo de Celta se pueda trasladar sin copiar la instalación de LLVM.
set -eu
curl -fsSL --retry 3 -o /llvm.tar.xz https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.5/llvm-project-23.1.5.src.tar.xz
echo "fb50b1eac93ddeb3aa8dab4cfe324dff74f4a9c2bdee6160c9e36188f8d06a6e  /llvm.tar.xz" | sha256sum -c
mkdir /source
tar -xJf /llvm.tar.xz -C /source --strip-components=1
triple=$(gcc -dumpmachine)
cmake -S /source/llvm -B /build-llvm -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/llvm \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DLLVM_USE_LINKER=lld \
    -DLLVM_FORCE_VC_REVISION=392dfff97d29b59d77e5cac6d4b6ef2585fe7117 \
    -DLLVM_HOST_TRIPLE="$triple" -DLLVM_DEFAULT_TARGET_TRIPLE="$triple" \
    -DLLVM_TARGETS_TO_BUILD=Native -DLLVM_ENABLE_PROJECTS="clang;lld" \
    -DLLVM_ENABLE_RUNTIMES=compiler-rt -DLLVM_ENABLE_ZLIB=FORCE_ON \
    -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DLLVM_DISTRIBUTION_COMPONENTS="llvm-headers;llvm-libraries;cmake-exports;llvm-tblgen;clang-tblgen;clang;clang-resource-headers;llvm-ar;llvm-ranlib;lld;builtins"
cmake --build /build-llvm --parallel "$JOBS" --target install-distribution
# std compila también sus variantes instrumentadas. builtins no instala estas cabeceras.
cp -R /source/compiler-rt/include/sanitizer "$(/llvm/bin/clang -print-resource-dir)/include/"
rm -rf /source /build-llvm /llvm.tar.xz
