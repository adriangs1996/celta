#pragma once
#include <std/memory.h>

interface Stamp {
  int stamp(const Self* self);
  // Por valor: quien llama desde otro módulo solo conoce su tamaño.
  Self next(const Self* self);
}

impl Stamp for int;

namespace post {
  generic<T: Stamp>
  typedef struct {
    T inside;
    int fee;
  } Letter;

  generic<T>
  typedef struct {
    T* data;
    int uses;
  } Crate;

  generic<T: Stamp>
  impl Stamp for Letter<T>;

  // Un allocator que cuenta y envuelve a cualquier otro.
  generic<A: std::Allocator>
  impl std::Allocator for Crate<A>;

  generic<S: Stamp & std::Sized>
  int send(const S* item, int times);
}

int letters_stamped(void);
int other_total(void);
