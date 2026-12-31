# Celta

Celta es una extensión de C23 con un frontend de Clang, una biblioteca estándar
propia llamada **`std`** y un único comando de herramientas, **`celta`**.
El [borrador del lenguaje](CELTA-design.md) define cinco conceptos compartidos
por la biblioteca y las aplicaciones. Son genéricos, métodos con receptor implícito,
interfaces, restricciones y espacios de nombres.

```c
#include <std/io.h>

namespace panel {
  std::IOResult send(std::Writer* writer, std::Bytes message) {
    return writer.write(message);
  }
}
```

[El ejemplo completo](examples/panel.c) implementa `std::Writer` para un panel
con espacio para un byte. La llamada `panel::send(&out, pending)` deduce el tipo
de salida. Aquí `writer.write(message)` equivale a `writer->write(message)`.
El cliente inicializa `std::Bytes pending = b"\x07\x2a"` y conserva el sufijo
pendiente cuando se llena el panel.

Usa [literales de bytes](CELTA-design.md#literales-de-bytes) como `b"hola"` para
`std::Bytes`. Incluye `<std/span.h>` directamente o a través de `<std/io.h>` o
`<std/text.h>`. Para una función de C que recibe `const char*`, usa `"hola"`.

**Estado experimental.** [La biblioteca estándar](docs/std.md) ofrece memoria,
vistas, `Vector<T>`, `HashMap<K, V>`, texto, E/S, tareas y recursos en Celta.
Los [contratos](docs/contratos.md) detallan sus límites.

## Usar Celta en un proyecto

Primero [instala Celta desde las fuentes](#compilar-y-probar). Una vez que
`celta --version` funcione, crea y ejecuta un proyecto con estos comandos.

```sh
celta init mi-programa
cd mi-programa
cmake -B build && cmake --build build
./build/mi-programa
```

En una carpeta que ya tiene `CMakeLists.txt`, `celta init` no lo toca. Añade
`cmake/celta.cmake` y la skill para agentes, y muestra las tres líneas que faltan.

```cmake
include(cmake/celta.cmake)      # antes de project()
project(app LANGUAGES C CXX)
find_package(CELTA 0.1 REQUIRED)
target_link_libraries(core PRIVATE CELTA::std)
```

- Solo el C de los objetivos que enlazan `CELTA::std` se compila como Celta. El resto
  del proyecto sigue siendo C. Para las fuentes C++ u Objective-C, CMake usa los
  compiladores del proyecto o del sistema. El enlace pasa por Celta para generar
  las instancias de los genéricos.
- CMake enlaza `compile_commands.json` en la raíz para el editor. Con `-DCELTA_INDEX=ON`
  la compilación deja además hecho el índice.
- `celta init` avisa si la skill o `cmake/celta.cmake` difieren de la versión instalada.
  Revisa los cambios locales antes de usar `celta init --update`, que sobrescribe esos archivos.
- El número de `find_package` es la versión que el proyecto necesita. CMake se detiene si la
  instalada no la cumple. Hasta la 1.0 cada versión menor puede romper programas, así que 0.1
  acepta 0.1.3 y no 0.2.0. `CELTA_PREFIX` elige otra instalación.
- Al instalar otro Celta en el mismo sitio, la siguiente compilación rehace lo que hizo el anterior.
- Con `-fsanitize=address` o `-fsanitize=thread` en las opciones de C, el paquete enlaza una
  `std` que también los lleva.

### En Linux y en integración continua

Las [imágenes](packaging/Dockerfile) traen Celta en `/usr/local`, CMake y Ninja.
Puedes construirlas localmente en Linux o con Docker Desktop.

```sh
docker build -f packaging/Dockerfile -t celta:0.1.2 .
docker build -f packaging/Dockerfile --build-arg LIBC=alpine -t celta:0.1.2-alpine .
docker run --rm -v "$PWD:/src" -w /src celta:0.1.2 sh -c 'cmake -B build -G Ninja && cmake --build build'
```

El [workflow de Celta](.github/workflows/ci.yml) comprueba cada pull request y
cambio en `main`. Ejecuta la suite completa en macOS ARM64 y Ubuntu 24.04
x86-64 y ARM64. En Alpine 3.22, para las dos arquitecturas, construye y guarda
en caché un [LLVM nativo para musl](packaging/llvm-alpine.sh). Allí prueba
`std`, la instalación, los módulos y el enlace estático. El SDK de Alpine
no incluye los runtimes de ASan y TSan. En todos los entornos descomprime
el paquete en otro prefijo y compila y ejecuta un proyecto nuevo.

### Publicar una versión

Para ensayar, ejecuta **Actions → Celta → Run workflow**. Los cinco archivos
`.tar.xz` quedan como artefactos de la ejecución. En local,
`sh packaging/check.sh <prefijo>` genera y prueba el paquete de esta máquina en `dist/`.

El envío de una etiqueta `vX.Y.Z` que coincide con la versión de
[CMakeLists.txt](CMakeLists.txt) activa la publicación tras las pruebas.
Por ejemplo, para `v0.1.2` el workflow crea en GitHub una release con
`SHA256SUMS`, `celta-0.1.2-macos-arm64.tar.xz` y los paquetes
`celta-0.1.2-{linux,alpine}-{x86_64,aarch64}.tar.xz`. Publica en GHCR
`ghcr.io/adriangs1996/celta:0.1.2` (glibc) y
`ghcr.io/adriangs1996/celta:0.1.2-alpine` (musl), ambas para amd64 y arm64.

**Primera publicación.** GitHub crea el paquete de GHCR con
[visibilidad privada](https://docs.github.com/en/packages/working-with-a-github-packages-registry/working-with-the-container-registry#pushing-container-images).
En **Packages → celta → Package settings** cambia la visibilidad a pública
para que Telar pueda descargar las imágenes sin credenciales. Si la comprobación
de acceso anónimo falla, vuelve a ejecutar el trabajo `publish`. El workflow
usa el `GITHUB_TOKEN` del repositorio.

## Compilar y probar

Necesitas macOS o Linux, CMake 3.21 o posterior, Python 3 y el
[SDK de LLVM Clang 23.1.5](https://github.com/llvm/llvm-project/releases/tag/llvmorg-23.1.5).
Descarga el archivo `LLVM-23.1.5-…tar.xz` de tu plataforma. En macOS
necesitas también las herramientas de línea de comandos de Xcode.
En Linux puedes consultar las dependencias en el [Dockerfile](packaging/Dockerfile).

Desde la raíz del repositorio, indica el directorio descomprimido que contiene
`bin/clang`, `bin/clang++`, las cabeceras y `lib/cmake/llvm`. Si cambias de SDK,
usa un árbol de compilación nuevo.

```sh
export CELTA_LLVM_ROOT=/ruta/al/sdk/llvm
export CC="$CELTA_LLVM_ROOT/bin/clang" CXX="$CELTA_LLVM_ROOT/bin/clang++"
if [ "$(uname -s)" = Darwin ]; then export SDKROOT="$(xcrun --show-sdk-path)"; fi
./install.sh
export PATH="$HOME/.local/bin:$PATH"
celta --version
```

El instalador compila, ejecuta las pruebas e instala el SDK de Celta en
`~/.local`. Incluye los recursos de LLVM para compilar C y Celta.
Puedes [crear tu primer proyecto](#usar-celta-en-un-proyecto) en otra carpeta.

Para [compilar el frontend](#probar-el-frontend-de-celta) usa el árbol completo.
Configura por separado `-DCELTA_SANITIZERS=ON` (ASan y UBSan) y
`-DCELTA_THREAD_SANITIZER=ON` (TSan).

### Trabajar en `std`

`std`, sus pruebas y los ejemplos están escritos en Celta, y los compila el `celta`
instalado sin construir antes Clang.

```sh
cmake --preset std && cmake --build --preset std && ctest --preset std
```

Cuando cambies el lenguaje, o `std` use algo que el `celta` instalado aún no entiende, usa
el árbol completo, que compila `std` con el `celta` recién construido. Es también el que se
publica.

### Probar el frontend de Celta

El [fork de Clang](compiler/README.md) está en `compiler/clang/`. CMake compila
sus bibliotecas con LLVM externo. La primera compilación funciona sin red una
vez instalado el SDK. Para migrar desde el frontend anterior usa un directorio
de compilación nuevo. Las siguientes compilaciones son incrementales.

En macOS y Linux necesitas Python 3, las bibliotecas de
LLVM con LLVMSupportLSP, `llvm-tblgen`, `clang-tblgen` y LLD (`ld64.lld` o
`ld.lld`). Con el [entorno de compilación](#compilar-y-probar) preparado, ejecuta desde la raíz

```sh
cmake -S . -B build/celta -DCMAKE_BUILD_TYPE=Debug
cmake --build build/celta --parallel "$(getconf _NPROCESSORS_ONLN)"
ctest --test-dir build/celta --output-on-failure --no-tests=error
```

Lista las pruebas con `ctest --test-dir build/celta -N`. Para ejecutar una selección,
usa `ctest --test-dir build/celta -R 'patrón' --output-on-failure --no-tests=error`.

Para probar el panel desde la línea de comandos, ejecuta

```sh
export PATH="$PWD/build/celta/bin:$PATH"
celta --version
celta format --check examples/panel.c
celta check examples/panel.c
celta emit-llvm examples/panel.c -o build/celta/panel.ll
celta compile examples/panel.c -O2 -o build/celta/panel.o
celta cc build/celta/panel.o build/celta/libcelta_std.a -o build/celta/panel
build/celta/panel
```

Cada acción de compilación procesa una unidad. Admite opciones de Clang después del
archivo y busca `<std/…>` en `../include` respecto al ejecutable. Enlaza con
`celta cc`, que genera las [versiones de los genéricos](docs/interfaz-y-codigo.md) y
llama al enlazador del SDK de C. Las guarda en la caché del usuario o en
`CELTA_CACHE_DIR`. Para instalar el binario, las cabeceras y la biblioteca en
un prefijo privado, ejecuta `cmake --install build/celta --prefix "$PWD/build/prefix"`.
Mueve siempre el prefijo completo, incluido el ejecutable interno `libexec/celta-compiler`.

`./install.sh "$prefix"` construye e instala el SDK desde fuentes. Si solo quieres
recompilar e instalar `std` con un `celta` existente, usa un árbol de compilación
nuevo y pasa `"-DCMAKE_C_COMPILER=$celta;cc"` después del prefijo. Con esa opción
el frontend y los recursos de `celta init` quedan fuera de la instalación.

Cada acción de compilación localiza el SDK externo
con `CELTA_LLVM_ROOT`. Si falta esa variable usa el que incluye la instalación, que
`install.sh` copia con `-DCELTA_BUNDLE_SDK=ON`, y si no hay ninguno busca `clang` en `PATH`.
El driver verifica la revisión de LLVM. El paquete ya no incluye los ejecutables
`clang` y `clang++`. Usa un prefijo limpio para que no queden copias de una
instalación anterior. El sistema aporta el SDK del destino y el ensamblador
para archivos `.s` y `.S`. En macOS aporta también el enlazador. El formato
funciona sin buscar el SDK.

```sh
celta cc -fcelta examples/panel.c build/celta/libcelta_std.a -o build/celta/panel
celta cc -std=c23 -c cliente.c -o cliente.o
```

`celta cc` compila C dentro de `celta-compiler` para Darwin y Linux. La opción
`-fcelta` activa las extensiones y define `__CELTA__` para C23. Las acciones
`compile`, `check` y `emit-llvm` ya las activan. El frontend admite preprocesado,
dependencias, cabeceras precompiladas, ensamblador, LLVM IR y objetos. Conserva
los avisos del compilador, incluidos los de seguridad de memoria. Se han retirado
`--analyze`, SSAF, plugins del frontend, reescritura de inclusiones, OpenMP,
OpenACC y compilación para GPU.

En un enlace manual mixto, compila cada fuente C++ u Objective-C con su
compilador y pasa los objetos a `celta cc`. Para enlazar con la biblioteca
estándar de C++ usa `celta cc --driver-mode=g++`.

### Consumir Celta con CMake

`celta init` prepara lo que sigue. Para hacerlo a mano, en un árbol nuevo selecciona el
driver antes de configurar el proyecto.
Usa un prefijo que incluya el frontend y conserva el SDK de LLVM seleccionado.

```sh
prefix="$PWD/build/prefix"
cmake -S cliente -B build/cliente "-DCMAKE_C_COMPILER=$prefix/bin/celta;cc" \
  -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_CXX_COMPILER="$CXX"
cmake --build build/cliente
```

```cmake
find_package(CELTA 0.1 REQUIRED)
add_executable(panel panel.c source.c)
target_link_libraries(panel PRIVATE CELTA::std)
```

También se puede usar `add_subdirectory` en lugar de `find_package`.
Con `celta cc`, enlazar `CELTA::std` activa `-fcelta` solo en las unidades C
del objetivo. Con otro compilador de C, `find_package` se detiene y lo explica. El [proyecto de prueba](tests/celta/cmake/)
comprueba ambos modos de distribución y dos objetivos independientes.

El [ejemplo del cliente CMake](tests/celta/cmake/panel.c) usa un vector y
un heap. Para enlazar a mano incluye la biblioteca estática tras el cliente.

```sh
"$prefix/bin/celta" cc -fcelta tests/celta/std/collections.c \
    "$prefix/lib/libcelta_std.a" -o build/collections
build/collections
```

### Usar el editor

En LazyVim o lazy.nvim basta con el plugin que trae la instalación.

```lua
return {
  { dir = "~/.local/share/celta/neovim", name = "celta", opts = {} },
}
```

El [plugin](editors/neovim/README.md) reconoce los archivos de Celta, arranca el servidor,
resalta y formatea. `:checkhealth celta` comprueba la instalación.

El servidor necesita saber cómo se compila cada archivo. Usa el `compile_commands.json` de la
raíz o, si no está, el del último árbol configurado en `build*/`, `out*/` o una carpeta
dentro de ellas. `celta lsp --where` muestra cuál. Si no hay ninguno arranca con opciones por
defecto, que son `std` y la carpeta `include/`, lo avisa una vez y adopta la base cuando
aparece. Hasta entonces solo conoce los archivos abiertos. `celta init` lo deja preparado, y en otros
proyectos de CMake usa `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`.

Configura el cliente LSP para invocar `celta lsp` desde esa raíz, o `celta lsp
directorio` si la base está en otro sitio. El servidor habla por entrada y
salida estándar y no necesita el SDK de LLVM, porque la instalación incluye las
cabeceras internas de Clang. Si la base nombra otro `celta`, el servidor ejecuta
ese, para analizar con la misma versión que compila el proyecto. Con
`CELTA_LSP_PROJECT=1` se queda el instalado. Abre solo proyectos de confianza.
Las pruebas del protocolo requieren Python 3.

El servidor publica los diagnósticos con su rango, sus notas y las correcciones
del compilador. Ofrece definiciones, tipos, implementaciones, referencias,
símbolos del proyecto, jerarquía de llamadas, ayuda de parámetros, nombres de
los argumentos y formato de un fragmento. El renombrado cambia también los
archivos cerrados. Se niega con las macros, con los nombres que escribe una
macro y con los de fuera del proyecto. Avisa si el nombre aparece en un archivo
con errores o que no es de Celta, porque ahí el índice no puede decidir. Una
cabecera sin comando propio usa el de una fuente cercana de la base. El formato
coincide con `celta format -`.

El índice cubre todo el proyecto. La primera vez analiza en segundo plano todas
las fuentes de Celta, y después solo lo que cambia de contenido, también cuando
otro programa escribe los archivos o cambia la rama. Vive en `~/.cache/celta/index`
o en `CELTA_CACHE_DIR/index`, separado por versión del compilador. Los árboles de
trabajo de un mismo repositorio lo comparten. Se retiran las entradas sin uso
durante 30 días y las más antiguas a partir de 2 GB. Puedes borrarlo cuando
quieras y no hace falta guardarlo en Git.

`celta cc -fcelta -fcelta-index` deja las entradas de lo que compila, y así el
editor encuentra el trabajo hecho. El objeto es idéntico con la opción y sin
ella, y un fallo al escribir el índice no afecta a la compilación. Está apagada
por defecto. Actívala solo en la configuración de desarrollo, por ejemplo con una
opción de tu proyecto que la integración continua deje en `OFF`.

```cmake
option(PROYECTO_INDEX "Deja el índice del editor al compilar" OFF)
if(PROYECTO_INDEX)
    target_compile_options(panel PRIVATE $<$<COMPILE_LANGUAGE:C>:-fcelta-index>)
endif()
```

En Neovim, pulsa `K` sobre una interfaz para ver sus operaciones, sobre una
estructura para ver sus campos o sobre una función para consultar su firma.
La ayuda incluye el comentario que precede a la declaración. Si faltan
operaciones en un bloque `impl`, usa `gra` (en LazyVim, `<leader>ca`) dentro
del bloque. La acción conserva los métodos existentes y añade los pendientes.
Sustituye cada `__builtin_trap(); // TODO` antes de usar la implementación.

El resaltado semántico distingue interfaces, métodos y parámetros genéricos.
El autocompletado ofrece los nombres de un espacio o las funciones de un tipo
tras `::`, los campos y métodos de cualquier expresión tras `.` o `->`, y las
variables, funciones, tipos y macros visibles al escribir un nombre. Las macros
tienen definición, referencias y ayuda.

Con `CELTA_BUILD_FRONTEND=ON`, el SDK instala el [módulo de Neovim](editors/neovim/),
el parser de Tree-sitter y las consultas de resaltado, sangría, plegado y
ámbitos. La compilación usa el parser C generado y funciona sin Node.js.
Sin gestor de plugins añade a tu configuración Lua la ruta de la instalación.

```lua
vim.opt.runtimepath:prepend(vim.fn.expand("~/.local/share/celta/neovim"))
require("celta").setup()
```

El módulo asigna el tipo de archivo `celta` al reconocer la sintaxis de Celta,
una unidad compilada con `-fcelta` o una cabecera cuyas fuentes más cercanas
son todas de Celta. Así puede convivir con clangd.
Activa el resaltado, ejecuta `celta format -` al guardar y ofrece `:CeltaFormat`.
El LSP usa la base de compilación de la raíz y Neovim pide confirmar la confianza
en ella. Puedes indicar otro directorio con `build_dir`. Consulta las [opciones y pruebas](editors/tree-sitter-celta/README.md).

Para comprobar la integración desde las fuentes ejecuta desde la raíz

```sh
sh editors/check.sh build/celta/bin/celta
```

### Formatear Celta

`celta format` incorpora el [estilo de C++ de Telar](tools/celta/format/telar-style.inc).
El mismo binario aplica las mismas reglas en todos los proyectos. Ignora los
archivos `.clang-format` y rechaza opciones de estilo. Conserva los saltos de
línea que permite Telar al dejar libre el ancho de columna.

Cuando el nombre de un parámetro genérico solo aparece como tipo directo de
un argumento, el formateador puede sustituirlo por su interfaz. Por ejemplo,
`generic<W: std::Writer> void send(W* out);` se escribe
`void send(std::Writer* out);`. Cada aparición admite un tipo independiente.
[Las reglas de deducción](CELTA-design.md#4-restricciones-de-interfaz)
explican cuándo conservar el nombre.

En fuentes Celta convierte `p->campo` y `p->metodo()` en `p.campo` y `p.metodo()`.
Conserva las flechas de directivas del preprocesador, comentarios, literales y
zonas con `clang-format off`. Usa `celta format` solo en fuentes Celta. Un cliente
C23 que incluya una cabecera compartida sigue necesitando `->` para punteros.

```sh
celta format examples/panel.c include/std/*.h
celta format --check examples/panel.c include/std/*.h
celta format - < examples/panel.c
```

Con rutas, reemplaza cada archivo regular que cambie una vez completado su
formato. Se detiene ante un error y conserva los cambios anteriores. Con
`-` lee de la entrada estándar y escribe en la salida estándar. `--check`
solo comprueba el formato. Devuelve 0 al completar la operación, 1 si la
comprobación detecta diferencias y 2 por uso incorrecto o error.

### Biblioteca y migración de consumidores

`std` solo se usa desde Celta. Un archivo en C, C++ u Objective-C llama a funciones C
ordinarias que tu proyecto define en un archivo Celta. Las cabeceras `<cdelta/...>` y los
nombres `cdelta_*` han desaparecido sin alias. La [tabla de
migración](docs/contratos.md#7-migración) recoge las sustituciones.

Para actualizar una instalación elige un prefijo limpio y recompila los clientes.
El instalador rechaza un prefijo que conserve componentes retirados. Usa
`CELTA_BUILD_TESTING=OFF` para omitir `CELTA::testing` y su cabecera.
En un enlace manual pon `-lcelta_testing` antes de `-lcelta_std` si lo utilizas.

Las interfaces y colecciones que dependían del plugin se sustituyen por
[`std`](docs/std.md) en las unidades compiladas con `celta cc -fcelta`.
[vector.c](examples/vector.c) recibe un allocator genérico y libera el almacenamiento
con el mismo contexto. [io.c](examples/io.c) prepara un número una vez y reanuda
la escritura tras aceptar un dígito. [draft.c](examples/draft.c) conserva una
copia del borrador mientras recupera la memoria temporal.

El [cliente de E/S](tests/consumer/effects.c) ejecuta `echo_one` directamente
y en un hilo con `io.async`. Los contextos pertenecen al cliente.
Si el destino se bloquea, conserva el byte leído y reanuda solo la escritura.

El [cliente de datos](tests/consumer/data.c) combina [texto, UTF-8, índices y campos binarios](docs/contratos.md#9-datos-prestados).
El [cliente de sistema](tests/consumer/system.c) usa [recursos locales](docs/contratos.md#10-recursos-locales)
para leer un campo fragmentado, enviar el resultado de un trabajo por un socket y leer el campo siguiente en un hilo. La sesión conserva los bytes mientras espera.

Para comprobar la distribución, construye primero el frontend en `build/celta`
o exporta `CELTA` con la ruta absoluta de `celta` de esta revisión.
Desde la raíz, `sh tests/consumer/package.sh "$(mktemp -d)"` prueba dos prefijos
trasladados y el consumo desde fuentes. Incluye la carga de un módulo PIC
con los tres allocators, comprueba sus dependencias y verifica que solo exporta `celta_capture`. La [lista de exportaciones](tests/consumer/CMakeLists.txt) pertenece a ese módulo. Cada aplicación elige su propia ABI. `install.sh` desactiva
los sanitizadores de una caché anterior salvo opción explícita.

## Trabajar con agentes

Este repositorio y los proyectos creados con `celta init` usan la misma
[skill de Celta](skills/celta/SKILL.md). El comando copia la versión instalada en
`.agents/skills/celta/` y la enlaza desde `.claude/skills/`.
Las [reglas de desarrollo de Celta](AGENTS.md) se quedan en este repositorio.

La prueba `celta.frontend.T-03` comprueba la creación y actualización de proyectos.
`celta.frontend.V-03` comprueba el formato, compila y ejecuta los ejemplos de la
skill con el SDK trasladado. El ejemplo de pruebas requiere `CELTA_BUILD_TESTING=ON`.

## Licencias

El código propio de Celta, incluido el compilador, la biblioteca `std` y las
herramientas, se distribuye bajo la [licencia MIT](LICENSE). Puedes usarlo
para crear y distribuir programas comerciales. Conserva el aviso de copyright
y la licencia al distribuir copias o partes sustanciales de Celta.

El [frontend](compiler/README.md#qué-conservamos-de-clang) deriva de
[LLVM](compiler/LICENSE.TXT) y [Clang](compiler/clang/LICENSE.TXT).
Ese código conserva sus licencias y los archivos modificados llevan un aviso.
La gramática de C y las cabeceras de [Tree-sitter](editors/tree-sitter-celta/LICENSE)
conservan sus avisos MIT. La [configuración de formato de Telar](tools/celta/format/telar-style.inc)
comparte el aviso de copyright y la licencia MIT de Celta.
