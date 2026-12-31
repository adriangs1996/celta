namespace net {
  struct Frame {
    int size;
  };

  enum Kind {
    PLAIN
  };

  typedef struct {
    int n;
  } Item;
}

struct net::Missing one;     // expected-error {{unknown struct net::Missing}}
struct net::Kind two;        // expected-error {{net::Kind is not a struct}}
union net::Frame three;      // expected-error {{net::Frame is not a union}}
enum other::Kind four;       // expected-error {{unknown namespace other}}
struct net::Item five;       // expected-error {{unknown struct net::Item}}
struct net::Frame { int n; } six; // expected-error {{define net::Frame inside a block of its namespace}}
struct net::1 seven;         // expected-error {{expected identifier}} expected-error {{expected}}
int struct net::Frame eight; // expected-error {{cannot combine with previous 'int' declaration specifier}}

int size(struct net::Frame frame) {
  return frame.missing; // expected-error {{no member named 'missing' in 'struct net::Frame'}}
}
