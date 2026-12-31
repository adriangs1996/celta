// Una operación sin receptor pertenece al tipo y se llama con Type::operación.
#include <std/memory.h>
#include <std/vector.h>

namespace auth::accounts {
  typedef struct {
    const char* name;
    int age;
  } User;

  impl User {
    Self init(User options) {
      return Self::aged(options.name, options.age ? options.age : 18);
    }

    Self aged(const char* name, int age) {
      return (Self){name, age};
    }

    int limit(void) {
      return 18;
    }

    bool adult(const Self* self) {
      return self.age >= Self::limit();
    }

    int measure(std::Allocator* memory, int count) {
      auto chunk = memory.alloc((size_t)count, 1);
      int size = (int)chunk.size;

      memory.free(&chunk);
      return size;
    }
  }

  // El tipo se ve sin calificar desde su espacio.
  int years(void) {
    return User::init((User){.name = "near"}).age;
  }
}

typedef struct {
  int n;
} Local;

impl Local {
  Self make(int n);
  int twice(int n);
}

// Con un prototipo visible, el cuerpo también puede usar el nombre del tipo.
impl Local {
  Self make(int n) {
    return (Self){Local::twice(n)};
  }

  int twice(int n) {
    return n * 2;
  }
}

generic<T>
typedef struct {
  T first;
  T second;
} Pair;

generic<T>
impl Pair<T> {
  Self of(T first, T second) {
    return (Self){first, second};
  }

  Self twin(T value) {
    return Self::of(value, value);
  }

  size_t size(void) {
    return sizeof(T);
  }

  T sum(const Self* self) {
    return self.first + self.second;
  }

  Self swapped(const Self* self) {
    return Pair<T>::of(self.second, self.first);
  }

  size_t reserve(std::Allocator* memory, T sample) {
    auto chunk = memory.alloc(sizeof(sample) * 4, alignof(T));
    size_t size = chunk.size;

    memory.free(&chunk);
    return size;
  }
}

generic<T>
Pair<T> both(T value) {
  return Pair<T>::twin(value);
}

generic<T>
size_t reserved(T value) {
  std::Heap heap = {};

  return Pair<T>::reserve(&heap, value);
}

// El mismo nombre en otro espacio no choca.
namespace shop {
  typedef struct {
    int id;
  } User;

  impl User {
    Self init(int id) {
      return (Self){id};
    }
  }
}

namespace User {
  int count(void) {
    return 3;
  }
}

typedef int (*Twice)(int);

static int calls;

typedef struct {
  int unused;
} Counter;

impl Counter {
  void hit(void) {
    ++calls;
  }
}

int main(void) {
  auto user = auth::accounts::User::init((auth::accounts::User){.name = "test"});

  if (!user.adult() || user.age != 18 || auth::accounts::years() != 18) {
    return 1;
  }

  std::Heap heap = {};

  if (auth::accounts::User::measure(&heap, 24) != 24) {
    return 2;
  }

  // Un puntero a función normal de C.
  Twice twice = Local::twice;

  if (twice(4) != 8 || Local::make(5).n != 10) {
    return 3;
  }

  // Una variable no oculta el tipo delante de ::.
  Local Local = Local::make(1);

  if (Local.n != 2) {
    return 4;
  }

  auto pair = Pair<int>::of(1, 2);
  auto nested = Pair<Pair<int>>::twin(pair);

  if (pair.sum() != 3 || pair.swapped().first != 2 || nested.second.second != 2) {
    return 5;
  }

  if (Pair<char>::size() != 1 || Pair<double>::size() != sizeof(double) || Pair<int>::reserve(&heap, 1) != 16) {
    return 6;
  }

  if (both(2.5).sum() != 5.0 || reserved(1.0) != 32) {
    return 7;
  }

  if (shop::User::init(7).id != 7 || User::count() != 3) {
    return 8;
  }

  // Al principio de una sentencia tampoco es una declaración.
  Counter::hit();
  Pair<int>::of(1, 2);

  for (Counter::hit(); calls < 3; Counter::hit()) {
  }

  int a = 1, b = 2;

  return calls != 3 || a > b || !(a < b);
}
