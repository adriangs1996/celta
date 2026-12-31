#include "ns_api.h"

int size(int n) {
  return n;
}

int main(void) {
  return size(40) != 40 || local::size(40) != 41 || remote::size(40) != 42;
}
