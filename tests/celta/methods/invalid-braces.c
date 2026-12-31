typedef struct {
  const char* name;
  int age;
} User;

int age(User user);
int read(User* user);
int first(int items[2]);
int print(const char* format, ...);
generic<T>
T same(T value) { return value; }

int test(User* user) {
  age({.nme = "x"});            // expected-error {{field designator 'nme' does not refer to any field in type 'User'}}
  age({.age = "x"});            // expected-error {{incompatible pointer to integer conversion}}
  age({1, 2, 3});               // expected-error {{incompatible integer to pointer conversion}} expected-warning {{excess elements}}
  age({.age = 1}, {});          // expected-error {{too many arguments}}
  read({.age = 1});             // expected-error {{braces cannot initialize the pointer parameter 'User *', pass the address of a compound literal}}
  first({1, 2});                // expected-error {{braces cannot initialize the pointer parameter 'int *'}}
  read({user});                 // expected-warning {{braces around scalar initializer}}
  print("%d", {1});             // expected-error {{braces need a parameter with a type, write a compound literal}}
  same({1});                    // expected-error {{cannot deduce generic type for same}}
  return 0;
}
