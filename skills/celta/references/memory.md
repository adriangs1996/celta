# Memory

Identify the owner, original allocator instance, last borrower and cleanup path.
Use `<std/memory.h>`. Check `docs/contratos.md` in `share/celta/` of the installation for context-specific limits.
[Exercise allocation and failed resize](memory.c).

- When a function only needs allocation, use `std::Allocator* memory`. The caller owns the context. Keep it alive through the last free.
- Choose `std::Heap heap = {}` for independent lifetimes. Initialize `std::Arena`
  over borrowed writable storage with `init(data, size)`. For stable reserved space
  on macOS or Linux, start `std::VirtualArena` at zero and check both `init(size)`
  and `close()`. Its last block can grow in place. Earlier blocks can reject growth.
- When several collections grow in one virtual arena, pass `std::MovingArena moving =
  {&arena}` instead. It copies a block that cannot grow in place. Reacquire pointers
  after growth. Old copies use space until the owner reclaims the arena. Do not grow
  a collection inside a mark taken after it was created.
- For an array use `std::alloc_span(memory, count, &items)`. It checks the multiplication
  and returns `std::TOO_LARGE` or `std::NO_MEMORY`. Release the same full view with
  `std::free_span(memory, &items)`. For raw bytes call `alloc(size, alignment)`. Use a power of
  two alignment up to `alignof(max_align_t)` for portability. Zero bytes yield an empty
  chunk. For a positive request, a null `data` means failure. Initialize bytes before
  reading them unless the allocator guarantees zeros.
- Keep the descriptor returned by value. `resize(&chunk, n)` requires a live chunk
  and positive size. Failure preserves the descriptor and contents. On success
  reacquire interior pointers. `free(&chunk)` clears that descriptor only.
  Copies never confer another right to free.
- For a vector, either call `close(memory)` or transfer with `take_chunk()` and
  free the returned chunk through the same instance. Preserve the logical length
  separately if needed. The chunk describes capacity.
- Only the owner rewinds or resets an arena. Keep a marked arena stationary, check
  the rewind result and end affected borrows before reclaiming storage. Reclaiming
  space and erasing sensitive bytes are separate operations.
