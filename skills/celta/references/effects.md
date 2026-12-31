# Effects, I/O and tasks

Choose the smallest contract the caller uses. In `<std/io.h>`, `std::Reader` takes
a writable `std::Buffer` and `std::Writer` takes read-only `std::Bytes`. Pass the
address of a concrete context to `std::Writer* writer`. Implement the exact
signature with `impl std::Writer for Output`. Keep buffering and pending conditions
in the context. The caller decides when to wait, retry, drain or close.

[Run a partial write, block and resume](effects.c).

- On a direct call inspect both `count` and `status`. For nonempty input, success
  transfers 1 through `len` bytes. Other statuses transfer zero. Report an error
  after partial progress on the next call. Zero-length requests succeed with zero.
- For a whole range use `std::read_all(reader, &pending)` or
  `std::write_all(writer, &pending)`. These already consume each successful prefix.
  On `std::WOULD_BLOCK` keep the backing storage alive, wait for readiness and
  resume with the remaining view. An empty view needs no call. A completed write
  means the context accepted the bytes. Check any separate drain requirement.
  When each call has its own deadline, call `read` or `write` and give the result to
  `std::advance_io(&pending, result)`.
- A `std::Descriptor` from `<std/descriptor.h>` borrows the fd and leaves close to the owner.
  Use `{.fd = 0}` for standard input. It inherits the descriptor's blocking mode.
  [Read and write in pieces](stream.c). Check `prepare()` before using readiness
  notifications. It makes the fd nonblocking for all users of the same open file
  description. Handle `std::WOULD_BLOCK`. The application owns the `SIGPIPE` policy
  for pipes. For a stream socket set `.socket = true` to suppress it per send.
  For time or randomness, constrain on `std::Clock`
  or `std::Random` and pass `std::System` or a deterministic test context.

For tasks read `<std/task.h>` and `share/celta/docs/io.md` in the installation.
Take `std::Io* io` only in functions that start work or wait. A function that moves
data needs just `std::Reader` and `std::Writer`. The caller picks the executor:
`std::Direct` in place, `std::Threads<A>` on one thread per call, or `std::Loop<A>` on
the caller's thread with a stack per call. Call `close()` on the loop after collecting its tasks.
[Run the same function on a loop and cancel it](task.c).

1. Start with `auto job = io.async(fn, args...)`. It never fails: without room it runs
   `fn` in place. When two calls wait for each other use
   `io.concurrent(&job, fn, args...)` and check for `std::FULL`.
2. End every future with `job.await()` or `job.cancel()`, and put a `cancel` in `defer`
   when the function can return early. Both return the result of `fn`. Whatever the
   arguments point to must live until then, and the executor must not move.
3. Wrap descriptors with `std::stream(&io, &descriptor)` after `prepare()` so reads and
   writes wait through `io`. Send DNS or long computations to `io.blocking(fn, args...)`.
   On a loop, anything that blocks the thread stops every other task.
4. Return a status that carries `std::CANCELLED`. After a cancel every wait of that task
   returns it, so cleanup cannot wait. A call inside `io.blocking` runs to its end.
