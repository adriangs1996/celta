interface Value {int get(const Self* self);}
interface Bad {int var(Self* self, ...);} // expected-error {{invalid operation declaration}}
typedef struct Hidden Hidden;
impl Value for Hidden {} // expected-error {{missing operation Value.get}}
typedef struct {int n;} Channel;
typedef Channel Alias;
impl Value for Channel {} // expected-error {{missing operation Value.get}}
impl Value for Channel {int extra(Self* self){return 1;}} // expected-error {{operation is not in interface}}
impl Value for Channel {int get(Self* self){return 1;}} // expected-error {{signature mismatch for Value.get}}
impl Value for Channel {int get(const Self* self){return self->missing;}} // expected-error {{no member named 'missing'}}
generic<T: Value> int read_value(T* channel){return channel->get();}
int premature(Channel* c){return read_value(c);} // expected-error {{does not implement Value}}
impl Value for Channel {int get(const Self* self){return self->n;}}
impl Value for Alias {} // expected-error {{duplicate implementation}}
typedef struct {int get;} Collision;
impl Value for Collision {int get(const Self* self){return 1;}} // expected-error {{ambiguous operation}}
