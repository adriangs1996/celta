# Celta para Linux, con lo que necesita para compilar programas.
#
#   docker build -f packaging/Dockerfile -t celta:0.1.2 .
#   docker run --rm -v "$PWD:/src" -w /src celta:0.1.2 sh -c 'cmake -B build && cmake --build build --parallel 4'
#
# JOBS limita las compilaciones simultáneas. Cada una puede ocupar 1 GB.
FROM ubuntu:24.04 AS llvm
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends ca-certificates curl xz-utils
RUN set -eu; \
    case "$(uname -m)" in \
      aarch64) name=ARM64 sum=44f1e4b7a125b2763d56386a199928dd57ec32e151cc6042dce2f7b0da7bb651 ;; \
      x86_64) name=X64 sum=f72edb0b36580ece7f52e23858f00c18fad4e87395ea7ad05d7e55c39f8fc78a ;; \
    esac; \
    curl -fsSL -o /llvm.tar.xz "https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.5/LLVM-23.1.5-Linux-$name.tar.xz"; \
    echo "$sum  /llvm.tar.xz" | sha256sum -c; \
    mkdir /llvm; tar -xJf /llvm.tar.xz -C /llvm --strip-components=1; rm /llvm.tar.xz

# /build queda en la caché de Docker, así que otra construcción solo rehace lo que cambia.
FROM ubuntu:24.04 AS build
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
    cmake g++ libxml2-dev libzstd-dev make ninja-build python3 zlib1g-dev
COPY --from=llvm /llvm /llvm
ENV CELTA_LLVM_ROOT=/llvm CC=/llvm/bin/clang CXX=/llvm/bin/clang++
COPY . /src
ARG JOBS=4
RUN --mount=type=cache,target=/build cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib \
      -DCELTA_BUNDLE_SDK=ON \
    && cmake --build /build --parallel "$JOBS" \
    && cmake --install /build --prefix /celta

# docker build -f packaging/Dockerfile --target test .
FROM build AS test
RUN --mount=type=cache,target=/build \
    ctest --test-dir /build --output-on-failure --no-tests=error --parallel "$JOBS"

FROM ubuntu:24.04
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
      cmake g++ libxml2 libzstd1 make ninja-build zlib1g \
    && rm -rf /var/lib/apt/lists/*
COPY --from=build /celta /usr/local
RUN celta --version
