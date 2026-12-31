# Celta · Contratos de la biblioteca

Esta guía detalla las precondiciones y los límites de cada operación de [`std`](std.md). El programador decide qué partes adopta y puede combinarlas con punteros, arrays, libc o código propio. Las garantías se aplican mientras se cumplan las precondiciones. La biblioteca no impone un modelo de propiedad al resto del programa.

**`std::MemoryChunk`** representa una reserva individual. El programador conserva la responsabilidad de liberarla, incluso cuando una colección pide memoria en su nombre. En los ejemplos se omite `std::` fuera del código.

## 1. Contrato del allocator

[memory.h](../include/std/memory.h) declara la interfaz `Allocator` y los contextos
que la implementan.

```c
typedef struct {
  void* data;
  size_t size;
  size_t alignment;
} MemoryChunk;
```

`data` apunta al inicio de la reserva. `size` y `alignment` son los bytes y la alineación solicitados por el usuario. El desperdicio interno del allocator queda fuera de ese tamaño. Un descriptor con todos los campos a cero representa el estado vacío.

| Operación | Resultado satisfactorio | Fallo o caso especial |
|---|---|---|
| `alloc(n, a)` | Devuelve el descriptor por valor | Devuelve `{}` si la solicitud es inválida o no hay memoria |
| `resize(&chunk, n)` | Devuelve `true`, actualiza dirección y tamaño y conserva la alineación | Devuelve `false` y conserva el descriptor original y sus datos |
| `free(&chunk)` | Finaliza la reserva y deja el descriptor recibido en `{}` | Liberar un descriptor vacío es inocuo |

Un tamaño válido está entre 1 y `PTRDIFF_MAX`. Todos los contextos admiten alineaciones potencia de dos hasta `alignof(max_align_t)`. VirtualArena admite hasta 4096. Redimensionar a cero o redimensionar un descriptor vacío falla. La liberación siempre es explícita. Al redimensionar se conservan los primeros `min(old_size, new_size)` bytes. El consumidor debe inicializar el espacio adicional salvo que el contexto garantice ceros.

### Uso desde una función

```c
#include <std/memory.h>

std::Status scratch(std::Allocator* memory) {
  std::Span<int> values = {};
  std::Status status = std::alloc_span(memory, 32, &values);
  if (status != std::OK) {
    return status;
  }

  *values.at(0) = 42;
  std::free_span(memory, &values);
  return std::OK;
}
```

`alloc_span(memory, count, &out)` comprueba la multiplicación por `sizeof(T)`. Con cero
elementos devuelve `OK` y una vista vacía. Un exceso da `TOO_LARGE` y un rechazo del
contexto `NO_MEMORY`. Ambos conservan `out`. Los elementos quedan sin iniciar salvo que
el contexto garantice ceros. `free_span` necesita la vista completa que entregó
`alloc_span`: la longitud indica el tamaño de la reserva.

### Propiedad y validez

- Conservar el contexto original durante toda la vida de la reserva. El descriptor carece de una referencia al allocator. Dos arenas del mismo tipo son contextos distintos.
- Copiar el descriptor crea un alias de los mismos bytes. Solo una copia puede utilizarse para finalizar la reserva. Vaciar un descriptor deja intactas las demás copias.
- Tras un `resize` satisfactorio, reconstruir los punteros y las vistas desde el descriptor actualizado. Tras un fallo siguen siendo válidos los originales.
- Pasar a `resize` y `free` la dirección del descriptor vigente, fuera del almacenamiento gestionado. Conservar intactos sus metadatos. Un subrango, un puntero interior o un array local carecen de este contrato.
- El llamador gestiona los recursos internos de los elementos y la sincronización de contextos compartidos.

## 2. Implementar un contexto

Declara la estructura y `impl std::Allocator for T;` en la cabecera, y escribe los
cuerpos en el `.c`, como en [std/memory.h](../include/std/memory.h) y
[memory.c](../src/std/memory.c).

### Coste de las llamadas

El descriptor contiene un puntero y dos `size_t`. Copiarlo tiene un coste independiente de la longitud de la reserva. Cuando la convención de llamadas exige transportar la estructura por memoria, las copias pueden importar para operaciones pequeñas.

La selección de tipo ocurre durante la compilación. La integración de funciones y la eliminación de llamadas indirectas dependen del optimizador. Se pueden verificar inspeccionando el ensamblador del cliente en Release.

## 3. Implementaciones

| Contexto | Inicialización | Comportamiento |
|---|---|---|
| `Heap` | `{}` | Utiliza `malloc`, `realloc` y `free` de libc |
| `Arena` | `arena.init(buffer, bytes)` | Reserva secuencialmente sobre un búfer del llamador |
| `VirtualArena` | `{}` y `arena.init(reserve)` | Dirección estable, ceros y crecimiento del último bloque en macOS y Linux |
| `Tracking<A>` | `{.backing = &allocator}` | Registra reservas, metadatos, guardas y memoria retirada sobre cualquier allocator |
| `Interrupting<I>` | `interrupting.init(&io, stop_at)` | Cancela la espera indicada y todas las siguientes sobre cualquier `Io` |
| `Failing<A>` | `failing.init(&allocator, fail_at)` | Inyecta un fallo determinista en las reservas y redimensiones de cualquier allocator |

### Arena

La arena calcula la alineación a partir de la dirección real de su búfer. La última reserva puede crecer o reducirse en su lugar. Si una reserva anterior necesita crecer, la arena intenta reservar un nuevo tramo y copiar los bytes. Al fallar preserva tanto la reserva anterior como el cursor.

`free` consume el descriptor de la reserva. Los bytes se recuperan conjuntamente mediante `arena.reset()`. Este reinicio invalida de una vez todas las reservas y vistas de la arena. El propietario conserva la responsabilidad sobre el búfer de respaldo. Para almacenar objetos tipados hay que usar respaldo válido para esos objetos según las reglas de tipo efectivo de C. El test de vector utiliza almacenamiento obtenido de Heap.

### VirtualArena

En macOS y Linux el dueño inicializa `std::VirtualArena arena = {}` y comprueba
`arena.init(reserve)`. El tamaño en bytes debe ser positivo.
El mapeo privado anónimo se reserva con `PROT_NONE`. El dueño puede consultar
`base` y `reserved` (tamaño redondeado a páginas). `used`, `committed` y
`high_water` empiezan en cero. Conserva el descriptor intacto y con un único
dueño. Solo accede a los bytes solicitados de las reservas vivas.

El [panel de prueba](../tests/consumer/region.c) usa el mismo `render` con Heap,
Arena y VirtualArena.

- `alloc` devuelve bytes a cero y admite alineaciones potencia de dos de 1 a 4096.
  El inicio respeta al menos 8 bytes de alineación. El cursor incluye los
  huecos y el tamaño redondeado a múltiplos de ocho. El chunk conserva el
  tamaño y la alineación solicitados.
- `committed` mide los bytes habilitados con `mprotect`. El tramo de crecimiento
  (`commit_step`) es de 64 KiB redondeados a páginas, limitado al espacio reservado.
  Habilitar páginas no garantiza su residencia en memoria física.
- `resize` solo admite el bloque cuyo final físico coincide con `used`. Conserva
  la dirección y el prefijo. Al crecer pone a cero la parte añadida, incluso
  dentro del relleno anterior. Al encoger conserva `high_water`, el máximo uso
  alcanzado. Un fallo conserva los datos, el descriptor y el cursor.
- `free` vacía el descriptor recibido y deja el cursor en su sitio. Un vector
  que necesite crecer después de otra reserva puede recibir `NO_MEMORY`
  aunque aún quede espacio. [`std::MovingArena`](std.md#memoria-y-colecciones)
  presta la arena y traslada ese bloque. El vector conserva su límite de alineación fundamental.

El dueño guarda `auto mark = arena.mark()` después de reservar
el resultado. Al salir, incluso por error, comprueba `arena.rewind(mark)`.
Una marca ajena o por encima del cursor da `INVALID_ARGUMENT` sin cambios.
Usa marcas intactas una vez, en orden inverso. No redimensiones reservas previas
dentro del ámbito. Recuperarlo invalida sus reservas, vistas y marcas interiores.
`arena.reset()` las invalida todas. Ambas operaciones conservan
las páginas y el máximo para limpiar al reutilizar. Una marca caducada puede
coincidir con una posición válida después de reutilizar la región.

Con ASan, recuperar un ámbito, reiniciar y reducir un bloque envenenan los
bytes retirados hasta volver a entregarlos. El cierre limpia la sombra del
máximo utilizado. ASan no distingue un alias antiguo tras reutilizar la dirección.

`memory_erase(data, bytes)` sobrescribe con ceros mediante accesos volátiles.
`arena.erase()` borra hasta el cursor, incluidos los huecos,
y reinicia. Borra los datos sensibles antes de recuperar su ámbito. Los tramos
ya recuperados y las copias externas quedan fuera.

Para alojar el descriptor en la propia región, termina los préstamos de la
interfaz y las marcas, asigna el descriptor al nuevo dueño y deja el origen
en `{}`. Las reservas siguen vivas. Solo recupera temporales posteriores al
objeto. Antes de `reset`, `erase` o `close` traslada el descriptor fuera del
mapeo, como en [self_hosted](../tests/test_virtual_arena.c).

Tras terminar los préstamos de una apertura satisfactoria, llama una vez a `arena.close()`.
Un cierre correcto devuelve `OK` y deja el descriptor vacío y reutilizable.
Ambas funciones conservan el descriptor al fallar.

| Estado | Causa |
|---|---|
| `INVALID_ARGUMENT` | Descriptor nulo, tamaño cero, apertura sobre una región viva o cierre sin región |
| `TOO_LARGE` | La reserva redondeada excedería `PTRDIFF_MAX` |
| `NO_MEMORY` | El sistema rechazó el mapeo |
| `MEMORY_ERROR` | Tamaño de página inválido o fallo al desmontar el mapeo |

## 4. Vistas

`Span<T>` presta elementos contiguos y mide su longitud en elementos. `MemoryChunk`
describe una reserva en bytes. El llamador garantiza que la longitud de una vista
describe elementos vivos.

Un [literal de bytes](../CELTA-design.md#literales-de-bytes) presta almacenamiento
estático. Puedes devolver `b"A\0B"` por valor, guardarlo o recortar la vista.
Sus tres bytes siguen vivos al salir de la función. El descriptor local que
guardas en una variable conserva la duración de esa variable.

- `at(i)` devuelve un puntero al elemento, o `nullptr` si se excede el rango o `PTRDIFF_MAX`.
- `view()` presta los mismos elementos sin permiso de escritura, como `Span<const T>`.
  `Vector<T>` ofrece también `view()`. Así un `Buffer` se pasa donde se pide `Bytes`.
- `slice(start, count, &out)` toma posiciones y cantidades en elementos. `out` puede ser
  la propia vista. Con `OK` presta `count` elementos desde `start`. El vacío final conserva
  la dirección de fin y cortar `{}` en `(0, 0)` conserva la base nula.
- Si `start > len`, `count > len - start` o el desplazamiento en bytes excede `PTRDIFF_MAX`,
  `slice` devuelve `OUT_OF_RANGE` antes de mover el puntero o modificar la salida.

El ejemplo [bytes.c](../examples/bytes.c) conserva la posición en el consumidor.

## 5. Diagnóstico de memoria

Con `CELTA_BUILD_TESTING=ON`, enlaza `CELTA::testing` en la prueba e incluye `<std/testing.h>`.
Pasa el contexto de prueba al mismo consumidor. Los contextos de producción carecen de listas de seguimiento y contadores de prueba.

Tracking valida las direcciones, el tamaño, la alineación y las guardas. Retiene las direcciones retiradas hasta `reset` y sobrescribe sus datos con un patrón conocido. La cuarentena permite detectar dobles liberaciones mediante copias y algunas escrituras posteriores a la liberación. El coste de memoria crece con las reservas del test. Comprueba `check()` antes de `reset`, que también recupera las fugas.

Al instrumentar la biblioteca y el consumidor con ASan, Tracking marca como inaccesible
el almacenamiento retirado por `free` o por un `resize` que lo reubica. Sin ASan las lecturas
de memoria retirada y las escrituras que restauren el mismo patrón pueden pasar inadvertidas.

Failing acepta un índice de base cero y falla solo esa petición de `alloc` o `resize`. Con `SIZE_MAX` se puede contar cuántas peticiones realiza la operación normal y después probar cada punto de fallo. Las liberaciones siguen disponibles.

[Las pruebas de seguimiento](../tests/test_testing.c) ejercitan los contextos.
[El vector](../tests/test_vector.c) usa esos mismos contextos para probar cada fallo de crecimiento.

## 6. Entrada y salida

[io.h](../include/std/io.h) declara `IOResult`, con `count` en bytes y `status`.
`reader.read(dst)` recibe un `Buffer` y llena un prefijo. `writer.write(src)` acepta
un prefijo de `Bytes`.
La vista se presta durante la operación. El contexto que difiere un envío copia
los bytes aceptados antes de retornar.

| Estado | Cantidad y significado |
|---|---|
| `OK` | Entre 1 y `len` para una solicitud no vacía. Con `len == 0` devuelve cero sin tocar el contexto. |
| `EOF_REACHED` | Cero. Fin de la entrada. Una lectura corta por sí sola puede tener continuación. |
| `WOULD_BLOCK` | Cero. Esperar disponibilidad antes de reintentar. |
| `FULL` | Cero. El destino acotado rechaza la pieza completa. |
| `IO_ERROR` | Cero. El contexto conserva el diagnóstico de origen. |

Si hay progreso y se detecta otra condición, devuelve primero `OK` con la cantidad. Conserva la condición para la siguiente petición no vacía. El consumidor comprueba ambos campos y reanuda por el sufijo pendiente. El contexto administra posición, almacenamiento, espera y errores. El dueño decide cuándo drenar y cerrar.

Para completar una transferencia usa `std::read_all(reader, &pending)` con un `Buffer` o `std::write_all(writer, &pending)` con `Bytes`. Cada progreso recorta la vista en el sitio. `OK` indica que está vacía, sin sondeo extra ni llamada para longitud cero. Ante otro estado, queda el sufijo pendiente. Un resultado incoherente da `IO_ERROR` sin contar ese intento. El dueño mantiene la vista estable fuera de los bytes transferidos y conserva su respaldo entre intentos. Tras `WOULD_BLOCK` espera disponibilidad y pasa el mismo sufijo. Aceptación y drenaje son operaciones distintas.

### Ejecución de tareas

[task.h](../include/std/task.h) declara `Io` y `Future`. La [guía de `std`](std.md#tareas)
explica su uso. Quien escribe un ejecutor implementa cinco operaciones:

| Operación | Contrato |
|---|---|
| `start` | Copia `args` y arranca la tarea. `nullptr` significa que no puede y que no ha ejecutado nada |
| `finish` | Espera a que termine, copia el resultado y libera la tarea |
| `stop` | Pide parar. Desde entonces las esperas de la tarea devuelven `CANCELLED` |
| `wait` | `OK` si está listo o si llegó la hora sin descriptor. `TIMED_OUT` si llegó la hora con descriptor. `CANCELLED` si pidieron parar. `IO_ERROR` si el sistema no puede vigilar tantos descriptores |
| `offload` | Ejecuta una llamada que puede bloquear y vuelve cuando termina |

El futuro guarda la dirección del ejecutor. Mantén el ejecutor inmóvil hasta recoger sus
tareas. `Threads` admite llamadas desde varios hilos si su allocator también las admite.
`Loop` y sus tareas pertenecen a un solo hilo.

## 7. Migración

### De CDELTA a Celta

El proyecto se llamaba CDELTA, escrito CΔ. Solo cambian los nombres, sin alias. Usa un
prefijo nuevo y recompila todos los objetos y bibliotecas.

| Antes | Ahora |
|---|---|
| `cdel`, `cdel-compiler` | `celta`, `celta-compiler` |
| `-fcdelta`, `__CDELTA__` | `-fcelta`, `__CELTA__` |
| `[[cdelta::internal]]`, `-Wcdelta-internal` | `[[celta::internal]]`, `-Wcelta-internal` |
| `libcdelta_std.a`, `libcdelta_testing.a` | `libcelta_std.a`, `libcelta_testing.a` |
| `find_package(CDELTA)`, `CDELTA::std`, `CDELTA::testing` | `find_package(CELTA)`, `CELTA::std`, `CELTA::testing` |
| Variables y opciones `CDELTA_*` | `CELTA_*` |
| Neovim: `require("cdelta")`, opción `cdel`, tipo `cdelta`, `:CdeltaFormat` | `require("celta")`, opción `celta`, tipo `celta`, `:CeltaFormat` |

### De las cabeceras de C a `std`

`std` está escrita en Celta y solo se usa desde Celta. Han desaparecido las cabeceras
`<cdelta/...>` y los nombres `cdelta_*` y `CDELTA_*`, sin alias. Compila los clientes con
`celta cc -fcelta` y usa un prefijo nuevo con cabeceras y archivos de la misma revisión.

| Antes | Ahora |
|---|---|
| `#include <cdelta/x.h>` | `#include <std/x.h>`. Las cabeceras de `std` ya no incluyen `<string.h>`. |
| `CDELTA_OK` y los demás estados | `std::OK`, `std::NO_MEMORY`… Cambian dos: `CDELTA_EOF` es `std::EOF_REACHED` y `CDELTA_OVERFLOW` es `std::TOO_LARGE`, porque `EOF` y `OVERFLOW` son macros de libc. |
| `cdelta_Heap_alloc(&heap, n, a)` | `heap.alloc(n, a)`, y lo mismo con los demás contextos |
| `cdelta_ArenaContext` | `std::Arena` |
| `cdelta_Heap_init()` | `{}` |
| `cdelta_TrackingAllocator`, `cdelta_FailingAllocator` | `std::Tracking<std::Heap> t = {.backing = &heap}` y `std::Failing<…>` |
| `cdelta_Span(T)`, `cdelta_Span_from_array(a)` | `std::Span<T>` y `{a, n}` |
| `cdelta_hash_mix`, `cdelta_hash_bytes` | `std::hash_mix` y `std::hash_bytes` de `<std/hash.h>` |
| `cdelta_Queue_init(&q, bytes, stride, n)` | `q.init(slots)` en `std::Queue<T>` |
| `cdelta_socket_peer(fd, &uid)` | `descriptor.peer(&uid)` |
| `cdelta_async(&io, fn, a)`, `job.task.submitted` | `io.async(fn, a)`, que no falla. `io.concurrent(&job, fn, a)` devuelve `FULL` |
| `cdelta_Future(fn)`, `cdelta_bind`, `std::submit` | `std::Future<R, I>`, que se puede guardar y mover |
| `io.await(&job.task)`, `job.result` | `job.await()` |
| `io.cancel(&job.task)` y después `await` | `job.cancel()`, que también recoge |
| Un ejecutor propio con `async`, `await` y `cancel` | `std::Direct`, `std::Threads<A>`, `std::Loop<A>` o las cinco operaciones de `Io` |
| `CDELTA_CLOEXEC`, `CDELTA_READ`… | `std::CLOEXEC`, `std::READ`… |

El código en C, C++ u Objective-C no puede incluir estas cabeceras. Dale una interfaz
propia del proyecto: funciones C ordinarias con punteros a tipos incompletos, definidas
en un archivo Celta.

## 9. Datos prestados

En `<std/text.h>`, `text_equal` y `text_find` comparan bytes, incluidos
ceros. La búsqueda conserva el índice al fallar y encuentra el vacío en cero.
`text_split(text, delimiter, &cursor, &field)` empieza en cero, presta cada
campo y termina con `SIZE_MAX`. Un delimitador vacío entrega todo una vez.
El [Writer de ejemplo](../examples/output.h) acepta piezas completas y conserva
el primer fallo hasta reinicializarlo. Una petición vacía siempre tiene éxito.

`<std/utf8.h>` acepta bytes sin validar. `utf8_next` consume un escalar
solo al tener éxito. Un fallo con bytes pendientes indica entrada inválida.
`utf8_prefix` valida todo el texto igual que `utf8_valid`. Devuelve
`FULL` con el prefijo que cabe o `INVALID_ARGUMENT` sin tocar la
salida si alguna secuencia es inválida. El corte respeta escalares UTF-8.

En `<std/binary.h>`, `take_bytes` presta un campo y `read_le` obtiene un
entero de 1, 2, 4 u 8 bytes little-endian. Ambos conservan cursor y salida si
fallan. Si el campo llega por partes, completa el rango con `std::read_all` antes de analizarlo.

`parse_int` acepta decimal con menos opcional y
límites inclusivos. `parse_uint` usa bases de 2 a 16 y límite inclusivo.
Exigen al menos un dígito y consumen todo el texto. El fallo conserva la salida.

El cliente valida
y prepara la representación una vez, conserva los bytes y pasa la vista a
`std::write_all`. Reanuda con el sufijo sin repetir el formato. El [ejemplo](../examples/io.c)
muestra la espera tras el primer dígito. Los [auxiliares de ejemplo](../examples/output.h)
son privados. Para publicar varias piezas juntas, prepara el mensaje completo
y elige un contexto que pueda aceptarlo o rechazarlo entero.

El [mapa](std.md#memoria-y-colecciones) toma prestadas las claves de texto.
Conserva vivos e inmutables sus bytes hasta sustituir, borrar o vaciar.

## 10. Recursos locales

`System`, en `<std/io.h>`, implementa `Clock` y `Random`. Empieza con
`std::System system = {}`. `monotonic_ns` mide intervalos y `wall_ms` tiempo civil desde
la época Unix. Comprobar el estado antes de leer la salida. `fill` solo
devuelve `OK` tras completar el búfer. Descarta el destino entero
tras un error. En `IO_ERROR` consulta `system.error` antes de reutilizarlo.

En `<std/descriptor.h>`, `std::Descriptor d = {.fd = fd}` presta un descriptor.
`d.prepare()` añade cierre en exec y después no bloqueo sin retirar
otros bits. Si falla el segundo paso se conserva el primero. El dueño cierra.
En error o espera consulta `d.step` y `d.error`. El llamador decide si reintenta
EINTR. `d.write` usa la llamada `write` en descriptores ordinarios, por lo que el dueño debe prever SIGPIPE
antes de escribir en un pipe con el lector cerrado.

En `<std/queue.h>`, `q.init(slots)` recibe un anillo prestado y exige capacidad
potencia de dos de 1 a 2³¹. Alinea el descriptor a 64 bytes. Un productor
hace `push` y un consumidor `pop`, sin solapar los argumentos con el anillo.
El resultado falso indica lleno o vacío respectivamente, sin copiar nada.
Los contadores de 32 bits vuelven a cero conservando la distancia modular.
Los punteros dentro de las copias siguen siendo préstamos.

`wakeup.init()` abre un pipe no bloqueante. Estas operaciones devuelven
cero o un código de error del sistema. El productor llama a `notify` después
de publicar. Un pipe lleno ya tiene aviso. Si `pop` falla, haz `drain`,
repite `pop` y solo si aún está vacía espera lectura en `reader` con el
plazo del cliente. El dueño detiene a ambos participantes antes de `close`,
que consume los dos extremos incluso si devuelve error.

Abre y valida los archivos en la aplicación.
Presta el fd como `Descriptor` para leer o escribir desde su posición
actual. El dueño conserva los límites, los permisos, la sincronización y la
publicación. Si publicas mediante un cambio de nombre, distingue los fallos
anteriores al cambio de los que ocurren con el archivo ya publicado.

Para un socket de flujo inicializa `std::Descriptor d = {.fd = fd, .socket = true}`
y llama a `d.prepare()`. `d.write` usa `send` con `MSG_NOSIGNAL`
por llamada en Linux y macOS. El manejo global de señales pertenece al
cliente. `d.peer(&uid)` consulta las credenciales de un
par Unix conectado. Valida el uid antes de enviar el saludo.

La aplicación abre los pipes o la PTY, organiza
los duplicados, cierra las copias del hijo y recoge su estado. Presta los
extremos del padre como `Descriptor`. El pipe de `Wakeup` solo
notifica al consumidor de la cola.

En `<std/shared_memory.h>`, el cliente elige un nombre POSIX terminado en cero
y valida su formato antes de copiarlo. `init` requiere dueño
vacío y crea el objeto en exclusiva. Solo usa `bytes` mientras el dueño
controle su tamaño. `close` desmonta y retira el nombre salvo transferencia
por `take_name`. El receptor del nombre asume `shm_unlink`. Evita reutilizar
nombres mientras exista esa obligación. En fallo de cierre quedan los
recursos pendientes en el descriptor. `shared_open` exige que el propietario coincida con el uid efectivo y entrega un fd
de lectura que cierra el llamador. Para objetos que pueden encoger usa
`shared_read`. Descarta el destino si falla y sincroniza los cambios
si necesitas una instantánea coherente. Cero indica éxito.

Registra `wake.reader` en el bucle de la
aplicación. El dueño gestiona los plazos, los intereses y la vida de cada
descriptor. Si `notify` falla después de `push`, el elemento ya está en la
cola. Recupera el aviso o gestiona el fallo sin repetir la inserción.
