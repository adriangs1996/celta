#pragma once
#include <std/memory.h>

interface Score {
  long score(const Self* self);
}

generic<T: Score>
typedef struct {
  T* items;
  size_t len;
  [[celta::internal]] size_t capacity;
} Ranking;

generic<T: Score>
impl Ranking<T> {
  const T* best(const Self* self);
  T last(const Self* self);
  Self empty(void);
}

generic<T: Score, A: std::Allocator>
impl Ranking<T> {
  std::Status add(Self* self, A* memory, T item);
  void close(Self* self, A* memory);
  Self of(A* memory, T item);
}

long ranking_growths(void);

namespace pick {
  generic<T>
  T last(const T* items, size_t count);

  generic<T: std::Sized>
  void swap(T* a, T* b);

  // T solo viaja como puntero: acepta un tipo opaco.
  generic<T: Score>
  const T* higher(const T* a, const T* b);
}

generic<T>
typedef struct {
  T first;
  T second;
} Pair;

generic<T>
Pair<T> pair(T first, T second);

generic<T: Score>
long pair_score(Pair<T> pair);

long total_score(Score a, const Score* b);
