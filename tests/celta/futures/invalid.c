#include <std/task.h>

static void nothing(void) {}

static int plus(int a, int b) {
  return a + b;
}

static int sized(int n, int (*rows)[n]) {
  return n + rows[0][0];
}

generic<T>
T twice(T value) {
  return value + value;
}

interface Shape {
  int area(const Self* self);
}

int area(const Shape* shape) {
  return shape.area();
}

int through(Shape* io) {
  return io.async(plus, 1, 2).await(); // expected-error {{async is not an operation of the declared interfaces}}
}

typedef struct {
  int x;
} Plain;

int main(void) {
  std::Direct io = {};
  Plain plain = {};
  int count = 1;
  int rows[1][1] = {};
  int (*dynamic)[count] = rows;

  (void)io.async();                      // expected-error {{async needs a function to call}}
  (void)io.async(nothing);               // expected-error {{async needs a function that returns a value, such as std::Status}}
  (void)io.async(plus, 1);               // expected-error {{too few arguments to function call}}
  (void)io.async(plus, 1, "2");          // expected-error {{incompatible pointer to integer conversion}}
  (void)io.async(count, 1);              // expected-error {{called object type 'int' is not a function or function pointer}}
  (void)io.async(area, &plain);          // expected-error {{does not implement Shape required by area}}
  (void)io.async(plain.area);            // expected-error {{no member named 'area'}}
  (void)plain.async(plus, 1, 2);         // expected-error {{no member named 'async'}}
  (void)io.async(sized, count, dynamic); // expected-error {{async cannot keep an argument whose size is not constant}}
  io.async(plus, 1, 2);                  // expected-warning {{ignoring return value}}
  int (*pointer)(int) = twice;           // expected-error {{generic 'twice' has no address, call it to choose its types}}

  (void)pointer;

  while (count) {
    defer {
      break; // expected-error {{cannot break out of a defer statement}}
    }
  }
}
