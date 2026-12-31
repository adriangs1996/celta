---
name: celta
description: Writing or reviewing Celta code, including C sources compiled with -fcelta or linked to CELTA::std.
---

Celta extends C23. Its storage, pointer and lifetime rules still apply.
Check the target's compile flags before using Celta syntax or `<std/…>` in a shared header.
Link with `celta cc` and format changed Celta sources with `celta format`.

## Reference

- [Language](references/language.md) and [worked example](references/example.c)
- [Standard library](references/std.md)
- [Ownership and allocators](references/memory.md)
- [I/O, tasks and cancellation](references/effects.md)
- [Testing allocation failures](references/testing.md)
- [Review](references/review.md)
