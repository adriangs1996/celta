# Celta

**Borrador del lenguaje y de su biblioteca estándar.** Celta extiende C23 con cinco
conceptos. El frontend de Clang resuelve tipos y nombres en compilación. El
programador conserva las reglas de C para almacenamiento, punteros, evaluación,
vida de los objetos y liberación explícita.

| Nombre | Responsabilidad |
|---|---|
| Celta | Lenguaje y proyecto |
| [`celta`](tools/celta/main.cpp) | Comando público para comprobar, compilar, emitir IR, enlazar, formatear y servir al editor |
| [`std`](include/std/) | Biblioteca estándar, escrita con las mismas construcciones disponibles para una aplicación |
| [Contratos](docs/contratos.md) | Precondiciones y límites de cada operación. El paquete CMake exporta `CELTA::std` y opcionalmente `CELTA::testing` |

## Un programa

En el [ejemplo ejecutable](examples/panel.c), el panel define su contexto y el
consumidor declara qué operación necesita. El encabezado [std/io.h](include/std/io.h)
aporta el contrato. La siguiente es la función completa del consumidor.

```c
#include <std/io.h>

namespace panel {
  std::IOResult send(std::Writer* writer, std::Bytes message) {
    return writer.write(message);
  }
}
```

Al compilar `panel::send(&out, pending)`, Celta deduce el tipo de `out`.
Busca su `impl std::Writer`, comprueba el contrato y especializa el cuerpo. La
operación recibe el puntero original como primer argumento. Si se aceptó un
solo byte, el cliente conserva el resto. El contexto conserva su propio estado.

## Los cinco conceptos

### 1. Genéricos

`generic<T>` introduce un parámetro de tipo en una función, un `typedef struct`
o un bloque de métodos. La estructura se instancia con tipos explícitos y la
función deduce los suyos de los argumentos. Los parámetros se sustituyen
también dentro del cuerpo. El cuerpo puede estar visible en la unidad o
[en otro archivo](#interfaz-y-código), con un prototipo en la cabecera.
Al deducir por valor se eliminan los calificadores exteriores y un array
se convierte en puntero. Los calificadores del tipo apuntado se conservan.
El retorno por sí solo no permite deducir un parámetro. Una llamada recursiva
a la misma especialización reutiliza la declaración que ya se está definiendo.

```c
generic<T>
T identity(T value) {
  return value;
}

generic<K, V>
typedef struct {
  K key;
  V value;
} Entry;

typedef Entry<int, double> Item;
```

Las listas de parámetros y argumentos de tipo se delimitan con `<` y `>`.
El cierre `>>` termina dos listas anidadas en contexto de tipo. En una
expresión sigue siendo el desplazamiento a la derecha. Las llamadas como
`identity(42)` conservan la deducción. En las macros de C, una coma entre
ángulos separa argumentos del preprocesador. Usa un `typedef` para pasar
un tipo con varios argumentos a una macro.

Cada especialización se identifica por la declaración y los tipos canónicos.
Un `typedef` preserva la identidad. `std::Span<int>` y `std::Span<const int>`
son tipos distintos. Dos estructuras con los mismos campos conservan la identidad
de sus respectivas declaraciones. Son errores la aridad incorrecta, la deducción
incompatible y una operación inválida en el cuerpo especializado.

### 2. Métodos con receptor implícito

```c
generic<K, V>
impl Entry<K, V> {
  const V* get(const Self* self) {
    return &self.value;
  }
}
```

En Celta, si `p` apunta a una estructura o unión, `p.value` equivale a `p->value`.
Cada punto sigue como máximo un puntero. Si `pp` es un `Entry<int, int>**`,
se escribe `(*pp).value`. Se mantienen las conversiones de C para `->` y sus
precondiciones, sin comprobación implícita de `nullptr`. Por ejemplo, si `a` es
un array de estructuras, `a.value` accede a `a[0].value`.

Un `impl` admite también prototipos, cuyo cuerpo está en otro `impl`. `Self`
designa el tipo de la instancia. El primer parámetro de un método declara
explícitamente el receptor. Para un objeto direccionable `v`, `v.get()` pasa `&v`. Para llamar
al método del objeto apuntado, tanto `p.get()` como `p->get()` pasan `p`.
Para un `p` de tipo `T*`, `p.get()` busca primero el miembro en `T`. Si no
existe, busca una operación implementada por `T*` y pasa `&p`. Cuando ambos
tipos implementan `get`, `(&p).get()` selecciona la operación de `T*`.

Un valor temporal, como el que devuelve
`v.span()`, admite métodos con `const Self*`: `v.span().view()`. El temporal vive
hasta el final del bloque, igual que un literal compuesto de C. Con `Self*` es un
error, porque el cambio se perdería. El receptor se evalúa una vez. Rigen las
reglas de C para los calificadores y el orden relativo de los argumentos.
La estructura conserva únicamente sus campos, con su `alignas`, que puede depender de `T`. Un campo real de C tiene
precedencia, incluso cuando contiene un puntero a función. Si no se encuentra
el miembro, la llamada es un error de compilación.

Un tipo concreto también puede declarar métodos con `impl Arena { … }`
en su espacio de nombres. Un método de una familia genérica puede deducir
otros tipos a partir de sus argumentos. Por ejemplo, en
`generic<T> impl Vector<T>` el receptor fija `T` y la llamada
`v.push(&heap, value)` deduce el tipo de `Allocator* memory` a partir de `&heap`.
El mismo vector puede usarse con distintos tipos de allocator, manteniendo el contexto original de cada reserva viva.
Los métodos y las funciones C como `remove` tienen nombres independientes.

#### Funciones del tipo

Una operación de `impl T` cuyo primer parámetro no es `Self*` ni `const Self*`
pertenece al tipo. Se nombra con `::` y no recibe ningún objeto:

```c
namespace accounts {
  typedef struct {
    const char* name;
    int age;
  } User;

  impl User {
    Self aged(const char* name, int age) {     // del tipo
      return (Self){name, age};
    }

    bool adult(const Self* self) {             // del valor
      return self->age >= 18;
    }
  }
}

auto user = accounts::User::aged("test", 20);
user.adult();
```

- En un tipo genérico los argumentos se escriben: `Pair<int>::of(1, 2)`. Los de una
  interfaz, como `Allocator* memory`, se deducen de la llamada.
- Dentro del `impl` se escribe `Self::aged(…)`. El nombre del tipo también vale si
  la operación tiene antes un prototipo visible.
- `accounts::User::aged` es una función normal de C. Puede guardarse en un puntero
  o pasarse a `io.async`, salvo que le falten tipos por deducir.
- Un nombre designa una sola operación, del tipo o del valor. `user.aged(…)` y
  `User::adult()` son errores.
- Un primer parámetro `User*` en `impl User` es un error que pide `Self*`.
- Las interfaces solo declaran operaciones con receptor. `T::f()` es un error si
  `T` es un parámetro genérico.
- Una variable no oculta el tipo escrito delante de `::`, como en C++.

#### Argumentos entre llaves

En cualquier llamada, un argumento entre llaves inicializa su parámetro con las reglas de
una declaración de C. Los campos que faltan quedan a cero:

```c
auto job = io.async(report, {.name = "daily", .copies = 2});
draw({.width = 80}, {});
```

- Vale para funciones, punteros a función, métodos, genéricos y llamadas diferidas.
- Las llaves no tienen tipo propio. No sirven para deducir un parámetro genérico ni como
  argumento variable. En `same({1})` escribe `same((User){1})`.
- Si el parámetro es un puntero, pasa la dirección de un literal: `read(&(User){…})`.
- Una coma dentro de las llaves separa argumentos de una macro si no hay otros
  paréntesis alrededor.

### 3. Interfaces e implementaciones

`interface` declara operaciones con prototipos fijos y receptor `Self *` o
`const Self *`. `impl I for T { … }` aporta los cuerpos. `impl I for T;` promete que
otro archivo los aporta. `T` puede ser una estructura, un tipo opaco, un tipo básico
como `int` o una instancia como `std::Bytes`. La conformidad es nominal. Requiere una implementación explícita
y única, con las firmas canónicas de todas las operaciones. Un alias del tipo
comparte esa implementación. Una firma distinta, una operación ausente,
duplicada o ambigua y una colisión con un campo del contexto son errores.

```c
interface Size {
  size_t size(const Self* self);
}

typedef struct {
  size_t used;
} Counter;

impl Size for Counter {
  size_t size(const Self* self) {
    return self->used;
  }
}
```

Una implementación genérica vale para todas las instancias de un tipo:

```c
generic<A: std::Allocator>
impl std::Allocator for Counting<A> { … }
```

`Counting<Heap>` y `Counting<Counting<Heap>>` cumplen `std::Allocator` porque su
argumento lo cumple. La implementación repite los parámetros del tipo en orden y puede
exigirles más interfaces que el propio tipo. Una instancia que no las cumple sigue
siendo válida, pero carece de la interfaz. El cuerpo se comprueba una vez, sin conocer
el argumento. `generic<…> impl I for F<…>;` promete el cuerpo en otro archivo.

Cada pareja de tipo e interfaz tiene una sola implementación. Declarar una para
`Box<T>` y otra para `Box<int>` es un error, en cualquier orden. El compilador solo ve
la unidad que compila, así que la promesa va en la cabecera del tipo o en la de la interfaz.

Un efecto es una interfaz cuyo contexto aporta un recurso o comportamiento.
El dueño mantiene vivo el contexto. Una interfaz por sí sola carece de
almacenamiento y no introduce una tabla de funciones en el objeto.

### 4. Restricciones de interfaz

`generic<W: std::Writer>` exige que el tipo deducido implemente esa interfaz.
`generic<C: std::Reader & std::Writer>` exige ambas en la **misma** instancia.
`generic<R: std::Reader, W: std::Writer>` permite tipos independientes.
Las restricciones se comprueban en funciones, estructuras y métodos, incluso
cuando el cuerpo omite una operación. Sobre un parámetro restringido solo se
pueden invocar los miembros declarados por sus interfaces. Los campos privados
del contexto quedan fuera de ese contrato. `std::Sized` es una restricción sin
operaciones que aporta el compilador y exige un tipo completo.

Una interfaz como tipo directo de un parámetro de función o método introduce
un parámetro de tipo anónimo por aparición. Se añaden después de los parámetros
explícitos, de izquierda a derecha, y pertenecen solo a esa firma. Las dos
declaraciones siguientes describen la misma función.

```c
int sum(Score a, const Score* b);

generic<L: Score, R: Score>
int sum(L a, const R* b);
```

El primer argumento se copia según las reglas de C y exige un tipo completo.
El segundo puede apuntar a un tipo opaco. `const` conserva su significado en
ambos casos. Para exigir el mismo tipo en ambos argumentos, escribe
`generic<T: Score> int sum(T a, const T* b);`. Conserva también el nombre si
el retorno debe tener el mismo tipo que un argumento, si lo usas en el cuerpo
o si tiene varias restricciones. La forma breve no declara un tipo para
campos, variables ni argumentos de tipo.
Las operaciones de una `interface` siguen teniendo firmas fijas.

#### Interfaz en el retorno

En un parámetro, el llamador elige el tipo concreto. En un retorno por valor,
lo elige la función.

```c
// cli_parser.h
IParser create(Words words, ParserConfig config);

// Consumidor
auto parser = create(words, config);
bool ok = parser.parse();
```

La definición repite la firma de la cabecera. Todos los `return` de una misma
especialización deben producir el mismo tipo concreto, completo y con una
implementación de `IParser`. Dos tipos distintos son un error aunque ambos
implementen la interfaz. Cada llamada a la misma especialización conserva
el tipo del resultado. Dos funciones o especializaciones distintas producen
tipos distintos, aunque devuelvan la misma interfaz y ocupen los mismos bytes.

El consumidor recibe el valor y solo puede usar las operaciones de la interfaz
para acceder a su estado. La variable local contiene el objeto. Una copia
conserva los punteros prestados y sus reglas de vida de C. El resultado
se usa dentro de una función. A nivel de archivo no se puede deducir su
tipo con `typeof` ni obtener su tamaño con `sizeof`.
La [especialización del consumidor al
enlazar](docs/interfaz-y-codigo.md#retornos-de-interfaz) permite llamadas
directas sin reservas externas ni despacho en ejecución.

### 5. Espacios de nombres

`namespace panel { … }` agrupa declaraciones en el ámbito de fichero.
`panel::Output` y `panel::send` resuelven un tipo y una función. Los nombres de
dos espacios pueden coincidir. Fuera del bloque se usa el nombre cualificado.
Los ficheros siguen compartiendo declaraciones mediante `#include`.

El frontend distingue los símbolos de funciones ordinarias al enlazar
[dos unidades](tests/celta/ns_client.c). Las especializaciones de un cuerpo local son
internas a la unidad. La calificación no añade trabajo en ejecución. Al reabrir un espacio se recuperan sus tipos, funciones
y constantes de enumeración en orden de declaración. Fuera del bloque una
constante se nombra `panel::RED`, también en `case` y tamaños de array. Las etiquetas
se nombran `struct panel::Frame`, `union panel::Word` y `enum panel::Color`, y se
definen dentro de un bloque de su espacio. Se permiten prototipos compatibles y una definición.
Los nombres exteriores siguen visibles hasta que una declaración del espacio
los oculta. Los tipos y las funciones del espacio pueden compartir nombre con
declaraciones globales, independientemente del orden de inclusión de las cabeceras.
Las variables siguen las reglas de C para el ámbito de fichero: `extern`, `static`,
`constexpr`, `thread_local` y definiciones tentativas. Las funciones ordinarias y las
variables reciben la etiqueta `celta.ns.<longitud>_<espacio>_<nombre>` con la
longitud en bytes. Un espacio
anidado repite `<longitud>_<espacio>_` por cada nivel.
El punto separa el símbolo de los identificadores C. Se mantiene la
visibilidad de `static`. Las etiquetas locales de especialización pueden
cambiar con el orden de instanciación y quedan fuera de la ABI pública.
Las interfaces entre binarios independientes deben usar declaraciones C
ordinarias con una ABI acordada.

Los espacios se anidan con cualquier profundidad. `namespace net::http { … }`
equivale a abrir `net` y dentro `http`:

```c
namespace net {
  int limit(void);

  namespace http {
    int limit(void);  // oculta la de net
  }
}

int total(void) {
  return net::limit() + net::http::limit();
}
```

- Dentro de un espacio se ven sin calificar los nombres de los que lo contienen.
- Un nombre calificado se busca desde el espacio actual hacia fuera. Decide el
  espacio más cercano que se llame como el primer componente, igual que en C++.
  Si `c::a` existe, dentro de `c` el nombre `a::f` solo busca en `c::a`.
- Un `typedef` y un espacio no pueden llamarse igual dentro del mismo espacio, porque
  `User::f` sería ambiguo. `a::User` y `b::User` son independientes. Si el tipo está en
  un espacio más cercano, oculta al espacio exterior. Las etiquetas quedan fuera de la
  regla, ya que se nombran con `struct`, `union` o `enum`.

## Interfaz y código

El `.h` declara y el `.c` define, también con genéricos. Un consumidor solo depende de
las cabeceras que incluye.

```c
// lista.h
generic<T>
typedef struct {
  T* items;
  size_t len;
  [[celta::internal]] size_t capacity;
} List;

generic<T>
impl List<T> {
  T last(const Self* self);
}

impl std::Writer for Connection;  // Connection puede ser opaco
```

- Una operación con un prototipo visible antes de su cuerpo es pública y tiene un solo
  cuerpo en el programa. Sin prototipo es local a la unidad.
- Un cuerpo genérico separado se comprueba una vez, con `T` abstracto. Solo puede usar lo
  que muestra su firma: las operaciones de las interfaces de `T` y, si el tamaño es
  conocido, sus copias.
- `[[celta::internal]]` avisa cuando un archivo ajeno al módulo usa el campo.
- `celta cc` genera al enlazar las versiones que el programa pide y las guarda en una
  caché. Los programas con genéricos separados, incluidos los que usan `std`, se enlazan
  con `celta cc`. Usa `-flto=thin` para integrar llamadas entre objetos independientes.

[Interfaz en el `.h`, código en el `.c`](docs/interfaz-y-codigo.md) recoge las reglas
completas, la traducción y el trato de las bibliotecas.

## Gramática inicial

Fragmento EBNF sobre las producciones de C23. `id`, `tipo`, `campos`,
`prototipo` y `función` reutilizan el análisis de C. Los nombres cualificados
se admiten en las posiciones de tipo, interfaz y función descritas arriba.
`generic`, `impl`, `interface` y `namespace` son introducciones contextuales.

```ebnf
nombre      = id { "::" id } ;
parámetro   = id [ ":" nombre { "&" nombre } ] ;
genérico    = "generic" "<" parámetro { "," parámetro } ">" ;
instancia   = nombre "<" tipo { "," tipo } ">" ;
estructura  = "typedef" "struct" "{" campos "}" id ";" ;
miembro     = función | prototipo ";" ;
métodos     = "impl" id "<" id { "," id } ">" "{" miembro { miembro } "}" ;
plantilla   = genérico ( función | prototipo ";" | estructura | métodos | familia ) ;
concreto    = "impl" id "{" miembro { miembro } "}" ;
interfaz    = "interface" id "{" prototipo ";" { prototipo ";" } "}" ;
conformidad = "impl" nombre "for" tipo ( ";" | "{" función { función } "}" ) ;
familia     = "impl" nombre "for" nombre "<" id { "," id } ">"
              ( ";" | "{" función { función } "}" ) ;
declaración = declaración-C | plantilla | concreto | interfaz | conformidad ;
espacio     = "namespace" nombre "{" { declaración | espacio } "}" ;
unidad      = { declaración | espacio } ;
del-tipo    = ( nombre | instancia ) "::" id ;
argumento   = expresión | lista-de-inicialización ;
literal-byte = "b" cadena-ordinaria-C ;
bytes        = { cadena-ordinaria-C } literal-byte
               { cadena-ordinaria-C | literal-byte } ;
```

En los parámetros de las funciones y métodos, el especificador de tipo de C
también admite un `nombre` que designe una interfaz visible. Una función
puede usar ese mismo nombre como [retorno directo por valor](#interfaz-en-el-retorno).
Un tipo ordinario visible con el mismo nombre tiene prioridad.

En un bloque de métodos, los identificadores de la instancia repiten el
prefijo de parámetros genéricos en orden. Los restantes se deducen al llamar. `Self` está reservado dentro de las definiciones
de operaciones. Una llamada a método usa `.` o `->` según las reglas del receptor,
el nombre y los argumentos. Una función del tipo se nombra con `del-tipo` en cualquier
expresión. El borrador describe el subconjunto objetivo. El prototipo
todavía no diagnostica todas las combinaciones fuera de ese subconjunto.

### Literales de bytes

`b"..."` es una expresión primaria de tipo `std::Bytes`, el alias de
`std::Span<const uint8_t>` declarado en `<std/span.h>`. La declaración debe
ser visible. El tipo se conoce incluso sin tipo de destino, por ejemplo en
`auto`, al deducir un genérico o al acceder directamente a un miembro.

```c
#include <std/text.h>
#define VERSION "1.0"

static const std::Bytes banner = b"Celta " VERSION;

bool accepts(std::Bytes name) {
  return std::text_equal(name, b"celta");
}
```

El prefijo `b` y la comilla inicial forman parte del mismo token. Un identificador
`b` separado de la cadena sigue las reglas de C, incluida la expansión de macros.
Tras el preprocesado, las cadenas ordinarias y de bytes adyacentes se concatenan
en una sola vista si alguna lleva `b`. Se rechaza la mezcla con `L`, `u`, `U` o `u8`.
Sin `b`, los literales mantienen su tipo y sus conversiones de C23.

La vista equivale a un literal compuesto de `std::Bytes` sobre los bytes de
la cadena ordinaria, con sus mismas secuencias de escape. El compilador calcula
`len` en bytes y excluye solo el terminador final. `b"".len` vale cero y
`b"A\0B".len` vale tres. La vista toma prestado almacenamiento estático de
solo lectura, sin reservar memoria dinámica, copiar el contenido ni llamar a
`strlen`. Copiar o recortar la vista conserva el respaldo. Para escribir en
los bytes hace falta otro almacenamiento. El literal carece de conversión
implícita a `std::Buffer` o a un puntero.

Aunque la longitud se calcula en compilación, leer `.len` sigue las reglas
de acceso a un campo de un literal compuesto. En un `static_assert` de C23
estricto usa `sizeof("A\0B") - 1` para obtener una expresión constante entera.

### Llamadas diferidas

En `x.nombre(fn, args...)`, si el tipo de `x` implementa `std::Io` y carece de un
miembro `nombre`, el compilador busca en `std` un genérico `nombre` cuyo último
parámetro sea `const std::Call*`. Si existe, comprueba `fn(args...)` como una llamada
normal, guarda los argumentos ya convertidos en un registro y pasa ese registro y la
función como último parámetro. El primer parámetro de tipo del genérico recibe el
tipo que devuelve `fn`. Los argumentos se evalúan una vez, al lanzar. `fn` puede ser una
función, un genérico, un método o un puntero a función, y debe devolver un valor. El
[diseño de `Io`](docs/io.md) explica los motivos.

### `defer`

`defer { … }` ejecuta el bloque al salir de su ámbito, en orden inverso al de aparición.
Es el `_Defer` de la especificación técnica N3734 de C, activo siempre en Celta. `defer`
es contextual: sigue siendo un identificador si después no hay `{`. El bloque no puede
salir con `return`, `goto` ni `break` hacia fuera. `longjmp` y `exit` no lo ejecutan.

## Biblioteca estándar y adopción

La [guía de `std`](docs/std.md) recoge la interfaz de cada cabecera, los
préstamos y las pruebas. `Allocator` ofrece `alloc`, `resize` y `free`.
`Heap`, `Arena`, `VirtualArena` y `MovingArena` son contextos. Las operaciones de dueño se
definen en el tipo concreto y quedan fuera de la interfaz. `Vector<T>` y
`HashMap<K, V>` deducen el allocator por operación. Una colección propia puede
usar `Key` desde `<std/hash.h>`. Para usar el mapa basta con `<std/hash_map.h>`,
que incluye ese contrato. `Queue<T>` usa un anillo prestado. El paquete opcional
de pruebas incluye los allocators de seguimiento y fallo.

`Reader`, `Writer`, `Clock`, `Random` e `Io` son interfaces nominales.
`Io` lanza llamadas y espera. `std` incluye tres ejecutores, y el cliente puede
escribir otros. Los formatos y los protocolos pertenecen al cliente.

Una vista presta un rango válido de `len` elementos del tipo indicado. El respaldo
debe sobrevivir a todos los usos. `at` devuelve un puntero o `nullptr`. El corte
`slice(inicio, cantidad, &salida)` conserva la salida al fallar, permite recortar
la propia vista y exige el mismo tipo de elementos en origen y destino.
`Bytes` es `Span<const uint8_t>` y `Buffer` es `Span<uint8_t>`.

`read` y `write` prestan la vista durante la llamada. Con longitud cero devuelven
`{0, std::OK}`. Con longitud positiva, el éxito consume entre 1 y `len` bytes.
Cualquier otro estado comunica progreso cero. El contexto mantiene los búferes y
pospone una condición detectada tras progresar. El consumidor conserva el sufijo
pendiente. Los códigos están en [status.h](include/std/status.h). La [guía de migración](docs/contratos.md#7-migración) detalla las sustituciones.

## Formato del código

[`celta format`](docs/tooling.md#formatting) usa la biblioteca de formato de Clang
y el estilo de C++ de Telar incorporado en el ejecutable. El estilo es único
por versión de Celta. Usa dos espacios de sangría, punteros como `Self*` y llaves
en las ramas. Escribe `generic<W: std::Reader & std::Writer>` en su propia
línea. Separa con una línea en blanco las definiciones, incluidos los métodos
de un `impl`. El ancho de columna es libre. El formateador escribe los accesos
a miembros con `.`, aunque el programa use `->`. Conserva las flechas dentro de
directivas del preprocesador, comentarios, literales y zonas con el formato
desactivado.

El formateador abrevia el sufijo de parámetros genéricos con una sola interfaz
y un solo uso directo por firma, en el mismo orden. En un bloque `impl` deben
cumplirlo todos los métodos. Mantiene los nombres usados en el cuerpo, el
retorno o el tipo del receptor. Si un tipo anterior podría ser otra interfaz,
conserva la lista explícita. Trabaja sin expandir macros ni leer las cabeceras.
Si una macro externa necesita el nombre genérico o un alias externo oculta la
interfaz, protege la declaración con `// clang-format off` y `// clang-format on`.

Dentro de un cuerpo, separa también los bloques lógicos:

- Una sentencia de varias líneas que termina en su propia `}` cierra un bloque.
  La siguiente empieza tras una línea en blanco. `else`, el `while` de un `do` y
  las etiquetas `case` siguen unidos.
- Un grupo de declaraciones se separa de la sentencia que lo sigue. Un `if` que
  comprueba la variable recién declarada queda unido a ella.
- Los comentarios acompañan al bloque que describen.

El formateador conserva las demás líneas en blanco del autor. No añade ninguna
junto a una directiva del preprocesador ni dentro de una macro. Tampoco las añade
en un archivo cuyas llaves se reparten entre ramas de `#if`.

En las macros:

- El cuerpo de un `#define` sigue las mismas reglas, también con `impl` y `generic`.
  `(T){…}` y `&(T){…}` son valores. Un cuerpo con paréntesis sin cerrar se deja como está.
- Un `enum` acaba en coma, salvo si termina en una llamada como `LIST(X)`, que puede
  traer la suya. Las directivas entre los elementos no cambian.
- Una macro sola en su línea y sin `;` no forma parte de la declaración siguiente.

El formateador trabaja sobre tokens, por lo que se puede usar antes de resolver
las cabeceras y los tipos. Los cierres de tipos anidados se escriben juntos, como
en `std::Span<Entry<K, V>>`.

## Frontend y evidencia

El [frontend de Celta](compiler/README.md) deriva de Clang y se mantiene en el
proyecto. Usa LLVM 23.1.5 para generar código. La opción `-fcelta` activa las extensiones en C23. El
[parser](compiler/clang/lib/Parse/Parser.cpp) reconoce las declaraciones de Celta
y [Sema](compiler/clang/lib/Sema/SemaCeltaGeneric.cpp) deduce los argumentos
genéricos, resuelve métodos y comprueba restricciones. Cada unidad mantiene
[sus familias, funciones e instancias](compiler/clang/include/clang/Sema/Celta.h).
La sustitución de tipos y expresiones reutiliza el AST de Clang.

El [driver](compiler/driver/compiler.cpp) compila C y Celta en el mismo proceso
con los recursos de la revisión de LLVM fijada. Admite destinos Darwin y Linux.
Los compiladores externos entregan al enlace los objetos de C++ y Objective-C. `celta check`, `compile` y `emit-llvm` analizan una unidad en Celta.
`celta cc` acepta varias entradas y activa las extensiones con `-fcelta`.
El nivel por defecto es `-O3` y se puede elegir otro al compilar y al enlazar.
En las [compilaciones de programa](compiler/README.md#compilar-un-programa),
cada archivo conserva su ámbito y sus macros. Se optimizan grupos de fuentes
y se generan las instancias que requieren los símbolos del enlace.
CMake selecciona `celta;cc` antes de `project()`. Enlazar `CELTA::std`
activa el dialecto en las fuentes C del objetivo. Antes de cada enlace,
el [driver](compiler/driver/link.cpp) genera las [versiones](compiler/frontend/instances.cpp) pedidas.
[SemaCeltaStd.cpp](compiler/clang/lib/Sema/SemaCeltaStd.cpp)
construye los literales de bytes y las llamadas diferidas.

[El editor](tools/celta/lsp.cpp)
usa el transporte LSP de LLVM. Un proceso atiende las consultas y nunca analiza.
Cada documento tiene [otro](tools/celta/analysis.cpp) que analiza sus cabeceras una
vez y se bifurca para cada texto, de modo que cancelar un análisis es terminar su
proceso. El [índice del proyecto](tools/celta/project.cpp) guarda en la caché una
[entrada](compiler/frontend/index.cpp) por archivo, con clave por versión del
compilador, ruta desde la raíz, opciones y contenido. Los
[símbolos](compiler/frontend/symbols.cpp) se identifican por su nombre, así que un
archivo solo se analiza de nuevo cuando cambia él, su comando o un nombre que usa.
El servidor y `celta cc -fcelta-index` escriben las mismas entradas. El índice
conserva las posiciones UTF-16 y los destinos resueltos por el frontend. Comparte las
reglas de tipos, los diagnósticos y el formato con la línea de comandos.
El formateador funciona sin arrancar el compilador interno. El resaltado sintáctico,
el plegado y la sangría estructural pertenecen a la gramática Tree-sitter
en [editors/tree-sitter-celta/](editors/tree-sitter-celta/) y a la
integración de Neovim y Telar Editor en [editors/neovim/](editors/neovim/).
Cada cambio de sintaxis debe mantener el corpus y las consultas de Tree-sitter
sin nodos de error sobre las fuentes nativas. La prueba L-01 verifica el SDK
trasladado y, con Neovim disponible, una sesión en un proyecto mixto.

La [prueba del módulo cargable](tests/celta/module.sh) comprueba el uso de una
ABI de C entre binarios independientes.
