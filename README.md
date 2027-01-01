# Celta

Celta extends C23 with **generics, methods, namespaces, and compile-time interfaces**.
You can declare a generic function in a header, define it in a separate
`.c` file, and ship it in a static library. Callers compile against the header alone.

Celta keeps C's rules for data layout, pointers, and object lifetimes. You
choose where memory comes from and when to release it. The compiler is a
fork of Clang, and the [standard library](include/std/) is written in Celta.

**Experimental** · [Install on macOS or Linux](docs/tooling.md#install-from-source) · [Examples](examples/) · [Language guide](skills/celta/references/language.md)

## A generic function over an ordinary C struct

Which team ranks higher? A win is worth three points and a draw is worth one.
`Team` defines that rule. The generic function `rank::best` works with any
type that implements `Scored`.

```c
#include <stdio.h>

namespace rank {
  interface Scored {
    int score(const Self* self);
  }

  generic<T: Scored>
  T best(T a, T b) {
    return a.score() >= b.score() ? a : b;
  }
}

typedef struct {
  const char* name;
  int wins;
  int draws;
} Team;

impl rank::Scored for Team {
  int score(const Self* self) {
    return 3 * self.wins + self.draws;
  }
}

int main(void) {
  Team foxes = {"Foxes", 3, 0};
  Team owls = {"Owls", 2, 4};
  auto winner = rank::best(foxes, owls);

  puts(winner.name);
}
```

Save this as `league.c`. It only needs the C standard library.

```sh
celta cc -fcelta league.c -o league
./league
# Owls
```

The Owls win by one point. Three language rules explain how
`rank::best(foxes, owls)` works.

- **Type inference.** Celta infers `T = Team` for both arguments and the
  result, so `winner.name` is an ordinary field access.
- **An explicit contract.** `T: Scored` requires an `impl` for the supplied
  type. You can write that implementation next to your algorithm even if
  `Team` comes from a C header you don't own.
- **A direct call.** `a.score()` passes `&a` as the first argument. Inside the
  method, `Self` is `Team` and `self.wins` means `self->wins`. The compiler
  resolves the call statically. The interface adds no fields or vtable to `Team`.

Try adding `rank::best(1, 2);` inside `main`. Run `celta check league.c` and
the compiler points to the missing implementation.

```text
error: 'int' does not implement rank::Scored required by best (parameter T)
```

You can implement the interface for a built-in type. Add this before
`main` and the same call returns `2`.

```c
impl rank::Scored for int {
  int score(const Self* self) {
    return *self;
  }
}
```

## Generics across source files

To reuse `best`, move the `rank` namespace into `rank.h` and replace the
function body with its prototype.

```c
generic<T: Scored>
T best(T a, T b);
```

Include `rank.h` in both `league.c` and `rank.c`. In `rank.c`, reopen
`namespace rank` for the original definition of `best`. Celta checks the body
against the interface. It accepts `a.score()` and rejects `a.wins` because
`Scored` only guarantees a `score` method.

Pass both sources to the driver to build the program at the default
optimization level of `-O3`. Celta can reuse [cached objects](docs/tooling.md#compiler-commands)
across builds.

```sh
celta cc -fcelta league.c rank.c -o league
./league
# Owls
```

To keep separate object files, compile each source with `-c`.

```sh
celta cc -fcelta -c league.c -o league.o
celta cc -fcelta -c rank.c -o rank.o
celta cc league.o rank.o -o league
```

At link time, `celta cc` generates and caches the specializations the program
uses. Changing the scoring comparison in `rank.c` means recompiling that file
and relinking. Callers keep their object files.

The [ranking tests](tests/celta/separate/) take this further with a generic
container, an opaque team type, and separate implementations. The standard
library uses the same split for [vector declarations](include/std/vector.h)
and [method bodies](src/std/collections.c).

## Memory, byte slices, and cleanup

How many distinct names appear in a list of teams? This program allocates
space for a hash table and borrows the names directly from the input.

```c
#include <std/hash_map.h>
#include <std/text.h>
#include <stdio.h>

std::Status count_teams(std::Allocator* memory, std::Bytes names, size_t* count) {
  std::HashMap<std::Bytes, bool> seen = {};

  defer {
    seen.close(memory);
  }

  std::Bytes name;

  for (size_t at = 0; std::text_split(names, b",", &at, &name);) {
    if (!name.len) {
      continue;
    }

    auto status = seen.put(memory, name, true);
    if (status != std::OK) {
      return status;
    }
  }

  *count = seen.count;
  return std::OK;
}

int main(void) {
  std::Heap heap = {};
  size_t count;
  if (count_teams(&heap, b"Owls,Foxes,Owls", &count) != std::OK) {
    return 1;
  }

  printf("%zu teams\n", count);
}
```

With the default installation, save this as `teams.c` and link the standard library.

```sh
celta cc -fcelta teams.c "$HOME/.local/lib/libcelta_std.a" -o teams
./teams
# 2 teams
```

- **Borrowing.** `b"Owls,Foxes,Owls"` is a `std::Bytes` view with a pointer
  and a length. Embedded zeros count, so `b"A\0B"` has length three. The map
  stores views. Keep the input alive and unchanged while the map uses it.
- **Allocation.** Writing `std::Allocator* memory` introduces a type parameter,
  just like `generic<A: std::Allocator>` with `A* memory`. The caller can pass
  a heap, an arena backed by a buffer, or a [test allocator](include/std/testing.h)
  that fails on purpose.
- **Cleanup.** Both returns run the `defer` block, so a failed insertion
  releases the table through the same allocator. Multiple blocks run in
  reverse order. The caller must keep the allocator alive.

## Using Celta alongside C

Enable the extensions per source file with `celta cc -fcelta`. Compile plain
C with `celta cc -std=c23`. Keep ordinary C declarations at the boundary
between independently built binaries and use `celta cc` for the final link.

For a new project with the standard library, run the following outside
this repository.

```sh
celta init demo
cd demo
celta build
./out/celta-debug/demo
```

Define executables, libraries, generators, and tests in [`build.c`](docs/tooling.md#native-projects).
`celta build` and `celta test` run that file with your permissions, so use
them only in trusted projects. [Existing CMake projects](docs/tooling.md#cmake-projects)
can keep their build configuration.

## Explore further

- [Build and test the SDK](docs/tooling.md) with CMake or Docker and set up the formatter, LSP, and Neovim.
- [Return an interface by value](skills/celta/references/language.c) to hide a concrete type from the caller.
- [Build a ledger](skills/celta/references/example.c) with a generic container, an allocator, and a writer.
- [Handle partial writes and run tasks](skills/celta/references/effects.md) with an executor chosen by the caller.
- The [language design](CELTA-design.md), [compilation model](docs/interfaz-y-codigo.md),
  [library contracts](docs/contratos.md), and [compiler internals](compiler/README.md) are in Spanish.

## License

Celta's own code is [MIT licensed](LICENSE), including the standard library,
tools, and compiler changes. The fork retains the [LLVM](compiler/LICENSE.TXT)
and [Clang](compiler/clang/LICENSE.TXT) licenses. The C grammar and Tree-sitter
headers retain their [MIT notices](editors/tree-sitter-celta/LICENSE).
The [formatting style](tools/celta/format/telar-style.inc) comes from Telar
and shares Celta's MIT copyright notice.
