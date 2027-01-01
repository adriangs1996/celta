---
name: celta
description: Writing or reviewing Celta code, including C sources compiled with -fcelta or linked to CELTA::std.
---

Celta extends C23. Its storage, pointer and lifetime rules still apply.
Check the target's compile flags before using Celta syntax or `<std/…>` in a shared header.
Link with `celta cc` and format changed Celta sources with `celta format`.

For a trusted project with `build.c`, use `celta build` and `celta test` from its root.
Use `--target NAME` to select one product or test, and `--release` for optimized builds.
Declare sources and dependencies in Celta with `<celta/build.h>`. The configuration runs
with the user's permissions. Editors can use `celta lsp --where` without executing it.
Keep the existing workflow for CMake projects.

## Reference

- [Language](references/language.md) and [worked example](references/example.c)
- [Standard library](references/std.md)
- [Ownership and allocators](references/memory.md)
- [I/O, tasks and cancellation](references/effects.md)
- [Testing allocation failures](references/testing.md)
- [Review](references/review.md)
