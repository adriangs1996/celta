# Building and using Celta

[Install](#install-from-source) · [Native builds](#native-projects) · [CMake](#cmake-projects) · [Compiler](#compiler-commands) · [Editor](#editor-support) · [Tests](#build-and-test) · [Docker](#docker) · [Releases](#releases)

## Install from source

You need macOS or Linux, CMake 3.21 or later, Python 3, and the full
[LLVM 23.1.5 SDK](https://github.com/llvm/llvm-project/releases/tag/llvmorg-23.1.5).
Download and extract the `LLVM-23.1.5-…tar.xz` archive for your platform.
On macOS, install the Xcode command line tools. On Linux, see the system
packages in the [Dockerfile](../packaging/Dockerfile).

From the repository root, set `CELTA_LLVM_ROOT` to the extracted directory
that contains `bin/clang`, `bin/clang++`, the headers, and `lib/cmake/llvm`.

```sh
export CELTA_LLVM_ROOT=/path/to/llvm
export CC="$CELTA_LLVM_ROOT/bin/clang" CXX="$CELTA_LLVM_ROOT/bin/clang++"
if [ "$(uname -s)" = Darwin ]; then export SDKROOT="$(xcrun --show-sdk-path)"; fi
./install.sh
export PATH="$HOME/.local/bin:$PATH"
celta --version
```

[The installer](../install.sh) builds the compiler and library, runs the
tests, and installs the SDK in `~/.local`. Use `./install.sh "$prefix"`
for another destination. Set `CMAKE_BUILD_PARALLEL_LEVEL` to limit parallel
jobs and `CELTA_BUILD_DIR` to choose a fresh build tree when changing SDKs.
The installer resets sanitizer options unless you explicitly enable them.

Use a clean prefix when upgrading from a version that bundled `clang` and
`clang++` or installed the old `cdelta` headers. The installer rejects prefixes
with incompatible files. Rebuild clients after upgrading. To relocate the
SDK, move the entire prefix, including `libexec/celta-compiler`.

After installation you can open a fresh shell with the new `bin` on your
`PATH` and [run the examples](../README.md). Celta looks for LLVM resources
in `CELTA_LLVM_ROOT`, then in the installed bundle, then through `clang` on
`PATH`. It checks the LLVM revision. The host supplies the target SDK and
the assembler for `.s` and `.S` inputs. When built with the LLD libraries,
Celta can link executables in process. Other macOS builds use the system
linker by default.

## Native projects

The installed SDK builds projects without CMake or Ninja. Run the following
in a directory where you want to create a project.

```sh
celta init demo
cd demo
celta build --release -j8
./out/celta-release/demo
```

The generated [`build.c`](../cmake/init/build.c) is a Celta program. Celta
compiles it for the host and runs it with your permissions on every build.
Use these commands only in trusted projects.

- Use the [build API](../include/celta/build.h) to declare executables,
  libraries, generators, and tests. Use `celta build --target name` to build
  one product and its dependencies. The default output is `out/celta-debug/`.
- Run `celta test` to build and run the declared tests, or
  `celta test --target name` to run a single test.
- Run the same command again to reuse unchanged outputs. Set
  `CELTA_BUILD_TRACE=1` to see why actions ran in `.celta/trace.json` under
  the output directory. That directory also contains `compile_commands.json`
  and `products.json`.

See the [build guide](../compiler/README.md#compilar-un-proyecto) for a
multi-target example and the [Telar measurements](rendimiento-telar.md)
for a clean build comparison.

## CMake projects

Run `celta init` in an existing project with a `CMakeLists.txt`.
Celta leaves the file intact and prints
the lines to add. Include the generated helper **before** `project()` and
configure in a fresh build directory.

```cmake
cmake_minimum_required(VERSION 3.21)
include(cmake/celta.cmake)
project(demo LANGUAGES C)
find_package(CELTA 0.1 REQUIRED)
add_executable(demo src/main.c)
target_link_libraries(demo PRIVATE CELTA::std)
```

```sh
cmake -S demo -B demo/build
cmake --build demo/build
./demo/build/demo
```

- Set `CELTA_PREFIX` to select an installation. Before 1.0, a new minor
  version may break compatibility. A request for 0.1 accepts 0.1.4 and
  rejects 0.2.0. Replacing the compiler in place triggers a rebuild.
- Linking `CELTA::std` enables `-fcelta` for the target's C sources. Other
  targets can keep using plain C. C++ and Objective-C sources use their
  own compilers. The helper routes the final link through Celta.
- To set up the driver manually, configure with
  `"-DCMAKE_C_COMPILER=$prefix/bin/celta;cc" -DCMAKE_PREFIX_PATH="$prefix"`.
  The [CMake tests](../tests/celta/cmake/) cover both `find_package` and
  `add_subdirectory`. The package checks that the C compiler is Celta.
- With `-fsanitize=address` or `-fsanitize=thread` in the C flags, the package
  selects a matching build of `std`. These variants and `CELTA::testing`
  require an SDK built with `CELTA_BUILD_TESTING=ON`.
- This repository and projects created with `celta init` share the
  [Celta skill](../skills/celta/SKILL.md). The command copies the installed
  version into `.agents/skills/celta/` and links it from `.claude/skills/`.
  The [contributor instructions](../AGENTS.md) stay in this repository.
  Run `celta init` to see which skill files or CMake helper differ from the
  installed version. Review local edits before using `celta init --update`,
  which replaces those files.

### Clean project builds

For a trusted project, configure a new directory with CMake, Ninja and
the same Celta installation you will use to build it. For a CMake project
in `demo/` with the configuration above, run

```sh
cmake -G Ninja -S demo -B demo/release -DCMAKE_BUILD_TYPE=Release
celta build -j8 demo/release
./demo/release/demo
```

Celta imports the commands and dependencies for `all` from Ninja. It runs
independent C and Celta compilations in parallel and starts each link when
its inputs are ready. Omit `-j8` to use the available logical processors.
Use `--pch=path/to/header.h` to precompile a plain C header already supplied
with `-include` across sources with matching flags.

For projects with several ThinLTO links, `--shared-native` compiles shared
objects to native code once at the requested optimization level. This limits
cross-module inlining. Measure the resulting programs before adopting it.
Add `--keep-thin=path/to/libhot.a` to retain ThinLTO for an archive's members.
Use the archive's Ninja output path relative to the build directory. Repeat
the option for each archive you want to keep in ThinLTO.

This requires Ninja with `-t compdb-targets -x` and `-t graph`. The graph
must be static. Celta does not enforce Ninja pools or write incremental
build logs. Keep a separate tree for incremental builds with `cmake --build`.
See the [scheduler and graph requirements](../compiler/README.md#compilar-un-proyecto).

## Compiler commands

From the repository root, use the installed SDK to build the
[one-byte output device](../examples/panel.c). Adjust the prefix if needed.

```sh
prefix="${CELTA_PREFIX:-$HOME/.local}"
mkdir -p build
celta format --check examples/panel.c
celta check examples/panel.c
celta emit-llvm examples/panel.c -o build/panel.ll
celta compile examples/panel.c -O2 -o build/panel.o
celta cc build/panel.o "$prefix/lib/libcelta_std.a" -o build/panel
./build/panel
```

`check`, `emit-llvm`, and `compile` each take one translation unit, enable
Celta, and accept Clang options after the input. The driver finds
`<std/…>` relative to the executable. For a single invocation, use
`celta cc -fcelta examples/panel.c "$prefix/lib/libcelta_std.a" -o build/panel`.
Link `-lcelta_testing` before `-lcelta_std` if you use the testing library.

Celta defaults to `-O3`, including for generic specializations generated at
link time. Explicit options take precedence, including those in response
files. For debugging, pass `-O0 -g` at both compile time and link time.

When you pass multiple C sources to `celta cc`, the driver can
[compile them in parallel](../compiler/README.md#compilar-un-programa)
and reuse objects from `CELTA_CACHE_DIR`. Each source keeps its own macros
and private names. Use `-c` to produce separate object files for distribution.

The [frontend](../compiler/README.md) compiles C and Celta for Darwin and
Linux. `-fcelta` enables the extensions and defines `__CELTA__` in C23 mode.
The driver supports preprocessing, dependency generation, precompiled C
headers, assembly, LLVM IR, and object files. It retains Clang diagnostics.
Static analysis with `--analyze`, SSAF, frontend plugins, include rewriting,
OpenMP, OpenACC, and GPU compilation are outside its scope.

Compile C++ and Objective-C separately, then give their objects to `celta cc`.
Use `celta cc --driver-mode=g++` to link the C++ standard library. Expose
ordinary C functions to clients that cannot include Celta headers. See
the [migration table](contratos.md#7-migración) for old `cdelta` APIs.

For [separately compiled generics](interfaz-y-codigo.md), the driver gathers
requests from objects and libraries and builds missing specializations before
calling the linker. The cache lives in the user cache directory or
`CELTA_CACHE_DIR`. Objects with generic definitions contain preprocessed
source and build paths. Account for that when distributing static libraries.

## Formatting

```sh
celta format --check examples/panel.c
celta format - < examples/panel.c
celta format examples/panel.c
```

The formatter uses a [built-in style](../tools/celta/format/telar-style.inc)
and works without an LLVM SDK. It ignores `.clang-format` and rejects style
overrides. With paths it updates regular files in place, stopping on error
and keeping earlier changes. `-` formats standard input to standard output.
Exit codes are 0 for success, 1 for differences under `--check`, and 2 for
invalid usage or errors.

Use it on Celta sources. It converts pointer member access to `.` outside
preprocessor directives, comments, literals, and disabled regions. Plain
C clients still need `->`. It can also shorten a single-use type parameter
to its [interface constraint](../CELTA-design.md#4-restricciones-de-interfaz).
Each use of the short form introduces an independent type.

## Editor support

Run `celta lsp` from the project root, or `celta lsp directory` to specify
a compilation database directory. The server communicates over standard
input and output. Run `celta lsp --where` to inspect its database choice.

**Open trusted projects only.** If the database names a different `celta`,
the server can execute it to match the project's compiler. Set
`CELTA_LSP_PROJECT=1` to keep using the installed one.

The generated CMake helper links `compile_commands.json` into the project
root. For other CMake projects use `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`.
If the root has no database, the server searches for the latest configured
tree under `build*/` or `out*/`. With no database it analyzes open files with
`std` and `include/` until one appears. Headers borrow a nearby source's
command. The installed internal headers suffice for the server.

The server provides diagnostics, fixes, completion, hover, navigation,
references, call hierarchy, parameter hints, formatting, and project-wide
rename. Rename can edit closed files. It rejects macros, names generated
by macros, and names outside the project. It warns about files with errors
or outside the dialect when the index cannot resolve a name.

The first index runs in the background. Later runs process changed files,
including changes from branch switches. Worktrees share entries by compiler
version in `~/.cache/celta/index` or `CELTA_CACHE_DIR/index`. The cache is
disposable. Entries expire after 30 days of inactivity, with oldest entries
evicted above 2 GB. Use `-DCELTA_INDEX=ON` for development or pass
`-fcelta-index` alongside `-fcelta` to populate the index during compilation.
The flag leaves object code unchanged. Index write errors do not fail a build.

### Neovim

For Neovim 0.12 with lazy.nvim or LazyVim, use the installed plugin.

```lua
return {
  { dir = "~/.local/share/celta/neovim", name = "celta", opts = {} },
}
```

Without a plugin manager, add the runtime to your configuration.

```lua
vim.opt.runtimepath:prepend(vim.fn.expand("~/.local/share/celta/neovim"))
require("celta").setup()
```

The [plugin](../editors/neovim/README.md) detects Celta sources and headers,
asks whether to trust the database, and can coexist with clangd. It ships
with the [Tree-sitter parser and queries](../editors/tree-sitter-celta/README.md).
The SDK builds the generated C parser without Node.js.

Use `:checkhealth celta`, `:CeltaFormat`, and `K` for help on a symbol.
Inside an incomplete `impl`, use `gra` (LazyVim `<leader>ca`) to add missing
methods. Replace the generated `__builtin_trap()` stubs before using them.

## Build and test

### Standard library

Use the installed compiler to iterate on `std`, the examples, and their tests.

```sh
cmake --preset std && cmake --build --preset std && ctest --preset std
```

To install just the library, use a fresh build tree and run
`./install.sh "$prefix" "-DCMAKE_C_COMPILER=$celta;cc"` with an absolute
path to `celta`. This omits the compiler and the files used by `celta init`.

### Full compiler

For language changes or library code that needs new syntax, use the full
tree. It builds the [Clang fork](../compiler/clang/) and uses the resulting
compiler to build `std`. The LLVM SDK must include LLVMSupportLSP,
`llvm-tblgen`, `clang-tblgen`, and LLD (`ld64.lld` or `ld.lld`).
After [setting the environment](#install-from-source), run from the root.

```sh
cmake -S . -B build/celta -DCMAKE_BUILD_TYPE=Debug
cmake --build build/celta --parallel "$(getconf _NPROCESSORS_ONLN)"
ctest --test-dir build/celta --output-on-failure --no-tests=error
```

Builds work offline with the SDK installed and are incremental after the
first build. Use `ctest --test-dir build/celta -N` to list tests and add
`-R 'pattern'` to select tests. Use separate builds for
`-DCELTA_SANITIZERS=ON` (ASan and UBSan) and `-DCELTA_THREAD_SANITIZER=ON`
(TSan). To install this build locally, use
`cmake --install build/celta --prefix "$PWD/build/prefix"` and keep
`CELTA_LLVM_ROOT` set unless you configured with `-DCELTA_BUNDLE_SDK=ON`.

To try the new frontend before installation, run the [compiler commands](#compiler-commands)
using `build/celta/bin/celta` and `build/celta/libcelta_std.a`.
Run the editor and distribution checks from the repository root.

```sh
sh editors/check.sh build/celta/bin/celta
sh tests/consumer/package.sh "$(mktemp -d)"
```

The package check accepts `CELTA` as an absolute compiler path. It tests
two relocated prefixes, source consumption, and a loadable module with
[explicit exports](../tests/consumer/CMakeLists.txt). The frontend test
[`T-03`](../tests/celta/project.sh) checks project creation and updates.
[`V-03`](../tests/celta/handoff.sh) checks formatting, builds the skill
examples with the relocated SDK, and runs them. The allocator testing
example requires `CELTA_BUILD_TESTING=ON`.

## Docker

Build either image from the repository root on Linux or Docker Desktop.
Both install Celta in `/usr/local` and include CMake and Ninja.

```sh
docker build -f packaging/Dockerfile -t celta:0.1.4 .
docker build -f packaging/Dockerfile --build-arg LIBC=alpine -t celta:0.1.4-alpine .
```

From a project with a `build.c` file, mount the sources and build inside the container.

```sh
docker run --rm -v "$PWD:/src" -w /src celta:0.1.4 celta build
```

The [CI workflow](../.github/workflows/ci.yml) tests pull requests and
pushes to `main`. It runs the full suite on macOS ARM64 and Ubuntu 24.04
x86-64 and ARM64. On Alpine 3.22 for both Linux architectures, it builds
and caches [LLVM for musl](../packaging/llvm-alpine.sh) and tests the library,
installation, modules, and static linking. The Alpine SDK omits ASan and
TSan runtimes. Every platform builds and runs a project from a relocated SDK.

## Releases

For a trial build, select **Actions → Celta → Run workflow** to collect the
five SDK archives as artifacts. Locally, `sh packaging/check.sh "$prefix"`
creates the host archive under `dist/` and tests it.

Pushing a tag `vX.Y.Z` matching [CMakeLists.txt](../CMakeLists.txt) triggers
publication after tests pass. For example, `v0.1.4` produces these assets.

- GitHub Release with `SHA256SUMS`, `celta-0.1.4-macos-arm64.tar.xz`, and
  `celta-0.1.4-{linux,alpine}-{x86_64,aarch64}.tar.xz`.
- GHCR images `ghcr.io/adriangs1996/celta:0.1.4` (glibc) and
  `ghcr.io/adriangs1996/celta:0.1.4-alpine` (musl), each for amd64 and arm64.

For the first release, set the [package visibility](https://docs.github.com/en/packages/working-with-a-github-packages-registry/working-with-the-container-registry#pushing-container-images)
to public under **Packages → celta → Package settings** so Telar can pull
without credentials. If the anonymous pull check fails, rerun the `publish`
job after changing visibility. The workflow uses the repository's `GITHUB_TOKEN`.
