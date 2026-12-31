// Un argumento entre llaves inicializa su parámetro, como en una declaración.
#undef NDEBUG
#include <assert.h>
#include <std/span.h>
#include <std/task.h>

typedef struct {
  const char* name;
  int age;
} User;

impl User {
  Self init(User options) {
    return (Self){options.name, options.age ? options.age : 18};
  }

  int plus(const Self* self, User other) {
    return self.age + other.age;
  }

  // También en un cuerpo cuyo tipo se conoce después.
  Self child(void) {
    return Self::init({.age = 2});
  }
}

typedef struct {
  User users[2];

  union {
    int whole;
    float part;
  };
} Team;

static int after(User user, int years) {
  return user.age + years;
}

static int total(Team team) {
  return team.users[0].age + team.users[1].age + team.whole;
}

static size_t length(std::Bytes bytes) {
  return bytes.len;
}

static int count(int* calls) {
  return ++*calls;
}

static int scalar(int value) {
  return value;
}

generic<T>
typedef struct {
  T a;
  T b;
} Pair;

// Con un cuerpo separado el valor viaja por dirección.
generic<T>
impl Pair<T> {
  Self of(Pair<T> pair);
  Self two(T a, T b);
}

generic<T>
impl Pair<T> {
  Self of(Pair<T> pair) {
    return pair;
  }

  Self two(T a, T b) {
    return Self::of({.a = a, .b = b});
  }
}

generic<T>
T either(T value, User user) {
  return user.age ? value : (T){};
}

#define SAME(x) (x)

int main(void) {
  int calls = 0;
  auto user = User::init({.name = "test"});

  assert(user.age == 18 && user.plus({.age = 2}) == 20 && User::child().age == 2);

  int (*pointer)(User, int) = after;

  assert(after({.age = count(&calls)}, 1) == 2 && calls == 1);
  assert(pointer({"x", 3}, 1) == 4 && length({}) == 0);
  assert(total({.users = {{.age = 1}, {.age = 2}}, .whole = 3}) == 6);
  assert(total({.users[1].age = 5}) == 5);

  assert(Pair<int>::two(1, 2).b == 2 && Pair<int>::of({1, 2}).a == 1);
  assert(Pair<User>::of({{.age = 1}, {.age = 2}}).b.age == 2);
  // Los demás argumentos deducen el tipo.
  assert(either(5, {.age = 1}) == 5);

  std::Direct io = {};
  auto job = io.async(after, {.age = 4}, 1);

  assert(job.await() == 5 && SAME(after({.name = "x", .age = 1}, 1)) == 2);

  // Una expresión entre paréntesis y llaves sigue siendo la de GNU.
  return __extension__({ scalar(0); });
}
