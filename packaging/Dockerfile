# docker build -f packaging/Dockerfile [--build-arg LIBC=alpine] -t celta:0.1.2 .
# JOBS limita las compilaciones simultáneas. Cada una puede ocupar 1 GB.
ARG LIBC=glibc
ARG JOBS=4
FROM ubuntu:24.04 AS glibc-sdk
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
    ca-certificates cmake curl g++ libxml2-dev libzstd-dev make ninja-build python3 xz-utils zlib1g-dev
# El SDK completo y una segunda copia en otra capa no caben en el runner.
RUN set -eu; \
    case "$(uname -m)" in \
      aarch64) name=ARM64 sum=44f1e4b7a125b2763d56386a199928dd57ec32e151cc6042dce2f7b0da7bb651 ;; \
      x86_64) name=X64 sum=f72edb0b36580ece7f52e23858f00c18fad4e87395ea7ad05d7e55c39f8fc78a ;; \
      *) exit 1 ;; \
    esac; \
    curl -fsSL --retry 3 -o /llvm.tar.xz "https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.5/LLVM-23.1.5-Linux-$name.tar.xz"; \
    echo "$sum  /llvm.tar.xz" | sha256sum -c; \
    mkdir /llvm; tar -xJf /llvm.tar.xz -C /llvm --strip-components=1 \
        --exclude='*/bin/mlir*' --exclude='*/bin/flang*' --exclude='*/bin/bbc' \
        --exclude='*/bin/clang-repl' --exclude='*/bin/clang-tidy' --exclude='*/bin/clang-check'; rm /llvm.tar.xz

FROM alpine:3.22@sha256:bfe7ceb9f09ec0566c48fb93356e45a47a00be5a1dd14fa5b909e7709c66b034 AS alpine
FROM alpine AS alpine-sdk
ARG JOBS
RUN apk add --no-cache build-base clang20 cmake curl linux-headers lld20 ninja python3 tar xz zlib-dev
RUN --mount=type=bind,source=packaging/llvm-alpine.sh,target=/llvm-alpine.sh sh /llvm-alpine.sh

FROM ${LIBC}-sdk AS test
ARG JOBS
ARG LIBC
ARG TARGETARCH
ENV CELTA_LLVM_ROOT=/llvm CC=/llvm/bin/clang CXX=/llvm/bin/clang++
COPY . /src
# El SDK mínimo de musl carece de los sanitizers y de las herramientas de cobertura.
RUN --mount=type=cache,id=celta-${LIBC}-${TARGETARCH},target=/build,sharing=locked \
    set -eu; \
    cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib \
        -DCELTA_BUNDLE_SDK=ON; \
    cmake --build /build --parallel "$JOBS"; \
    if [ "$LIBC" = alpine ]; then set -- -R '^celta[.]([^.]+|frontend[.](P-01|P-02|T-01|T-02|V-03))$'; fi; \
    ctest --test-dir /build --output-on-failure --no-tests=error --parallel "$JOBS" "$@"; \
    cmake --install /build --prefix /celta

FROM ubuntu:24.04 AS glibc-runtime
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
      cmake g++ libxml2 libzstd1 make ninja-build xz-utils zlib1g \
    && rm -rf /var/lib/apt/lists/*

FROM alpine AS alpine-runtime
RUN apk add --no-cache build-base cmake linux-headers ninja xz

FROM ${LIBC}-runtime
COPY --from=test /celta /usr/local
RUN celta --version
