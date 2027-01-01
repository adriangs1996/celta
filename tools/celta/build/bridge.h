#pragma once
#include <stddef.h>
#include <stdint.h>

enum { CELTA_PLAN_VERSION = 1 };
enum { Link, Tool, Object, Archive, Test, Group };
typedef struct {
  const char* path;
  const size_t* inputs;
  size_t count;
  size_t priority;
  int kind;
  int selected;
} BuildJob;

typedef struct {
  uint32_t version;
  size_t size;
  void* driver;
  BuildJob* jobs;
  size_t count;
  void (*parallel)(void*, void (*)(void*, unsigned), void*);
  int (*current)(void*, size_t);
  int (*run)(void*, size_t, unsigned);
} BuildDriver;

int celta_schedule(BuildDriver* driver);
