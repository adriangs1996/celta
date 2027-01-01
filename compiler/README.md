# Compilador de Celta

CMake construye el [frontend de Celta](clang/) desde este árbol y lo enlaza
con LLVM del SDK. El [CMake del compilador](CMakeLists.txt) comprueba la revisión
del SDK y selecciona sus herramientas de TableGen. Las tablas generadas se
escriben en el directorio de compilación. Para construir y ejecutar el panel,
sigue [la guía del compilador](../docs/tooling.md#compiler-commands).

## Seguir una llamada

1. [El lanzador](../tools/celta/main.cpp) despacha el comando. El
   [driver](driver/compiler.cpp) pide a Clang los trabajos de compilación.
   Tanto el C ordinario como Celta se compilan en el proceso de
   `celta-compiler`. El driver selecciona las acciones del frontend y prepara
   el enlace de los objetos de todos los lenguajes. Las entradas de ensamblador
   y las fases de ensamblado independientes usan el `as` del sistema.
   La opción [`-fcelta`](clang/include/clang/Options/Options.td) activa
   `LangOptions::Celta`. El [preprocesador](clang/lib/Frontend/InitPreprocessor.cpp)
   define `__CELTA__` y [CompilerInvocation](clang/lib/Frontend/CompilerInvocation.cpp)
   comprueba el modo del lenguaje.
2. En [el panel](../examples/panel.c), [Parser.cpp](clang/lib/Parse/Parser.cpp)
   reconoce las declaraciones de [espacios de nombres](clang/lib/Parse/ParseCeltaNamespace.cpp),
   [genéricos](clang/lib/Parse/ParseCeltaGeneric.cpp) e [interfaces e implementaciones](clang/lib/Parse/ParseCeltaContract.cpp).
   Las palabras siguen siendo contextuales. Los [tipos](clang/lib/Parse/ParseCeltaType.cpp)
   y las [expresiones](clang/lib/Parse/ParseCeltaExpr.cpp) tienen métodos propios en `Parser`.
3. Cada `Sema` conserva su [estado](clang/include/clang/Sema/Celta.h).
   Al analizar `panel::send(&out, pending)`, [SemaCeltaGeneric.cpp](clang/lib/Sema/SemaCeltaGeneric.cpp)
   deduce el tipo de `W` y verifica la restricción. Al instanciar el cuerpo,
   `Substitution` resuelve `writer.write(message)` con el tipo concreto.
   [SemaCeltaStd.cpp](clang/lib/Sema/SemaCeltaStd.cpp) convierte `io.async(fn, args...)`
   en una llamada a `std::async` con los argumentos guardados. También construye la
   vista `std::Bytes` de `b"..."` a partir de la cadena que Clang ya ha concatenado
   y de la declaración visible en `std`.
4. [dialect.cpp](frontend/dialect.cpp) reúne los consumidores del AST para
   [campos internos](frontend/internal.cpp)
   y [cuerpos separados](frontend/instances.cpp). Clang y LLVM generan el código.
   El [LSP](../tools/celta/lsp.cpp) usa el mismo análisis y
   [index.cpp](frontend/index.cpp) guarda sus símbolos en la caché. El
   [formateador](../tools/celta/format/) trabaja sobre tokens sin arrancar el driver.
5. Para los genéricos con cuerpo separado, [SemaCelta.cpp](clang/lib/Sema/SemaCelta.cpp)
   determina las versiones necesarias. [bundle.cpp](frontend/bundle.cpp) guarda la
   información en el objeto y [link.cpp](driver/link.cpp) prepara las instancias
   antes del enlace. Véase [Interfaz y código](../docs/interfaz-y-codigo.md).

## Compilar un programa

El [driver de programa](driver/program.cpp) reconoce una secuencia de entradas C
con objetos temporales contiguos y un enlace de ejecutable. Cada entrada tiene su
propio preprocesador, AST y análisis semántico. Se comparten los bytes de las
cabeceras. El driver agrupa hasta tres fuentes contiguas. Cuando hay más
fuentes que procesadores, deja las de más de 32 KiB en grupos propios y limita
a ese tamaño los demás grupos. La cola da prioridad a los trabajos costosos
según el tiempo de generación anterior o el tamaño de las fuentes en frío.
El orden de enlace sigue siendo el de la orden original.

Antes de `-O3` cada grupo resume sus llamadas y las funciones ocultas que
define, incluidas las de `-fvisibility=hidden`. El driver sigue las llamadas
desde `main` y las definiciones públicas y conserva
las funciones cuya dirección se toma, los constructores y las referencias
desde datos. Cada grupo pasa a LLVM en cuanto se comprueba que necesita
todas sus definiciones. Para descartar una función oculta hay que conocer
todos los resúmenes. Si hay ensamblador opaco, cuerpos separados, objetos
externos o bibliotecas de usuario se conservan las definiciones ocultas.
Esta decisión precede a la resolución de instancias del enlace.

Dentro de cada grupo LLVM reúne el IR. Las funciones conectadas por llamadas,
constantes o estado compartido se optimizan juntas, incluidos los ciclos
recursivos. Celta reparte los componentes independientes entre un máximo de
cuatro objetos para limitar el coste de arrancar LLVM. Con alias, secciones
especiales o ensamblador se conserva el módulo completo. Las referencias
entre grupos se resuelven al enlazar. Con `-flto=thin` se puede pedir
optimización entre módulos en la vía de Clang.

En `CELTA_CACHE_DIR` o en la caché del usuario, cada grupo registra la orden,
el directorio, la versión del compilador, los archivos leídos y las búsquedas
fallidas. Si coinciden, se reutiliza el resumen sin analizar las fuentes. Se
comprueba el contenido aun cuando coincidan tamaño y fecha. Así se detecta
también una cabecera que aparece antes en la ruta de búsqueda. Las entradas
con avisos, `__DATE__` o `__TIME__` vuelven a pasar por el frontend.
El conjunto de funciones descartadas también debe coincidir para reutilizar
directamente los objetos. Si cambia un llamador en otro grupo, se vuelve a
generar la definición que ahora necesita. Tras el análisis, cada parte con
el mismo bitcode, opciones y compilador reutiliza su objeto, aunque haya
cambiado otra función del mismo archivo.

Los [genéricos separados](../docs/interfaz-y-codigo.md#7-traducción) se
guardan individualmente. Dentro del proceso se conserva el IR de la última
tanda de cada módulo para reutilizar las definiciones que ya están disponibles.
Cuando varios enlaces piden instancias del mismo módulo, el primero toma un
bloqueo de archivo. El siguiente vuelve a comprobar las referencias y sus
objetos antes de generar lo que aún falte. Si el sistema de archivos no admite
el bloqueo, la publicación sigue siendo atómica y puede repetirse trabajo.

Cuando el SDK de compilación ofrece el paquete CMake de LLD, el enlace simple
se ejecuta en el proceso mediante LLD para Mach-O o ELF. Las órdenes que
seleccionan otro enlazador, piden productos intermedios, debug, cobertura o
tareas distintas, como ensamblado externo, conservan el recorrido de Clang.
La compilación separada sigue pasando por la misma resolución de genéricos.

### Entrenar el compilador

Para generar un compilador optimizado para esta máquina, exporta
`CELTA_LLVM_ROOT` con el SDK fijado y `TELAR` con el árbol C23. Desde la raíz
ejecuta

```sh
sh tests/perf/pgo.sh build/pgo-local
ctest --test-dir build/pgo-local/optimized --output-on-failure
```

El script usa los modos `GENERATE` y `USE` de `CELTA_PGO_MODE`, ThinLTO y el
archivador del SDK. Entrena con la compilación de `std`, Telar y Lua y combina
los contadores con `llvm-profdata`. Con bibliotecas LLVM en bitcode ThinLTO,
el enlazador puede instrumentar también el backend. En la segunda compilación
el frontend se compila a objetos nativos con PGO. Así ThinLTO optimiza las
bibliotecas de LLVM sin mezclar el perfil original del SDK y el del frontend
en un mismo módulo. El ejecutable de
`optimized/bin/celta` está dirigido a la CPU local. La selección de CPU y
ThinLTO se aplican al compilador anfitrión. Los programas conservan sus
opciones de destino y `-O3` por defecto.

## Compilar un proyecto

Desde la raíz, `celta build` lee [build.c](../cmake/init/build.c) usando la
[API del SDK](../include/celta/build.h). El archivo puede incluir otros archivos Celta.

```c
#include <celta/build.h>

void build(celta::Build* b) {
  auto core = b.static_library(b"core");
  core.source(b"src/core.c");
  core.public_flag(b"-Iinclude");
  auto app = b.executable(b"app");
  app.source(b"src/main.c");
  app.link(core);
  auto test = b.test(b"core.test");
  test.source(b"tests/core.c");
  test.link(core);
}
```

- `celta build --release -j8 --target app` genera `out/celta-release/app`.
  Sin `--release` se usa `out/celta-debug`. `celta test --target core.test` vuelve
  a ejecutar la prueba incluso si su binario está al día. Sin selector se construyen
  los productos del modo elegido, salvo los marcados con `optional()`.
- `source` toma una ruta relativa al proyecto o absoluta. `flag` añade un argumento
  a la compilación, `link_flag` al enlace y `source_flag` a una sola unidad.
  Usa `c23()` para C ordinario. Las bibliotecas propagan sus opciones públicas mediante
  `link`. Usa `public_link` para reexportarlas. `--triple=...` cambia el destino
  de las unidades y el enlace. El SDK y las bibliotecas deben admitir ese destino.
- `b.command(nombre, herramienta)` declara un generador. Declara cada entrada con
  `input`, cada salida relativa al árbol con `output` y los argumentos de la orden con
  `arg`. Pasa cada ruta de salida como argumento independiente para escribir en un
  temporal. `path()` da la primera ruta absoluta. El consumidor usa `input` si necesita
  su contenido o `after` para esperar al productor. Incluye scripts y datos leídos
  indirectamente en las entradas. El generador debe depender solo de sus entradas y
  argumentos declarados.
- Celta guarda el ejecutable de configuración y lo ejecuta en cada invocación.
  Es código del proyecto con los permisos del usuario. La configuración y la política
  de ejecución residen en [Celta](../tools/celta/build/). El [driver](driver/native.cpp)
  valida la transferencia, usa Clang y LLVM, comprueba los manifiestos y llama al
  [planificador](../tools/celta/build/schedule.c) por la ABI de C.
- El primer enlace listo tiene prioridad. Mientras haya un enlace activo se
  prefiere avanzar las demás tareas para reducir la competencia por la CPU y
  la caché de instancias. Cuando solo hay enlaces listos pueden correr en paralelo.
- `compile_commands.json` contiene las variantes de compilación y `products.json`
  describe las entradas, argumentos y salidas de los productos declarados. Ambos están
  en el árbol elegido. `CELTA_BUILD_TRACE=1` escribe `.celta/trace.json` con tiempos,
  prioridades y motivos de recompilación. El estado es local al árbol y al SDK.
- Si una receta combina fuentes con `-include /ruta/absoluta/fuente.c`, la base
  de compilación incluye una fila `-fsyntax-only` por fuente incluida con sus
  inclusiones anteriores. Comparten la salida de la unidad real. La receta debe
  garantizar que puedan compartir macros y declaraciones internas.

Las unidades de una compilación comparten los nombres, el contenido y los
resultados de búsqueda de cabeceras. Cada frontend registra solo las rutas que
consulta, incluidas las ausentes. Para ver el efecto de agrupar unidades,
reutilizar objetos y limitar ThinLTO, consulta la
[medición de Telar C23](../docs/rendimiento-telar.md).

### Adaptador de CMake y Ninja

En un directorio nuevo de CMake configurado con este Celta y el generador
Ninja, `celta build [-jN] [--shared-native [--keep-thin=archivo.a]] [--pch=cabecera] directorio` construye el destino
`all`. Usa un árbol de confianza, ya que el comando ejecuta las órdenes del
proyecto. Requiere un Ninja con `-t compdb-targets -x` y `-t graph`. Ninja solo
exporta las órdenes y las dependencias. El [planificador](driver/build.cpp)
resuelve los alias, las dependencias de orden y las salidas secundarias.
Da prioridad a los requisitos de los enlaces con más dependencias y usa la misma
política de concurrencia que el build nativo. Si falla una tarea deja de lanzar
trabajos y espera a los que están en curso.

El límite de trabajos simultáneos es `N` o el número de procesadores lógicos
disponibles si es menor o se omite `-jN`. Las compilaciones directas de C y
Celta se ejecutan en el proceso del compilador, cada una con su propio
frontend. Las órdenes de enlace, de otros lenguajes y herramientas, y las
que usan el índice o necesitan un intérprete conservan sus propios procesos.
Se respeta el nivel de optimización y cada miembro de una biblioteca
estática mantiene su objeto. La salida muestra los segundos transcurridos
hasta cada enlace de Celta y hasta que termina el proyecto.

Con `--pch` indica una cabecera de C ordinario que ya se incluye con
`-include`. Si al menos cuatro fuentes independientes comparten las mismas
opciones y el patrón de dependencias de CMake, Celta precompila esa cabecera
una vez por configuración. Las cabeceras con declaraciones propias de Celta
deben seguir incluyéndose como texto.

Con `--shared-native`, Celta cuenta una vez cada enlace que depende de un
objeto, directamente o a través de un archivo `.a`. Si al menos dos enlaces
lo comparten, las órdenes directas con `-flto=thin` pueden producir código
nativo una sola vez. Así se conserva `-O3` y se evita repetir el backend
para cada ejecutable. El resto de los objetos conserva ThinLTO y su caché.
La salida indica cuántos objetos pasaron a código nativo.

Esta opción limita el *inlining* entre módulos. El recuento usa las aristas
del grafo, incluidas las de orden, antes de saber qué miembros se extraerán.
Úsala cuando los consumidores acepten objetos nativos y mide también el
programa resultante. Omítela si el proyecto necesita bitcode, instrumentación
de programa completo o el mismo alcance de ThinLTO en todos los enlaces.

Para conservar ThinLTO en una biblioteca de uso intensivo, añade a
`--shared-native` la opción `--keep-thin=modules/base/memory/libmemory.a`,
por ejemplo. Indica la ruta de salida de Ninja relativa al directorio de
compilación. Puedes repetirla para otras bibliotecas. El driver comprueba
que cada salida exista en el grafo antes de compilar y conserva las opciones
originales de sus objetos.

Para compartir el análisis de una implementación entre consumidores, publica
`impl I for Tipo;` en la cabecera y define el bloque una vez en una fuente
de la biblioteca. Cuando solo depende de `Self` a través del puntero receptor,
el compilador puede construir el prototipo concreto al llamarlo o al definirlo.
Las firmas complejas, los atributos y el índice conservan la comprobación
inmediata. El cuerpo se comprueba en su definición aunque ningún binario lo
llame. Cada unidad mantiene su propio entorno de macros y tipos.

Al generar código optimizado de Celta, el frontend ejecuta la eliminación
de globales muertos de LLVM después de preparar las definiciones diferidas
y antes de las pasadas por función. Así puede descartar grupos privados
sin referencias desde el resto del módulo, incluidos ciclos internos.

Esta ruta es para compilaciones limpias con grafo estático. Comprueba que las
salidas principales sean nuevas y estén dentro del directorio de compilación.
Rechaza grafos incompletos, incluidas reglas sin entradas que Ninja omite al
exportar las órdenes. No reproduce los límites por grupo de Ninja ni mantiene
sus registros incrementales. Usa `cmake --build` en un directorio separado para
recompilar tras editar las fuentes.

### Medir con Telar

Para medir la compilación limpia de **todo Telar**, prepara el árbol C23 con
sus dependencias externas y apunta `CELTA_PREFIX` al SDK que quieras probar.
Usa dos directorios nuevos, el mismo preset Release y el mismo número de
procesadores lógicos. Desde la raíz de Celta ejecuta

```sh
work=$(mktemp -d)
export PATH="$TELAR/.toolchain/bin:$PATH"
for mode in ninja celta; do
  (cd "$TELAR" && CELTA_CACHE_DIR="$work/setup-$mode" cmake --preset release \
    -B "$work/$mode" -DCELTA_PREFIX="$CELTA_PREFIX" -DTELAR_THIN_LTO=ON)
done
time env CELTA_CACHE_DIR="$work/ninja/celta-cache" ninja -C "$work/ninja" -j "$(getconf _NPROCESSORS_ONLN)"
time env CELTA_CACHE_DIR="$work/celta/celta-cache" "$CELTA_PREFIX/bin/celta" build \
  -j"$(getconf _NPROCESSORS_ONLN)" --pch="$TELAR/modules/banned.h" "$work/celta"
```

Ambas mediciones incluyen la compilación, el enlace con ThinLTO y el
empaquetado. El tiempo de Celta incluye la importación del grafo y la
precompilación de `modules/banned.h`. Para medir la contribución de la
cabecera, repite la prueba en otro directorio nuevo sin `--pch`.
Para medir la reutilización entre enlaces, mantén la cabecera y añade
`--shared-native` en un tercer directorio. Usa la misma revisión de Telar
en cada comparación y una caché vacía de ThinLTO por directorio.

### Recibir órdenes por la entrada estándar

`celta batch -j8` mantiene un proceso con hasta ocho compilaciones en paralelo.
Recibe por la entrada estándar una orden `cc -c` por línea, con una fuente y
una salida en disco, sea un objeto o una cabecera precompilada. Cada orden
debe tener sus entradas disponibles y sus propias salidas, incluidos los
archivos de dependencias. Al terminar escribe en la salida estándar el número
de orden a partir de uno y el código de salida, separados por un espacio.
Las líneas vacías y los comentarios no cuentan. El coordinador puede enviar
otra orden en cuanto recibe un resultado. Diagnósticos y errores van por la
salida de error. Con `celta batch` sin `-j` las órdenes se ejecutan en serie y
pueden depender de las anteriores.

### Medir componentes y Lua

Con `TELAR` apuntando al árbol C23 con los módulos de memoria, texto y JSON,
`CC` al Clang del SDK y `GCC` a GCC, ejecuta desde la raíz de Celta

```sh
CELTA="$PWD/build/celta/bin/celta" CELTA_STD="$PWD/build/celta/libcelta_std.a" \
  python3 tests/perf/compile.py
```

Para incluir un compilador Celta anterior, indica su ruta en `PREVIOUS`.
El script trabaja sobre copias temporales. Compara los compiladores de Celta
con las pruebas de lectura de JSON, que requieren las extensiones del lenguaje.
Los tres compiladores reciben el mismo programa auxiliar de Telar en C23
(`fake_view_process.c`, un solo archivo) y las mismas fuentes de Lua.
Usa `-O3` y la mediana de tres rondas. Cada ronda empieza con
una caché de Celta vacía. Mide el tiempo de compilación y enlace, la ejecución
del programa, la recompilación sin cambios y dos ediciones consecutivas,
primero de una fuente y luego de una cabecera si la hay. La edición de la cabecera de
Telar añade un typedef sin usos. La de Lua cambia la cadena de versión.

Las filas sin Ninja pasan todas las entradas en una sola orden. Para Lua se
miden además Clang y GCC con Ninja, un trabajo por CPU lógica y dependencias
de cabeceras generadas con `-MMD`. En esas filas Ninja puede saltarse también el
enlace si no ha cambiado nada.

## Qué conservamos de Clang

El frontend deriva de
[llvm-project 392dfff97d29b59d77e5cac6d4b6ef2585fe7117](https://github.com/llvm/llvm-project/tree/392dfff97d29b59d77e5cac6d4b6ef2585fe7117)
de LLVM 23.1.5. Se conservan las licencias de [LLVM](LICENSE.TXT) y [Clang](clang/LICENSE.TXT).

Celta mantiene su propio árbol para C y Celta. Se conservan el preprocesador,
el análisis semántico, los avisos, la serialización de cabeceras, la ABI y la
generación de IR. [ParseCeltaGeneric.cpp](clang/lib/Parse/ParseCeltaGeneric.cpp)
registra familias y funciones genéricas en la [unidad de Celta](clang/include/clang/Sema/Celta.h).
[SemaCeltaGeneric.cpp](clang/lib/Sema/SemaCeltaGeneric.cpp) deduce los argumentos,
comprueba las restricciones y guarda cada instancia por su declaración y sus
tipos canónicos. Una instancia concreta es un `RecordDecl` o un `FunctionDecl`.
Dos tipos pueden compartir representación en el enlace y seguir siendo distintos
para el programa.

Al construir campos, firmas y cuerpos, `Substitution` recorre el AST con
[TreeTransform](clang/lib/Sema/TreeTransform.h). Sustituye los parámetros de
tipo por posición y vincula cada referencia con la declaración local de su
instancia. Por ejemplo, dos variables del mismo nombre en bloques anidados
conservan su identidad. Las llamadas a genéricos, métodos y funciones de tipo
se resuelven cuando se conocen sus argumentos.

El AST distingue dos nodos propios de Celta.

- [CeltaType](clang/include/clang/AST/TypeBase.h) representa un parámetro
  por su posición o una familia abierta por su declaración y sus argumentos.
  Así, `a::Box<T>` y `b::Box<T>` son tipos distintos. La forma escrita
  conserva las referencias de `typeof` al parámetro de la función en curso.
- [CeltaMemberExpr](clang/include/clang/AST/Expr.h) conserva el receptor,
  el operador y el nombre de un miembro pendiente de resolver. En
  `Box<T>::of(x)` guarda el tipo que elige la operación. Al conocer `T`,
  el análisis construye el acceso a un campo o la llamada a una función C.

[CeltaSubstitution](clang/lib/Sema/CeltaSubstitution.h) enlaza las declaraciones
locales, comprueba los atributos de C y mantiene el contexto de diagnóstico
de cada instancia. El [parser](clang/lib/Parse/CMakeLists.txt) reconoce
directamente los argumentos entre `<` y `>`, incluidos los cierres anidados.
Los genéricos de Celta ya no crean ni instancian plantillas de C++.
El editor y el serializador del AST conocen ambos nodos. Las cabeceras
precompiladas admiten C ordinario. Las que declaran genéricos o interfaces
de Celta se incluyen como texto porque el registro de la unidad se reconstruye
durante el análisis.

La deducción de `auto` de C23 y `__auto_type` de GNU C parte del tipo del
inicializador en [SemaDecl.cpp](clang/lib/Sema/SemaDecl.cpp). Si el valor
depende de un parámetro de Celta, se deduce al instanciar el cuerpo. Las
declaraciones `extern` de ese bloque se contrastan con sus prototipos
cuando ya se conoce el tipo.

El árbol conserva infraestructura interna compartida con otros lenguajes de
Clang. Por ejemplo, la sustitución del marcador `auto` en un declarador como
`auto (*p)[2]` usa el recorrido de tipos de
[SemaTemplateDeduction.cpp](clang/lib/Sema/SemaTemplateDeduction.cpp).
También quedan visitantes del AST, comprobaciones semánticas y rutinas de
generación de código que manejan nodos de C++. El frontend se implementa en
C++ y se construye con el SDK de LLVM indicado arriba.

El [driver](clang/lib/Driver/Driver.cpp) valida los destinos Darwin y Linux
y los tipos de entrada antes de construir las acciones.
[CompilerInvocation](clang/lib/Frontend/CompilerInvocation.cpp) comprueba el
lenguaje también para las entradas del editor. Los proyectos mixtos compilan
C++ y Objective-C por separado y entregan sus objetos al enlace de Celta.

## Actualizar LLVM

Elige los cambios de Clang que necesite Celta y conserva las reglas del
[lenguaje](../CELTA-design.md). Al cambiar el SDK actualiza su revisión en
[CMakeLists.txt](CMakeLists.txt) y la versión en
[CELTAClang.cmake](../cmake/CELTAClang.cmake). Usa un árbol de compilación nuevo.
Las cabeceras de recursos proceden del SDK. El paquete instalado incluye esas
cabeceras, los runtimes y las herramientas auxiliares que usa el driver.

B-02 comprueba la activación del dialecto, F-02 el aislamiento y Q-01 la
recuperación ante errores. D-03 prueba los límites del frontend, D-04 los
pasos de compilación y FM-01 el formato de macros. P-02 y T-03 verifican la
instalación trasladada y los proyectos mixtos. V-03 prueba el consumo de `std`.
