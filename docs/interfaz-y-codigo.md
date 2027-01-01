# Interfaz en el `.h`, código en el `.c`

**Estado: implementado.** Este documento fija las reglas y explica la traducción. El
resto del lenguaje está en [CELTA-design.md](../CELTA-design.md). Las pruebas `H-01` a
`H-05` cubren métodos, campos internos, genéricos, enlace y retornos de interfaz.

## 1. Objetivo

El `.h` es el contrato de un módulo. El objeto de un consumidor depende solo de las
cabeceras que incluye. Cambiar un cuerpo en un `.c` no obliga a recompilar a nadie más,
tampoco si el cuerpo es genérico.

```c
// ranking.h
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
}

generic<T: Score, A: std::Allocator>
impl Ranking<T> {
  std::Status add(Self* self, A* memory, T item);
  void close(Self* self, A* memory);
}
```

`ranking.c` contiene los cuerpos, sus funciones auxiliares y su estado. El consumidor
llama igual que hoy: `players.add(&heap, player)`.

## 2. Sintaxis

Producciones de la [gramática](../CELTA-design.md#gramática-inicial) que intervienen:

```ebnf
miembro     = función | prototipo ";" ;
métodos     = "impl" id "<" id { "," id } ">" "{" miembro { miembro } "}" ;
concreto    = "impl" id "{" miembro { miembro } "}" ;
conformidad = "impl" nombre "for" tipo ( ";" | "{" función { función } "}" ) ;
familia     = genérico "impl" nombre "for" nombre "<" id { "," id } ">"
              ( ";" | "{" función { función } "}" ) ;
plantilla   = genérico ( función | prototipo ";" | estructura | métodos ) ;
```

- `[[celta::internal]]` se aplica a un campo, también en una estructura genérica.
- `std::Sized` es una restricción que aporta el compilador. No tiene operaciones y no se
  puede implementar.
- `impl I for T` admite tipos básicos, como `int`, e instancias, como `std::Bytes`.
- `generic<…> impl I for F<…>` implementa la interfaz para todas las instancias de `F`
  cuyos argumentos cumplan las restricciones. Excluye cualquier otra implementación de
  `I` para una instancia de `F`. Dos archivos que no se ven entre sí pueden incumplirlo
  sin error, por eso la promesa va en la cabecera del tipo o de la interfaz.

## 3. Declaración y definición

1. Una operación con un prototipo visible antes de su cuerpo es **pública**. Tiene un
   solo cuerpo en todo el programa. En adelante se llama *cuerpo separado*.
2. Un cuerpo sin prototipo previo es **local** a la unidad, como ahora. No hay aviso.
3. El cuerpo repite la firma y las restricciones del prototipo. Una diferencia es un error
   que señala ambas declaraciones. La comparación se hace tras expandir los
   parámetros de interfaz. El prototipo puede usar `Score item` y el cuerpo
   `generic<T: Score>` con `T item`, o a la inversa.
4. `impl I for T;` promete todas las operaciones de `I`. Basta para satisfacer una
   restricción.
5. `T` puede ser opaco en `impl T { … }` y en `impl I for T;`. Los choques entre campos y
   métodos se comprueban cuando el tipo se completa.
6. Un cuerpo ausente o repetido es un error de enlace.
7. El cuerpo se comprueba al cerrar su bloque `impl`. Un método local que use debe estar
   declarado antes o en ese mismo bloque.
8. Las reglas valen igual para las [funciones del tipo](../CELTA-design.md#funciones-del-tipo),
   como `Self empty(void);`. En un tipo genérico sus argumentos tienen tamaño conocido.
9. Un genérico `static` o con argumentos variables no admite prototipo.

## 4. Tamaño conocido y tipos opacos

Un parámetro `T` tiene tamaño conocido si la declaración cumple alguna condición:

- `T` aparece por valor en la firma, incluido el retorno.
- `T` es argumento de otro genérico, como en `Vector<T>`. El receptor cuenta.
- `T` lleva la restricción `std::Sized`.

En ese caso el consumidor debe pasar un tipo completo. En los demás, `T` solo aparece
como `T*` y **acepta un tipo opaco**.

```c
std::Status write_all(std::Writer* writer, std::Bytes* pending);  // acepta una Connection opaca

generic<T>
T last(const T* items, size_t count);                   // tipo completo: T por valor

generic<T: std::Sized>
void swap(T* a, T* b);                                  // tipo completo: lo pide
```

La firma decide. El cuerpo no puede exigir más de lo que ella muestra.

## 5. Qué puede hacer un cuerpo separado

| Condición | Operaciones sobre `T` |
|---|---|
| Siempre | Guardar, pasar y comparar `T*`. Llamar a las operaciones de sus interfaces |
| Tamaño conocido | Además, declarar variables, copiar, `sizeof`, `alignof` e indexar `T*` |
| Nunca | Operadores, campos o métodos fuera de sus interfaces |

Sin restricciones, `T` es cualquier tipo: no se puede sumar, ordenar ni comparar por valor.
También son errores:

- `_Generic` sobre un tipo que dependa de `T`.
- `static_assert` y tamaños de array que dependan de `sizeof(T)` o `alignof(T)`.
- Variables `static` locales. El estado pertenece al archivo.
- Un tipo de función con `T` por valor. Se usa `const T*`.
- Un tipo `_Atomic` por valor. Copiar sus bytes no equivale a una lectura atómica.
- Iniciar un `T` con algo distinto de `{}` o de otro `T`.
- Pasar un `T` por valor a una función con argumentos variables.

En cualquier genérico, separado o no, un `enum` dentro del cuerpo es un error. Clang no
puede instanciarlo en C. Se declara en el archivo.

Un genérico local que recibe `T` desde un cuerpo separado queda sujeto a las mismas
reglas. Al llamar a otro genérico, `T` debe aportar las restricciones y el tamaño que ese
otro exige.

## 6. Campos internos

Usar un campo `[[celta::internal]]` produce el aviso `-Wcelta-internal`. El acceso sigue
siendo posible. No avisa en estos archivos:

- El `.h` que declara el campo.
- Un `.c` que define alguna función declarada en ese `.h`, sea operación, genérico o
  función ordinaria.

Otro archivo del módulo silencia el aviso con `#pragma clang diagnostic`. Definir métodos
locales nuevos sobre el tipo no concede acceso. Inicializar con `{}` y copiar la
estructura no avisan. Cambiar un campo interno sí recompila a los consumidores, porque
cambia la disposición del tipo.

## 7. Traducción

La **forma** de un tipo es `(tamaño, alineación, símbolos de sus operaciones)`. En un tipo
opaco faltan el tamaño y la alineación.

1. **Compilar el módulo.** Los cuerpos separados se comprueban una vez, con `T` abstracto.
   El objeto guarda el código ordinario, el texto preprocesado del módulo comprimido con
   zstd y las opciones de compilación.
2. **Compilar el consumidor.** Cada uso deja en el objeto una petición
   `(genérico, formas)` y una llamada al símbolo correspondiente.
3. **Enlazar.** `celta cc` indexa los cuerpos, las formas y las peticiones disponibles.
   Activa los objetos directos y sigue sus referencias externas tras optimizar. Al
   necesitar un símbolo de una estática activa el miembro que lo aporta. Una versión
   generada o recuperada de la caché puede introducir nuevas referencias. Repite
   hasta agotar las peticiones y entrega las versiones al enlazador nativo.

Reglas:

- El símbolo se calcula con el genérico y las formas, no con el nombre del tipo. Dos tipos
  privados homónimos no chocan y los tipos con la misma forma comparten código.
- El símbolo de una operación local incluye un identificador de su unidad. El de una
  operación pública depende del espacio, el tipo y el nombre. El identificador es un
  resumen de la ruta del archivo tal como se escribió y de sus macros `-D` y `-U`. Aplica
  `-ffile-prefix-map`, que es lo que hay que usar para obtener el mismo objeto desde
  carpetas distintas.
- Conviene prometer en el `.h` las implementaciones de los tipos públicos. Una
  implementación local en una cabecera tiene un símbolo por unidad, y cada unidad pide
  sus propias versiones.
- Todo valor cuyo tipo dependa de `T` cruza la llamada por dirección. El cuerpo hace la
  copia. Así la llamada no depende de los campos de `T`.
- Dentro de una versión generada, `T` es un bloque de bytes con el tamaño y la alineación
  de la forma. Se compila con `-fno-strict-aliasing`.
- Se emiten los genéricos y los cuerpos que necesitan la forma de un retorno
  de interfaz. El resto de las funciones y variables privadas del módulo se
  toman de su objeto original, con visibilidad oculta.
- Con `-O1` o más el optimizador puede integrar los cuerpos disponibles dentro de una
  versión. Entre objetos independientes hace falta LTO.
- La caché del usuario o `CELTA_CACHE_DIR` guarda una referencia por módulo, petición,
  formas de retorno, opciones y versión del compilador. Si cambia el módulo, el
  compilador extrae de nuevo el IR de la instancia con los cuerpos y constantes que
  puede integrar. Si coinciden ese IR y las opciones de la misma versión de Celta,
  reutiliza el objeto. Varios enlaces pueden usar la caché a la vez.
- El enlace usa `-O3` por defecto. Un nivel explícito en el enlace determina la
  optimización de las instancias.
- Un genérico que se pide a sí mismo ocho veces en cadena con tipos distintos es un error.

### Retornos de interfaz

Para una función con
[interfaz en el retorno](../CELTA-design.md#interfaz-en-el-retorno), el compilador
especializa al enlazar los cuerpos que necesitan la forma del resultado.

1. Al compilar la definición, comprueba los retornos y asocia a cada
   especialización de la función la forma completa del tipo que devuelve.
2. Al compilar el consumidor, comprueba el uso del resultado contra la interfaz
   de la cabecera. Si el cuerpo necesita la forma, deja una petición vinculada
   a la función que produce el valor, incluso si el consumidor carece de
   parámetros genéricos explícitos.
3. El objeto anuncia también los símbolos de los cuerpos diferidos. Así se puede
   encontrar al proveedor de una función aunque aún falte su código máquina.
   Al enlazar, `celta cc` resuelve la petición y genera el cuerpo con el tamaño,
   la alineación y los símbolos de las operaciones. El resultado cruza la
   llamada por dirección, como los demás valores que dependen de un tipo
   genérico. El compilador proporciona el destino en el propio consumidor.

Enlaza la implementación como objeto o biblioteca estática. Una biblioteca
compartida no exporta las formas de los retornos de interfaz. Si cambia
la representación privada, vuelve a enlazar el programa con `celta cc`.

Si la factoría es genérica y tiene un prototipo separado, puede devolver
un tipo fijo o uno de sus parámetros de tipo restringido por la interfaz.
En ese caso el compilador aún rechaza construir un tipo de retorno que
dependa del parámetro, por ejemplo `Box<T>`.

La prueba [H-05](../tests/celta/results.sh) cambia el tamaño y la alineación del
tipo privado y vuelve a enlazar con el mismo objeto del consumidor. Comprueba
las llamadas directas a `-O0`, las copias del resultado y el acceso a través
de genéricos. El compilador rechaza el acceso a los campos, un retorno sin la
implementación requerida y dos retornos de tipos distintos en una misma
especialización.

## 8. Propiedades

Son argumentos de diseño. Las pruebas de cada parte deben buscar contraejemplos.

1. **Independencia.** El consumidor no lee el cuerpo, luego su objeto no depende de él.
2. **Comprobación única.** Si el módulo compila, una petición válida no produce errores de
   tipos. El cuerpo usa solo lo que garantiza la firma. Hay una excepción: `T` puede ser
   `const`, como en `std::Bytes`. Si el cuerpo escribe en ese `T`, el error aparece al
   enlazar.
3. **Equivalencia.** Sustituir `T` por sus bytes conserva el resultado. El cuerpo solo
   copia `T` o llama a sus operaciones, y no puede preguntar qué tipo es.
4. **Estado único.** Ninguna versión emite otra copia del estado del módulo.
5. **Coste.** Las llamadas son directas y no hay tablas. LLVM puede integrar
   llamadas entre fuentes de un mismo grupo. Entre objetos separados hace falta LTO.

La 2 y la 3 dependen de las prohibiciones de la sección 5.

## 9. Bibliotecas

**Estáticas.** El `.a` basta. Cada objeto lleva el texto de sus genéricos, así que no hay
que distribuir fuentes y el archivo se puede mover. Ese texto contiene el código y las
rutas de compilación: quien reciba la biblioteca puede leerlos. La semántica usa las
opciones del módulo. La generación de código usa las del enlace. Los avisos de esas
fuentes se tratan como los de una cabecera de sistema.

**Dinámicas.** La biblioteca publica los genéricos de los objetos que se enlazan
directamente en ella, no los que trae de una estática. Las versiones se generan dentro del
programa que las usa:

- Un genérico que no usa nada privado funciona sin cambios.
- Uno que necesita una variable o función privada de la biblioteca es un error de enlace
  que nombra el símbolo. El autor publica una función o distribuye una biblioteca
  estática. `celta` no exporta símbolos privados por su cuenta.
- Actualizar la biblioteca no actualiza las versiones ya generadas. Cambiar un genérico o
  los campos que usa obliga a reenlazar los programas. Mezclar disposiciones distintas
  puede corromper memoria, igual que con un cuerpo en el `.h`.
- Un módulo que se carga en ejecución, como los `MODULE` de CMake en macOS, no publica
  genéricos.

**Objetos reubicables.** En macOS `celta cc -r` rechaza los objetos con genéricos
separados, porque su enlazador descarta esos datos. Usa una biblioteca estática.
`strip` sobre un `.o` o un `.a` también los borra. Sobre el programa final es seguro.

Entre binarios independientes se recomiendan funciones ordinarias y tipos opacos.

## 10. Compatibilidad y `std`

Un cuerpo en el `.h` sin prototipo previo conserva su significado. Las reglas de las
secciones 4 y 5 solo afectan a los cuerpos separados.

Los programas que usan un genérico separado se enlazan con `celta cc`. Eso incluye todo
programa que use `std`, cuyos cuerpos están en [`src/std/`](../src/std/) y se distribuyen en
`libcelta_std.a`. Un enlace con Clang a secas falla y nombra el símbolo `celta.g.…`.
Un programa que también lleva C++ se enlaza con `celta cc --driver-mode=g++`, que acepta las
mismas opciones que `clang++`.

Las operaciones de `HashMap<K, V>` exigen que `K` implemente
[`std::Key`](std.md#memoria-y-colecciones). La interfaz recibe las claves por
puntero para respetar las [restricciones de los cuerpos separados](#5-qué-puede-hacer-un-cuerpo-separado).

## 11. Coste

ThinLTO (`-flto=thin`) permite integrar entre módulos llamadas como `at` y `push`.
En Linux `celta cc` usa `lld` para el enlace con LTO. Dentro de una versión generada,
el depurador puede mostrar los bytes de `T` en lugar de sus campos.

## Alternativas descartadas

- **Especializar en el consumidor leyendo el `.c`**, como `export` en C++. El consumidor
  volvería a depender del cuerpo.
- **Reunir las peticiones antes de compilar.** Obliga a analizar cada consumidor dos veces.
- **Una tabla de funciones en ejecución.** No resuelve `T` por valor.
- **Una lista manual de instancias.** Impide usar tipos privados del consumidor.
