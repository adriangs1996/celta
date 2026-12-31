// Un tipo y un espacio no comparten nombre dentro del mismo espacio.
namespace auth {
  typedef struct {
    int age;
  } User; // expected-note {{previous definition}}

  namespace User { // expected-error {{redefinition of 'User' as different kind of symbol}}
    int init(void);
  }

  namespace Role { // expected-note {{previous definition}}
    int init(void);
  }

  typedef int Role; // expected-error {{redefinition of 'Role' as different kind of symbol}}

  // Las etiquetas de C se nombran con struct y no chocan.
  struct Tag {
    int n;
  };

  namespace Tag {
    int init(void);
  }
}

namespace shop {
  typedef int User;
}

namespace User {
  int count(void);
}

generic<T>
typedef struct {
  T value;
} Box; // expected-note {{previous definition}}

namespace Box { // expected-error {{redefinition of 'Box' as different kind of symbol}}
}

namespace outer {
  namespace Item { // expected-note {{previous definition}}
  }
}

namespace outer {
  generic<T>
  typedef struct {
    T value;
  } Item; // expected-error {{redefinition of 'Item' as different kind of symbol}}
}

int local(void) {
  typedef int User;

  return (User)1;
}
