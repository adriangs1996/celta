generic<T> typedef struct { T item; } Payload; // expected-error {{invalid or unsupported field layout}}
struct Node { Payload<struct Node> body; };
