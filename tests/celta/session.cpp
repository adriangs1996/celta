#include "clang/Frontend/FrontendActions.h"
#include "clang/Tooling/Tooling.h"
#include <string>
#include <thread>
#include <vector>

static bool parse(const char *code,
                  std::vector<std::string> flags = {"-std=c23", "-fcelta"}) {
  flags.insert(flags.end(), {"-ftemplate-depth=16", "-ferror-limit=2"});
  return clang::tooling::runToolOnCodeWithArgs(
      std::make_unique<clang::SyntaxOnlyAction>(), code, flags, "unit.c");
}

static bool dialect() {
  const char *code = "namespace p { typedef int Id; } p::Id value;";
  return parse("#if __CELTA__ != 1\n#error missing dialect\n#endif\n") &&
         parse(code) && !parse(code, {"-std=c23"}) &&
         parse("#ifdef __CELTA__\n#error unexpected dialect\n#endif\n",
               {"-std=c23"}) &&
         !parse("int value;", {"-std=c17", "-fcelta"});
}

static bool recovery() {
  const char *context =
      "typedef struct {int n;} A; interface I {int get(Self *p);} "
      "interface J {int put(Self *p, int v);} "
      "generic<T> typedef struct {T x;} Box; "
      "namespace p { generic<T> typedef struct {T x;} Wrap; } ";
  for (llvm::StringRef example : {
           "namespace test { typedef int Id ; }",
           "generic < T > typedef struct { T x ; } Cell ;",
           "generic < T > T id ( T x ) { return x ; }",
           "generic < T > impl Box < T > { T get ( const Self * self ) { return self -> x ; } }",
           "impl A { int get ( const Self * self ) { return self -> n ; } }",
           "interface K { int value ( const Self * self ) ; }",
           "impl I for A { int get ( Self * self ) { return self -> n ; } }",
           "generic < T : I & J > int call ( T * p ) { return p -> get ( ) ; }",
           "int read ( I x , const I * y ) { return x . get ( ) ; }",
           "p :: Wrap < int > v ;",
           "int use ( Box < int > * p ) { return p -> x ; }"}) {
    std::string source = context;
    while (!example.empty()) {
      auto [token, tail] = example.split(' ');
      source += token.str() + " ";
      if (parse(source.c_str()) != tail.empty()) {
        llvm::errs() << "unexpected recovery result: " << source << "\n";
        return false;
      }
      example = tail;
    }
  }
  for (const char *malformed : {
           "generic<",
           "generic<>",
           "generic<T:",
           "interface",
           "impl",
           "namespace",
           "generic<T> typedef struct {T v;} B; B<B<int>>> x;",
           "generic<T> typedef struct {T v;} B; struct Loop { B<struct Loop> item; };",
           "generic<T> T recur(T v){return recur(&v);} int use(void){return recur(1);}",
           "generic<T> typedef struct { struct { T a; } inner; } Outer; typedef Outer<int> X;",
           "struct Incomplete; void f(void){ struct Incomplete a[1] = {{}}; }"}) {
    if (parse(malformed)) {
      llvm::errs() << "malformed input unexpectedly parsed: " << malformed << "\n";
      return false;
    }
  }
  return parse("generic<T> typedef struct {T v;} B; B<B<B<B<int>>>> deep;") &&
         parse("generic<T> T id(T x){return x;} int test(void){return id(1);}");
}

int main(int argc, char **argv) {
  if (argc == 2 && llvm::StringRef(argv[1]) == "--dialect")
    return !dialect();
  if (argc == 2 && llvm::StringRef(argv[1]) == "--recovery")
    return !recovery();
  const char *a = "namespace p { generic<T> typedef struct {T x;} Box; } "
                  "p::Box<int> n; int f(void){return n.x;}";
  const char *b = "namespace p { generic<T> typedef struct {T *y;} Box; } "
                  "p::Box<int> n; int *f(void){return n.y;}";
  if (!parse(a) || !parse(b) || parse("generic<T,T> int f(T v){return v;}") ||
      !parse(b) || !parse(a))
    return 1;
  bool first = false;
  std::thread thread([&] { first = parse(a); });
  bool second = parse(b);
  thread.join();
  return !(first && second);
}
