# Biblioteca estándar de Celta

Con [`celta cc` y CMake](../README.md#consumir-celta-con-cmake) selecciona el dialecto
enlazando `CELTA::std`. Cada cabecera se puede incluir por separado y solo declara.
Los cuerpos están en [`src/std/`](../src/std/) y viajan dentro de `libcelta_std.a`.
`celta cc` genera al enlazar las versiones que usa el programa. [ThinLTO](interfaz-y-codigo.md#11-coste) permite integrar llamadas entre módulos.

## Un índice de posiciones

```c
#include <std/hash_map.h>

typedef std::HashMap<uint32_t, uint32_t> PositionIndex;

int main(void) {
  std::Heap heap = {};
  PositionIndex panes = {.seed = 23};
  if (panes.put(&heap, 42, 0) != std::OK) {
    return 1;
  }
  const uint32_t* position = panes.find(42);
  bool found = position && *position == 0;
  panes.close(&heap);
  return found ? 0 : 1;
}
```

El [panel cargable](../tests/celta/consumer/module.c) usa el mismo contrato
con una arena. El ID, la posición y la política de refresco pertenecen al
panel. Las claves y los valores se pasan por valor. Los punteros que contengan
siguen siendo préstamos.

## Memoria y colecciones

- [`std/memory.h`](../include/std/memory.h) define `Allocator`. En una
  función recibe `std::Allocator* memory` y llama a
  `memory.alloc(size, alignment)`, `memory.resize(&chunk, size)` y
  `memory.free(&chunk)`. Un `MemoryChunk` vacío señala fallo de reserva.
  Un fallo de `resize` conserva los datos y el descriptor. Una liberación
  válida lo vacía. Usa el mismo contexto hasta liberar.
- `alloc_span(memory, n, &items)` reserva `n` elementos y deduce el tipo de `items`.
  Comprueba el tamaño antes de multiplicar. Devuelve `std::TOO_LARGE` o
  `std::NO_MEMORY` y conserva la salida. Libera con `free_span(memory, &items)`
  la misma vista completa.
- `Heap` empieza a cero. `Arena` toma un búfer prestado con `init(data, size)`.
  `VirtualArena` empieza a cero y reserva con `init(size)`. Solo el dueño
  gestiona `mark`, `rewind`, `reset`, `erase` y `close`. El último bloque
  puede crecer en su sitio. Un bloque intermedio puede rechazar el crecimiento.
  Ambas reglas conservan las direcciones entregadas.
- `MovingArena moving = {&arena}` presta una `VirtualArena` y traslada los bloques
  que no pueden crecer en su sitio. Úsalo cuando varias colecciones crecen en
  la misma arena. Tras cada `resize` o `push` vuelve a obtener punteros y vistas.
  Las copias anteriores ocupan espacio hasta `rewind`, `reset`, `erase` o `close`.
  No hagas crecer dentro de una marca una colección anterior a ella. `rewind`
  recuperaría también el bloque trasladado. El dueño mantiene viva la arena.
- `memory_erase` borra un rango escribible. Se aplican las
  [precondiciones de memoria](contratos.md#3-implementaciones).
- [`std/span.h`](../include/std/span.h) ofrece `Span<T>`, `Bytes` y `Buffer`.
  `auto name = b"hola"` crea un `Bytes` de cuatro bytes de solo lectura.
  Con `<std/text.h>` puedes comparar el contenido con `std::text_equal(name, b"hola")`.
  El respaldo debe seguir vivo. `at(i)` devuelve un puntero o `nullptr`.
  `slice(start, count, &out)` conserva la salida al fallar. `view()` presta los
  mismos elementos como `Span<const T>`, también desde un `Vector<T>`.
- [`std/vector.h`](../include/std/vector.h) ofrece `Vector<T>`. Inicializa con
  `{}`. `reserve(memory, n)` pide capacidad total. `push(memory, value)`
  copia el valor antes de crecer. `push_assume_capacity(value)` devuelve
  `std::FULL` si falta espacio. `pop(&out)` conserva la salida al fallar.
  `span()` y `at(i)` prestan almacenamiento. Una reubicación invalida esos
  préstamos. `clear()` conserva la capacidad. `close(memory)` libera la
  reserva y `take_chunk()` la transfiere al llamador, que debe liberarla.
  `append(memory, items)` copia varios elementos, incluso del propio vector.
  `extend(memory, n, &slots)` añade `n` elementos sin iniciar y los presta para
  escribirlos, por ejemplo al leer de un descriptor. Quita los sobrantes con
  `truncate(len)`, que devuelve `std::OUT_OF_RANGE` si hay menos. `append`, `extend`
  y `push` conservan el vector si falla el crecimiento. `remove(i)` quita un
  elemento y conserva el orden.
- [`std/hash.h`](../include/std/hash.h) ofrece `Key`, `hash_mix` y `hash_bytes`
  para [usar claves sin depender del mapa](../tests/celta/std/hash.c).
  El valor de `hash_bytes` depende del orden de bytes y puede cambiar entre
  versiones. No lo guardes ni lo envíes a otro proceso.
  `bool`, los enteros estándar de C (incluido `size_t`) y `Bytes` por contenido
  implementan `Key`. Para otras claves define `impl std::Key for T` con
  `uint64_t hash(const Self* self, uint64_t seed)` y
  `bool equal(const Self* self, const Self* other)`. Claves iguales deben producir
  el mismo hash para la misma semilla. Puede haber colisiones. Otra política
  para el mismo tipo necesita un tipo envolvente.
- [`std/hash_map.h`](../include/std/hash_map.h) incluye `<std/hash.h>` y ofrece
  `HashMap<K, V>` para claves `K` que implementan `Key`. Mantén la semilla estable
  durante el uso. Para `Bytes`, mantén vivos e inmutables los bytes hasta
  sustituir o retirar la clave.
  `reserve(memory, n)` garantiza espacio para `n` claves. `capacity()` indica
  cuántas caben. Una reserva fallida conserva la tabla. `put` inserta o
  sustituye, `find` devuelve `const V*` o `nullptr` y `remove` informa si
  retiró una entrada. Trata el resultado de `find` como prestado hasta la
  siguiente mutación. `clear()` termina los préstamos de claves y conserva
  la capacidad. `close(memory)` libera el almacenamiento. Ninguna colección
  destruye automáticamente los recursos contenidos en sus elementos.
- [`std/testing.h`](../include/std/testing.h) solo se instala con
  `CELTA_BUILD_TESTING=ON`. Enlaza `CELTA::testing`. `Tracking<A>` y `Failing<A>`
  envuelven cualquier allocator, también entre sí. Inicializa
  `std::Tracking<std::Heap> tracker = {.backing = &heap}` y comprueba `check()` antes de `reset()`.
  `failing.init(&tracker, n)` falla una reserva o cambio de tamaño
  contando desde cero. [Pruebas de colecciones](../tests/celta/std/collections.c).

### Probar la memoria de un consumidor

Ejecuta la misma operación con entradas que cubran el caso vacío, el crecimiento,
los límites y los errores tras un resultado parcial. Usa la cobertura de ramas para
elegir nuevas entradas. Comprueba los resultados, los datos conservados y el reintento.
Evita fijar la capacidad interna, las direcciones o la cantidad de reservas salvo
que formen parte del contrato público.

Como en el [cliente con cuota](../tests/consumer/heap.c), repite cada entrada con
un contexto limpio y falla sucesivamente los intentos de `alloc` o `resize` a partir
de cero. Termina cuando el índice elegido quede fuera de los intentos observados,
incluso si la operación se recupera internamente de algún fallo. Tras liberar los
resultados, exige `tracker.check() == std::OK` antes de `tracker.reset()`.

El seguimiento detecta fugas, descriptores ajenos, liberaciones mediante copias
caducadas y alteraciones de las guardas. Solo ve las reservas que pasan por él.
Repite con el contexto real y ASan/UBSan para ejercitar las vidas de las vistas
y la recuperación en arenas. En producción desactiva `CELTA_BUILD_TESTING`,
los sanitizadores y la cobertura. El consumidor enlaza únicamente `CELTA::std`.

## Datos, E/S y recursos

Todas las entradas de la tabla pertenecen a `std::`. Los códigos de
[`Status`](../include/std/status.h) también: `std::OK`, `std::NO_MEMORY`. El compilador avisa si se descarta un `Status` o un `IOResult`, también
en métodos y genéricos. Usa `(void)` para ignorarlo a propósito.
Las operaciones de sistema que devuelven `int` indican éxito con cero.

| Cabecera | Operaciones |
|---|---|
| [`std/text.h`](../include/std/text.h) | `text_equal`, `text_find`, `text_split`, `parse_uint` y `parse_int` trabajan con vistas prestadas. |
| [`std/utf8.h`](../include/std/utf8.h) | `utf8_valid`, `utf8_next` y `utf8_prefix` validan escalares y conservan sus salidas ante entradas inválidas. |
| [`std/binary.h`](../include/std/binary.h) | `take_bytes` y `read_le` solo avanzan tras validar el campo. Mantén las salidas separadas del cursor. |
| [`std/io.h`](../include/std/io.h) | `Reader.read(Buffer)` y `Writer.write(Bytes)` devuelven `IOResult`. `System` implementa `Clock` y `Random` con `monotonic_ns`, `wall_ms` y `fill`. |
| [`std/descriptor.h`](../include/std/descriptor.h) | `Descriptor` presta un fd, implementa ambas interfaces y ofrece `prepare()` y `peer(&uid)`. El dueño cierra el fd. |
| [`std/queue.h`](../include/std/queue.h) | `Queue<T>.init(Span<T>)` toma un anillo prestado de tamaño potencia de dos. Un productor llama a `push(value)` y un consumidor a `pop(&out)`. `Wakeup` ofrece `init`, `notify`, `drain` y `close`. |
| [`std/shared_memory.h`](../include/std/shared_memory.h) | `SharedMemory.init(name, size)` crea un objeto. `take_name()` transfiere la obligación de retirar el nombre antes de `close()`. `shared_open` y `shared_read` abren y leen por posición. |

El contexto gestiona los búferes. `read_all(reader, &pending)` y
`write_all(writer, &pending)` actualizan la vista con cada progreso. Ante
`std::WOULD_BLOCK` conserva y reanuda el sufijo. Una longitud cero no
invoca al contexto. Si cada llamada tiene su propio plazo, llama tú a `read` o
`write` y pasa el resultado a `advance_io(&pending, result)`. El formato, el protocolo y el bucle de eventos quedan
en la aplicación. Consulta los [contratos de recursos](contratos.md#10-recursos-locales)
y la [prueba de integración](../tests/celta/std/io.c).

## Tareas

[`std/task.h`](../include/std/task.h) define `Io`, que lanza trabajo y espera.
`Reader` y `Writer` mueven datos y no lo conocen.

```c
std::Loop<std::Heap> io = {.memory = &heap};
defer {
  io.close();
}

auto from = std::stream(&io, &client);
auto to = std::stream(&io, &server);
auto job = io.async(copy, &from, &to);

defer {
  (void)job.cancel();
}

auto status = job.await();
```

| Forma | Resultado |
|---|---|
| `io.async(fn, args...)` | `Future<R, I>`. Si el ejecutor no puede lanzarla, ejecuta `fn` en el momento |
| `io.concurrent(&job, fn, args...)` | `std::FULL` si no puede lanzarla. Para tareas que se esperan entre sí |
| `io.blocking(fn, args...)` | El resultado de `fn`. Para disco, DNS o un cálculo largo |
| `job.await()`, `job.cancel()` | El resultado de `fn`. `cancel` pide antes que pare |

`fn` es una función, un genérico, un método como `client.serve` o un puntero a función.
Tiene que devolver un valor. Los argumentos se comprueban como en una llamada normal y
el ejecutor los copia. Lo que apunten debe vivir hasta `await` o `cancel`. Todo futuro
termina en uno de los dos.

| Ejecutor | Dónde corre `fn` |
|---|---|
| `Direct` | En el momento. `{}` |
| `Threads<A>`, en [`std/threads.h`](../include/std/threads.h) | En un hilo por tarea, hasta `limit` |
| `Loop<A>`, en [`std/loop.h`](../include/std/loop.h) | En el hilo del llamador, con una pila por tarea. Termina con `close` |

En `Loop` las tareas ceden el paso al esperar. Un cálculo largo o una llamada que bloquea
el hilo para a las demás. Mándalos a `io.blocking`, que usa hasta cuatro hilos auxiliares.
Cada pila ocupa 256 KiB de direcciones salvo que indiques `stack_size`.

`std::stream(&io, &source)` adapta un `Pollable` que implementa `Reader`, `Writer`
o ambos. Espera con `io` en vez de devolver `WOULD_BLOCK` y manda los archivos de
disco a `io.blocking`. `std::sleep`, `std::readable` y `std::writable` esperan sin leer.
`std::Deadline<I>` envuelve un `Io` y termina sus esperas con `TIMED_OUT`.

Tras `cancel`, todas las esperas de la tarea devuelven `CANCELLED`. Las llamadas en
`io.blocking` no se interrumpen. Para probar cada punto de cancelación usa
`std::Interrupting<I>`, de `std/testing.h`. [Ejemplo](../tests/celta/std/task.c),
[pruebas](../tests/test_task.c) y [diseño](io.md).
