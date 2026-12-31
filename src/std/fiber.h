#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>

namespace std {
  /// Memory for a stack, above a page that stops the program on overflow.
  typedef struct {
    unsigned char* base;
    size_t size;
  } Stack;

  static inline bool stack_open(Stack* stack, size_t size) {
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    if (size > PTRDIFF_MAX - 2 * page) {
      return false;
    }

    size = (size + page - 1) / page * page + page;
    void* base = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (base == MAP_FAILED) {
      return false;
    }

    if (mprotect(base, page, PROT_NONE)) {
      munmap(base, size);
      return false;
    }

    *stack = (Stack){base, size};
    return true;
  }

  static inline void stack_close(Stack stack) {
    munmap(stack.base, stack.size);
  }

  /// Saves the registers a call preserves, stores the stack pointer in `from`
  /// and continues where `to` was saved.
  [[gnu::naked, gnu::noinline, clang::disable_sanitizer_instrumentation]]
  static void stack_switch([[maybe_unused]] void** from, [[maybe_unused]] void* to) {
#if defined(__aarch64__)
    __asm__(
        "sub sp, sp, #160\n"
        "stp x19, x20, [sp]\n"
        "stp x21, x22, [sp, #16]\n"
        "stp x23, x24, [sp, #32]\n"
        "stp x25, x26, [sp, #48]\n"
        "stp x27, x28, [sp, #64]\n"
        "stp x29, x30, [sp, #80]\n"
        "stp d8, d9, [sp, #96]\n"
        "stp d10, d11, [sp, #112]\n"
        "stp d12, d13, [sp, #128]\n"
        "stp d14, d15, [sp, #144]\n"
        "mov x9, sp\n"
        "str x9, [x0]\n"
        "mov sp, x1\n"
        "ldp x19, x20, [sp]\n"
        "ldp x21, x22, [sp, #16]\n"
        "ldp x23, x24, [sp, #32]\n"
        "ldp x25, x26, [sp, #48]\n"
        "ldp x27, x28, [sp, #64]\n"
        "ldp x29, x30, [sp, #80]\n"
        "ldp d8, d9, [sp, #96]\n"
        "ldp d10, d11, [sp, #112]\n"
        "ldp d12, d13, [sp, #128]\n"
        "ldp d14, d15, [sp, #144]\n"
        "add sp, sp, #160\n"
        "ret\n"
    );
#elif defined(__x86_64__)
    __asm__(
        "pushq %rbp\n"
        "pushq %rbx\n"
        "pushq %r12\n"
        "pushq %r13\n"
        "pushq %r14\n"
        "pushq %r15\n"
        "subq $8, %rsp\n"
        "stmxcsr (%rsp)\n"
        "fnstcw 4(%rsp)\n"
        "movq %rsp, (%rdi)\n"
        "movq %rsi, %rsp\n"
        "ldmxcsr (%rsp)\n"
        "fldcw 4(%rsp)\n"
        "addq $8, %rsp\n"
        "popq %r15\n"
        "popq %r14\n"
        "popq %r13\n"
        "popq %r12\n"
        "popq %rbx\n"
        "popq %rbp\n"
        "retq\n"
    );
#else
#error "std::Loop needs AArch64 or x86-64"
#endif
  }

  /// A stack pointer that makes `stack_switch` enter `entry`, which must
  /// never return.
  static inline void* stack_enter(Stack stack, void (*entry)(void)) {
    void** top = (void**)(void*)(stack.base + stack.size);
#if defined(__aarch64__)
    void** saved = top - 20;

    saved[10] = nullptr;
    saved[11] = (void*)entry;
#else
    void** saved = top - 9;

    __asm__("stmxcsr %0\nfnstcw %1" : "=m"(*(uint32_t*)saved), "=m"(((uint16_t*)saved)[2]));
    saved[6] = nullptr;
    saved[7] = (void*)entry;
    saved[8] = nullptr;
#endif
    return saved;
  }
}
