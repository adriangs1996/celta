#include "second.h"
int unknown(void) {return missing::lookup(0);} // expected-error {{unknown namespace missing}}
int absent(void) {return panel::absent(0);} // expected-error {{unknown member panel::absent}}
int wrong(void) {return panel::Id(0);} // expected-error {{panel::Id is not a function or variable}}
