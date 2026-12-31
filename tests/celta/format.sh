#!/bin/sh
set -eu
celta=$1
tmp=$(mktemp -d)
trap 'rm -r "$tmp"' EXIT
cd "$tmp"
expect() {
    expected=$1
    shift
    status=0
    "$celta" format "$@" 2>diagnostic || status=$?
    if [ "$status" != "$expected" ]; then
        cat diagnostic >&2
        echo "format $* returned $status, expected $expected" >&2
        exit 1
    fi
}

echo 'IndentWidth: 9' > .clang-format
cat > input <<'SRC'
namespace panel{generic<W :std::Reader&std::Writer> int copy(W *writer){if(!writer)return 0;return 1;}}
impl panel::Writer for Output{int write(Self*self,int n){for(int i=0;i<n;++i)self->n++;return n;}}
SRC
cat > expected <<'SRC'
namespace panel {
  generic<W: std::Reader & std::Writer>
  int copy(W* writer) {
    if (!writer) {
      return 0;
    }

    return 1;
  }
}

impl panel::Writer for Output {
  int write(Self* self, int n) {
    for (int i = 0; i < n; ++i) {
      self.n++;
    }

    return n;
  }
}
SRC

cp input "a panel.c"
cp input panel.h
chmod +x panel.h
expect 1 --check "a panel.c" panel.h
cmp input "a panel.c"
cmp input panel.h
expect 2 "a panel.c" --style=Google
cmp input "a panel.c"
expect 0 - <input >output
cmp expected output
expect 0 "a panel.c" panel.h
cmp expected "a panel.c"
cmp expected panel.h
test -x panel.h
expect 0 --check "a panel.c" panel.h
expect 0 - <expected >output
cmp expected output

# Un parámetro puntero no es un producto aunque falte Self*.
cat > type.c <<'SRC'
impl User {
  Self of(std::Allocator* memory, User* parent);
  Self pair(Pair<int, char*>* from, int a);

  int area(User a, User* b) {
    return Self::product(a * b, *b);
  }
}
SRC
expect 0 --check type.c

cat > literals <<'SRC'
// generic<T : A&B> p->value
const char* text = "impl A for T { generic<T : A&B> } p->value";
#define MESSAGE b"hello"
auto bytes = b"p->value\0"
             b"!" MESSAGE;
auto length = b"abc".len;
SRC
expect 0 --check - <literals
cat > members.c <<'SRC'
#define FIELD(p) ((p)->value)
// clang-format off
int kept(Box* p) { return p->value; }
// clang-format on
int read(Box* p) {
  return (p++)->next->get();
}
SRC
expect 1 --check members.c
expect 0 members.c
grep -Fq 'return (p++).next.get();' members.c
grep -Fq '#define FIELD(p) ((p)->value)' members.c
grep -Fq 'int kept(Box* p) { return p->value; }' members.c
expect 0 --check members.c
echo 'generic<T> int f(const std::Span<std::Span<T>>*s){return s->len;}' | "$celta" format - >output
grep -Fq 'int f(const std::Span<std::Span<T>>* s)' output
expect 2 missing.c
echo 'int broken( {' >incomplete.c
cp incomplete.c before
expect 2 incomplete.c
cmp before incomplete.c
ln -s incomplete.c link.c
expect 2 link.c
test -L link.c

printf '#include <z.h>\n#include <a.h>\n' | "$celta" format - >output
printf '#include <a.h>\n#include <z.h>\n' | cmp - output
printf 'int n;\0' >binary
cp binary before
expect 2 binary
cmp before binary

cat > enum_and_braces.c <<'SRC'
enum Mode {
  Fast,
  Safe
};

int choose(int generic) {
  if (generic) return 1;
  else if (generic < 0) return -1;
  else return 0;
}
SRC
cat > enum_and_braces.expected <<'SRC'
enum Mode {
  Fast,
  Safe,
};

int choose(int generic) {
  if (generic) {
    return 1;
  } else if (generic < 0) {
    return -1;
  } else {
    return 0;
  }
}
SRC
expect 0 - <enum_and_braces.c >output
cmp enum_and_braces.expected output
expect 0 --check - <enum_and_braces.expected

cat > macro_cases.c <<'SRC'
#define ENUM_DEF enum Flag { One, Two }

int ok(int s) {
  return WIFEXITED(s) && !WEXITSTATUS(s);
}
SRC
cat > macro_cases.expected <<'SRC'
#define ENUM_DEF \
  enum Flag {    \
    One,         \
    Two,         \
  }

int ok(int s) {
  return WIFEXITED(s) && !WEXITSTATUS(s);
}
SRC
expect 0 - <macro_cases.c >output
cmp macro_cases.expected output

printf '   \n' >blank.c
expect 1 --check blank.c
expect 0 blank.c
printf '\n' | cmp - blank.c
expect 0 --check blank.c

# Multi-file batch must not leak per-file style state across files.
cat > plain.c <<'SRC'
int mul(int a, int b) {
  return a * b;
}
SRC
expect 0 --check expected enum_and_braces.expected plain.c

# Multi-param TypeNames pointer spacing, comments in bounds, generic as C identifier,
# do-without-braces, preprocessor inside control flow, and #define control keywords.
cat > dialect_edges.c <<'SRC'
generic<K, V /* c */ : std::Reader&std::Writer>

int pair_fn(K *a, V *b, Self *s) {
  int generic = 1, x = 0;
  if (generic < 2 && 3 > x)
#ifdef FLAG
    x++;
#endif
  do x++; while (x < 3);
  return generic + x;
}

#define RUN_LOOP(n) for (int i = 0; i < (n); ++i) step(i)
SRC
cat > dialect_edges.expected <<'SRC'
generic<K, V /* c */ : std::Reader & std::Writer>
int pair_fn(K* a, V* b, Self* s) {
  int generic = 1, x = 0;
  if (generic < 2 && 3 > x) {
#ifdef FLAG
    x++;
#endif
  }
  do {
    x++;
  } while (x < 3);
  return generic + x;
}

#define RUN_LOOP(n)                 \
  for (int i = 0; i < (n); ++i) {   \
    step(i)                         \
  }
SRC
expect 0 - <dialect_edges.c >output
grep -Fq 'int pair_fn(K* a, V* b, Self* s)' output
grep -Fq 'std::Reader & std::Writer' output
grep -Fq 'do {' output
# Idempotency check
expect 0 - <output >output2
cmp output output2

# CRLF blank line removal after generic<...>
printf 'generic<T>\r\n\r\nint id(T* x) {\r\n  return *x;\r\n}\r\n' >crlf.c
expect 0 - <crlf.c >crlf.out
if grep -q '^$' crlf.out; then
  cat crlf.out >&2
  exit 1
fi
grep -Fq 'int id(T* x)' crlf.out

# Definitions inside impl and around generic, impl and interface get one blank line.
cat > separate.c <<'SRC'
typedef int impl;
impl count;
interface Size {
  int size(const Self* self);
  int room(const Self* self);
}
// Attached to the generic.
generic<T>
typedef struct {
  T value;
} Box;
generic<T>
impl Box<T> {
  int limit(const Self* self);
  int get(const Self* self) {
    int slots[] = {1, 2};
    if (self->value) {
      return slots[0];
    }
    return 0;
  } // tail
  // Attached to set.
  [[nodiscard]] int set(Self* self) {
    return 1;
  }
#if A
  int one(Self* self) {
    return 1;
  }
#else
  int one(Self* self) {
    return 2;
  }
#endif
  int empty(Self* self) {}

  int last(Self* self) {}
}
int plain[] = {1, 2};
namespace box {
  generic<T>
  T first(T a) {
    return a;
  }
  generic<T>
  T second(T a) {
    return a;
  }
  impl Size for Counter {
    int size(const Self* self) {
      return 1;
    }
    int room(const Self* self) {
      return 2;
    }
  }
}
// clang-format off
impl Raw {
  int a(Self* self) { return 1; }
  int b(Self* self) { return 2; }
}
SRC
cat > separate.expected <<'SRC'
typedef int impl;
impl count;

interface Size {
  int size(const Self* self);
  int room(const Self* self);
}

// Attached to the generic.
generic<T>
typedef struct {
  T value;
} Box;

generic<T>
impl Box<T> {
  int limit(const Self* self);

  int get(const Self* self) {
    int slots[] = {1, 2};

    if (self.value) {
      return slots[0];
    }

    return 0;
  } // tail

  // Attached to set.
  [[nodiscard]] int set(Self* self) {
    return 1;
  }
#if A
  int one(Self* self) {
    return 1;
  }
#else
  int one(Self* self) {
    return 2;
  }
#endif
  int empty(Self* self) {}

  int last(Self* self) {}
}

int plain[] = {1, 2};

namespace box {
  generic<T>
  T first(T a) {
    return a;
  }

  generic<T>
  T second(T a) {
    return a;
  }

  impl Size for Counter {
    int size(const Self* self) {
      return 1;
    }

    int room(const Self* self) {
      return 2;
    }
  }
}

// clang-format off
impl Raw {
  int a(Self* self) { return 1; }
  int b(Self* self) { return 2; }
}
SRC
expect 0 - <separate.c >output
diff separate.expected output
expect 0 --check - <separate.expected
printf 'impl A {\r\n  int f(Self* self) {}\r\n  int g(Self* self) {}\r\n}\r\n' | "$celta" format - >output
printf 'impl A {\r\n  int f(Self* self) {}\r\n\r\n  int g(Self* self) {}\r\n}\r\n' | cmp - output

# Logical blocks inside a body: docs/code-style.md of Telar, on tokens.
cat > blocks.c <<'SRC'
static int blocks(Input* in, int (*call)(int)) {
  trace(in);
  static_assert(sizeof(int) == 4);
  const int count = in->len, *first = in->data;
  if (!first) {
    return 0;
  }
  std::Span<Entry<int, int>> rows = {};
  if (in->rows) {
    use(rows);
  }
  int (*next)(int) = call;
  if (next) {
    next(count);
  } // tail
  // Attached to the loop.
  for (int i = 0; i < count; ++i) {
    use(i);
  }
  do {
    step();
  } while (more());
  defer {
    leave();
  }
  emit((Event){
      .kind = 1,
      .size = count,
  });
  switch (count) {
    case 0: {
      use(0);
    }
    case 1:
      int one = 1;
      use(one);
      break;
    default:
      break;
  }
  EACH(item, in) {
    int n = item->n;
    use(n);
  }
  retry:
  count * first;
  in->len = 0;
  rows.at(0);
  auto value = rows.at(1);
  // Attached to the call.

  use(value);
  int last = ({
    int x = 1;
    use(x);
    x;
  });
  return last;
}

static void directives(void) {
  int fd = 0;
#ifdef A
  if (fd) {
    use(fd);
  }
#else
  use(1);
#endif
  // clang-format off
  int kept = 0;
  use(kept);
  // clang-format on
  struct Point p = {1, 2}; use(p);
  ALL(close)
  if (fd) {
    use(fd);
  }
  std::Span<const typeof(p.rows[0])> rows = {p.rows, 2};
  use(rows);
}
SRC
cat > blocks.expected <<'SRC'
static int blocks(Input* in, int (*call)(int)) {
  trace(in);
  static_assert(sizeof(int) == 4);
  const int count = in.len, *first = in.data;
  if (!first) {
    return 0;
  }

  std::Span<Entry<int, int>> rows = {};

  if (in.rows) {
    use(rows);
  }

  int (*next)(int) = call;
  if (next) {
    next(count);
  } // tail

  // Attached to the loop.
  for (int i = 0; i < count; ++i) {
    use(i);
  }

  do {
    step();
  } while (more());

  defer {
    leave();
  }

  emit((Event){
      .kind = 1,
      .size = count,
  });

  switch (count) {
  case 0: {
    use(0);
  }
  case 1:
    int one = 1;

    use(one);
    break;
  default:
    break;
  }

  EACH(item, in) {
    int n = item.n;

    use(n);
  }

retry:
  count* first;

  in.len = 0;
  rows.at(0);
  auto value = rows.at(1);
  // Attached to the call.

  use(value);
  int last = ({
    int x = 1;

    use(x);
    x;
  });

  return last;
}

static void directives(void) {
  int fd = 0;
#ifdef A
  if (fd) {
    use(fd);
  }
#else
  use(1);
#endif
  // clang-format off
  int kept = 0;
  use(kept);
  // clang-format on
  struct Point p = {1, 2};

  use(p);
  ALL(close)
  if (fd) {
    use(fd);
  }

  std::Span<const typeof(p.rows[0])> rows = {p.rows, 2};

  use(rows);
}
SRC
expect 0 - <blocks.c >output
diff blocks.expected output
expect 0 --check - <blocks.expected

# Trailing comments lose their shared alignment once a blank line splits them.
printf 'impl A {} // one\nimpl Longer {} // two\n' | "$celta" format - >output
printf 'impl A {} // one\n\nimpl Longer {} // two\n' | cmp - output

# CLI error paths
expect 0 --help
expect 2
expect 2 --check
expect 2 - plain.c
mkdir subdir
expect 2 subdir
expect 1 --check plain.c input

# A fresh bound for each direct parameter, including each method in a block.
cat > implicit.c <<'SRC'
generic<L: Value, R: Value>
int sum(const L* l, R r);
generic<R: net::http::Reader>
int drain(R* reader);
generic<T, A: std::Allocator>
impl List<T> {
  void grow(Self* self, A* memory);
  void close(Self* self, A* memory);
}
SRC
expect 1 --check implicit.c
expect 0 implicit.c
grep -Fx 'int sum(const Value* l, Value r);' implicit.c
grep -Fx 'int drain(net::http::Reader* reader);' implicit.c
grep -Fx 'generic<T>' implicit.c
test "$(grep -c 'std::Allocator\* memory' implicit.c)" = 2
expect 0 --check implicit.c

cat > keep.c <<'SRC'
generic<T: Value>
void shared(T* a, T* b);
generic<T: Value>
T result(T t);
generic<T: A & B>
void both(T arg);
generic<T: Value>
void nested(List<int, T, int> arg);
generic<T: Value>
void callback(int (*fn)(int, T, int));
generic<A: Value, B: Value>
void reversed(B b, A a);
generic<T: Value>
void already_implicit(Other b, T a);
typedef int Alias;
generic<T: Alias>
void shadowed(T t);
generic<T: Value>
void named(T t) { T copy = t; }
#define COPY U local
generic<U: Value>
void macro(U t) { COPY = t; }
// clang-format off
generic<V: Value>
void disabled(V v);
// clang-format on
SRC
expect 0 keep.c
test "$(grep -c '^generic<' keep.c)" = 11
expect 0 --check keep.c

printf 'generic<T: Value> int f(T t) { return t.value(); }\ngeneric<U: Value> int h(U t) { return t.value(); }\n' | "$celta" format - >output
if grep -q 'generic' output; then exit 1; fi
expect 0 --check output

printf 'namespace a::b{int f(void);namespace c{int g(void);}}\n' | "$celta" format - >output
cat > expected <<'SRC'
namespace a::b {
  int f(void);

  namespace c {
    int g(void);
  }
}
SRC
diff expected output

# Las macros que listan elementos conservan sus comas y sus directivas.
cat > macros.c <<'SRC'
enum Kind { KIND_NONE,
#define X(name) KIND_##name,
  KINDS(X)
#undef X
};
enum Level { LOW,
#ifdef TALL
  HIGH
#endif
};
enum Mixed { KINDS(NAME) COUNT };
enum Value { A, B = SHIFT(1, 2) };

DEFINE_LIST(int)
typedef struct { int count; FIELD(int, items) FIELD(char, names)
  int last; } Bag;
API(1)
generic<T: std::Key> T* pick(T* a, T* b) { return a; }
#define WORDS(...) (Words){__VA_ARGS__}
#define PLACE(x) &(const Place){.x = (x)}
#define OPEN(x) ) { // sigue en otra macro
#define READER(T) impl std::Reader for T { std::IOResult read(Self* self, std::Buffer dst) { return self.in.read(dst); } }
#define PICK(name) generic<T:std::Key&std::Sized> T* name(T* x);
SRC
cat > macros.expected <<'SRC'
enum Kind {
  KIND_NONE,
#define X(name) KIND_##name,
  KINDS(X)
#undef X
};

enum Level {
  LOW,
#ifdef TALL
  HIGH,
#endif
};

enum Mixed {
  KINDS(NAME)
  COUNT,
};

enum Value {
  A,
  B = SHIFT(1, 2),
};

DEFINE_LIST(int)

typedef struct {
  int count;
  FIELD(int, items)
  FIELD(char, names)
  int last;
} Bag;

API(1)
generic<T: std::Key>
T* pick(T* a, T* b) {
  return a;
}

#define WORDS(...) (Words){__VA_ARGS__}
#define PLACE(x) &(const Place){.x = (x)}
#define OPEN(x) ) { // sigue en otra macro
#define READER(T)                                     \
  impl std::Reader for T {                            \
    std::IOResult read(Self* self, std::Buffer dst) { \
      return self.in.read(dst);                       \
    }                                                 \
  }
#define PICK(name)                  \
  generic<T: std::Key & std::Sized> \
  T* name(T* x);
SRC
expect 0 - <macros.c >output
diff macros.expected output
expect 0 --check macros.expected
printf '#a){//' >unfinished.c
expect 0 - <unfinished.c >/dev/null
printf 'void broken( {\n' >broken.c
expect 2 broken.c
