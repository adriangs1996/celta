# Rules of the language

Use the project's SDK and flags with `celta check file.c`, then build the caller.
With CMake, linking `CELTA::std` enables `-fcelta` for the target's C sources.
Keep declarations shared with plain C, C++ or Objective-C compatible with those
languages. Only Celta can use `<std/...>`.

[Run the namespace and method example](language.c). For unfamiliar syntax,
consult `share/celta/docs/CELTA-design.md` in the installation.

- Use `b"abc"` wherever you need `std::Bytes`, including with `auto` and generic calls.
  Include `<std/span.h>` directly or through `<std/text.h>` or `<std/io.h>`.
  Keep the prefix against the opening quote. `b"A\0B".len` is 3. Adjacent ordinary
  and byte strings concatenate after macro expansion, as in `b"version " VERSION`.
  Keep `L`, `u`, `U` and `u8` strings separate. Ordinary `"abc"` keeps its C type.
  For a strict C23 integer constant expression use `sizeof("A\0B") - 1`.
  [See the parser example](example.c).
- Nest `namespace` blocks or open several at once with `namespace a::b { … }`. Inner
  blocks see the names of the outer ones. The first component of a qualified name
  resolves to the nearest enclosing namespace that contains it. Outside the block qualify names with `::`. Reopening
  restores earlier members. Enumerators are members too, as in `panel::RED`,
  and so are tags, as in `struct panel::Frame`. A local declaration can hide a global of the same name.
  A `typedef` and a namespace cannot share a name in the same enclosing namespace.
  Variables follow the file scope rules of C: declare with `extern` in the header and
  define once in a `.c` file.
- Declare in the header and define in the `.c`, generics included. Repeat the signature and
  bounds. A body without an earlier prototype stays local to its file. A separate generic
  body only uses what its signature shows: operations of the bounds of `T`, plus copies when
  `T` appears by value, inside another generic or with `std::Sized`. Link with `celta cc`.
- Mark a field that only the module should touch with `[[celta::internal]]`.
- Specify type arguments on structs. Functions deduce from arguments, never from the result alone.
  By value, arrays decay and top-level qualifiers drop. Pointee qualifiers survive.
  Alias a multi-argument type before passing it to a macro that would split on commas.
- In an `impl`, declare `Self* self` or `const Self* self` first. Use `value.get()` on
  an object. For fields and methods, `.` can follow one pointer, as in `ptr.item`
  or `ptr.get()`. Use `(*pp).item` for two levels. If only the pointer type
  implements `get`, use `ptr.get()` too. If both types implement it, `ptr.get()`
  selects the pointee's method and `(&ptr).get()` selects the pointer's.
  A returned value takes `const Self*` methods,
  as in `v.span().view()`, and lives until the block ends. A real field takes precedence.
- An operation in an `impl` without a `Self*` first parameter belongs to the type. Call it
  as `User::make(20)` or `Box<int>::of(2)`, writing the type arguments. Inside the `impl`
  use `Self::make(…)`. It is a plain function, so it can go in a function pointer. One name
  is either the type's or the value's. Interfaces only accept operations with a receiver.
  Keep `Status init(Self* self, …)` when construction can fail or the object cannot move.
- Pass a braced argument to initialize a parameter, as in `User::init({.name = "x"})`.
  It works in every call, and missing fields are zero. Braces have no type, so they cannot
  deduce a generic parameter or fill `...`. For a pointer parameter pass `&(User){…}`.
- Declare an `interface` with fixed signatures. Provide one explicit `impl I for T`,
  matching all signatures including receiver qualifiers. In a header promise it with
  `impl I for T;`. `T` may be opaque, a basic type or an instance such as `std::Bytes`.
  Each parameter written as `I x` or `I* x` deduces its own implementing type.
  Pass by value to copy a complete object, or by pointer to share a context.
  Name the type with `generic<T: I>` to share it across parameters or use it
  in the body or return type. Use `generic<T: I & J>` for multiple constraints.
  An alias shares the implementation. An interface has no runtime storage.
- To hide the representation of a return value, declare `Score make(int n);`
  and repeat the signature in the implementation. Every return must produce
  the same complete type implementing `Score`. Use `auto value = make(3);` and
  call the interface methods directly. Copying the value copies its fields,
  including any borrowed pointers. Link the producer's object or static
  library with `celta cc`.
- Implement an interface for every instance of a generic type with
  `generic<A: std::Allocator> impl std::Allocator for Wrap<A> { … }`. Repeat the type's
  parameters in order. The bounds decide which instances conform. Put the promise,
  ending in `;`, in the header of the type or the interface. A second implementation
  for one instance, such as `Wrap<std::Heap>`, is an error.
- Write `defer { … }` right after acquiring a resource. The block runs on every exit
  from the scope, last one first. It cannot jump out of itself. `return` evaluates
  its value before the blocks run.

For a surprising diagnostic, reduce to one file with the same includes and flags.
Check both include orders for name collisions. Compare with the matching positive
and negative tests before changing the API or working around a compiler defect.
