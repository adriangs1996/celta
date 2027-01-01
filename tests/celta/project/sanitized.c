#include <pthread.h>
#include <std/queue.h>
#include <std/text.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

static uint8_t shared[] = "12";
static atomic_bool changed;
static std::Queue<uint8_t> ready;
static int handed;

// El genérico se genera al enlazar. Si no va instrumentado, TSan no ve que ordena los dos hilos.
static void* take(void* unused) {
  (void)unused;
  uint8_t token = 0;

  while (!ready.pop(&token)) {
  }

  return handed == 7 ? nullptr : &handed;
}

static void* change(void* unused) {
  (void)unused;
  shared[0] = '3';
  atomic_store_explicit(&changed, true, memory_order_relaxed);
  return nullptr;
}

// std lee memoria liberada, o que otro hilo escribe a la vez.
int main(int argc, char** argv) {
  uint64_t value = 0;

  if (argc > 1 && argv[1][0] == 'a') {
    uint8_t* text = malloc(2);

    memcpy(text, "12", 2);
    free(text);
    return !std::parse_uint({text, 2}, 10, 99, &value);
  }

  uint8_t slots[2];
  pthread_t other;
  void* wrong = nullptr;

  if (ready.init({slots, 2}) != std::OK || pthread_create(&other, nullptr, take, nullptr)) {
    return 3;
  }

  handed = 7;
  if (!ready.push(1) || pthread_join(other, &wrong) || wrong) {
    return 4;
  }

  pthread_t thread;
  bool racing = argc > 1;
  if (racing && pthread_create(&thread, nullptr, change, nullptr)) {
    return 2;
  }

  // Espera al escritor sin sincronizar los accesos a shared que TSan debe detectar.
  while (racing && !atomic_load_explicit(&changed, memory_order_relaxed)) {
  }

  bool parsed = std::parse_uint({shared, 2}, 10, 99, &value);

  if (racing) {
    pthread_join(thread, nullptr);
  }

  return !parsed || value < 12;
}
