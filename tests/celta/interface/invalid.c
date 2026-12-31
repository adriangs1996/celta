typedef struct {
  int value;
} Counter;
typedef struct Opaque Opaque;

interface Tag {
  int id(const Self* self);
}

impl Counter {
  int get(const Self* self); // expected-note {{declared here}}
  int once(const Self* self);
  int once(const Self* self);
}

impl Counter { // expected-error {{ambiguous operation on context}}
  int value(const Self* self);
}

impl Counter {
  long get(const Self* self) { // expected-error {{get does not match its declaration}}
    return 1;
  }
}

impl Counter {
  int once(const Self* self) {
    return 1;
  }
}

impl Counter { // expected-error {{ambiguous operation on context}}
  int once(const Self* self) {
    return 2;
  }
}

impl Counter {
  int local(const Self* self) {
    return 1;
  }
}

impl Counter { // expected-error {{ambiguous operation on context}}
  int local(const Self* self);
}

impl Tag for Opaque;
impl Tag for Opaque;

impl Tag for Opaque { // expected-error {{invalid operation declaration or body}}
  int id(const Self* self);
}

impl Tag for Opaque {
  int id(const Self* self) {
    return self.hidden; // expected-error {{incomplete definition of type 'const struct Opaque'}}
  }
}

impl Opaque {
  int clash(const Self* self);
}

struct Opaque {
  int clash;
};

impl Tag for Counter {
  int id(const Self* self) {
    return self.value;
  }
}

impl Tag for Counter; // expected-error {{duplicate implementation}}

int test(Opaque* o) {
  return o.id() + o.clash(); // expected-error {{ambiguous operation on context}}
}
