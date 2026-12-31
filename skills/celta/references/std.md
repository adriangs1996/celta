# Collections, views and parsers

Search `include/std/` and `share/celta/docs/std.md` in the installation before implementing
a primitive. Keep application limits, eviction, identity and protocol rules in the
client. [See a lookup that copies a borrowed result before mutation](std.c).

| Need | Header and contract |
|---|---|
| Pass literal bytes | `b"hello"` borrows static storage as `std::Bytes`. Its length excludes the final terminator and includes embedded zeros. Use `b""` for an empty literal. A `std::Buffer` needs writable storage. |
| Borrow contiguous data | `<std/span.h>` provides `std::Span<T>`, read-only `Bytes` and writable `Buffer`. Backing storage must outlive the view. Check `at(i)` for null. A failed `slice(start, count, &out)` leaves the output unchanged. `view()` lends the same elements read-only, so a `Buffer` reaches a `Bytes` parameter. |
| Grow an ordered sequence | `<std/vector.h>` provides `std::Vector<T>`. Start with `{}`. Reserve total capacity, check `push` and reacquire views after growth. Copy many with `append`. Reserve elements to write directly with `extend`, then `truncate` the rest. Drop one in order with `remove`. `push_assume_capacity` returns `std::FULL` at the limit. |
| Build a custom index | `<std/hash.h>` provides `std::Key`, `std::hash_mix` and `std::hash_bytes` independently of the map. `hash_bytes` values may change between versions, so do not store or send them. Use `generic<K: std::Key>` to call `hash` and `equal`. |
| Look up a key | `<std/hash_map.h>` includes `<std/hash.h>` and provides `std::HashMap<K, V>`. Check `put`. Copy the value behind `find` before mutation. Null means missing, zero can be a valid value. `find` lends a `const V*`. To change values in place keep them in a `std::Vector` and map each key to its index. To visit everything walk `slots` and skip those without `used`. A `Bytes` key only borrows: copy it with `std::alloc_span` when its buffer is reused. |
| Pass items between one producer and one consumer | `<std/queue.h>` provides `std::Queue<T>` over a borrowed power-of-two ring. Check initialization and handle full and empty results. |
| Read data without copying | Use `<std/text.h>` for splitting and integer parsing, `<std/utf8.h>` for scalar validation and `<std/binary.h>` for `take_bytes` and `read_le`. Keep output and cursor separate. Invalid fields leave the cursor in place. |

`bool`, standard C integers including `size_t`, and `std::Bytes` by content implement `std::Key`. Keep key bytes
live and immutable while stored. For another key type write `impl std::Key for T` with
`hash(self, seed)` and `equal(self, other)` as in the example. Equal keys must hash alike
for a fixed seed. Keep the seed stable. A second policy for one type needs a wrapper struct.

The headers only declare. Link native programs with `celta cc` and `libcelta_std.a`,
adding `--driver-mode=g++` when the program also contains C++.
ThinLTO (`-flto=thin`) allows inlining across modules.

Vectors and maps store values by copy. Release owned resources inside elements
before discarding them. `clear()` retains capacity. `close(memory)` releases storage
through the original allocator. Exercise the empty, full and failed-growth cases.
