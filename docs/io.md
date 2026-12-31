# Diseño de `Io`

`Reader` y `Writer` mueven datos. `Io` lanza trabajo y espera. Una función como
`copy(std::Reader* in, std::Writer* out)` puede trabajar con un lector en memoria,
un archivo o un socket. Quien la llama elige el ejecutor.

La [guía de tareas](std.md#tareas) muestra cómo lanzar y recoger una llamada.
El [contrato del ejecutor](contratos.md#ejecución-de-tareas) define las cinco
operaciones de `Io` en `<std/task.h>`.

## Qué guarda una llamada

En `io.async(copy, &from, &to)` el compilador comprueba los argumentos como en
`copy(&from, &to)`. Tras las conversiones, construye un `std::Call` con los bytes
de los argumentos, la función que los interpreta, el tamaño del resultado y la
alineación necesaria. El ejecutor que acepta la tarea copia esos bytes. Copiar
un puntero conserva el préstamo. El compilador no comprueba que su destino
siga vivo hasta `await` o `cancel`.

El futuro guarda la dirección del ejecutor para que solo él recoja su tarea.
Repetir `await` devuelve el mismo resultado. Después de `await`, `cancel` devuelve
ese resultado sin volver a detener la tarea. Por eso se puede usar en un `defer`
que cubra las salidas anticipadas.

## Espera y cancelación

`Stream` consulta `Pollable.handle`. Con un socket o un pipe preparado para E/S
no bloqueante, intenta la operación y espera si recibe `WOULD_BLOCK`. Un archivo
de disco puede bloquear el hilo aunque el sistema indique que está listo.
Por eso su descriptor preparado devuelve `-1` y la operación pasa por `offload`.

Al pedir la cancelación, las esperas de la tarea devuelven `CANCELLED`, incluso
durante la limpieza. Una llamada en `offload` sigue hasta el final. `cancel`
espera a que termine la tarea.

## Por dentro de `Loop`

- Las tareas se ejecutan en el hilo del llamador. Cada una tiene una pila propia con
  una página de guarda. Las pilas se reutilizan hasta `close`.
- El cambio de tarea guarda los registros que una llamada debe conservar. Está escrito para
  AArch64 y x86-64. En otra arquitectura, `std` se compila sin `Loop`.
- `poll` recorre todas las tareas en espera en cada vuelta.
- El bucle pregunta al sistema cada 64 cambios de tarea aunque haya otras listas, para que
  las que esperan un descriptor no se queden sin turno.
