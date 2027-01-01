# Build nativo de Celta con `build.c`

El [informe de las entregas 0 a 5](resultados-build-nativo.md) recoge la implementación,
las mediciones nuevas y los criterios pendientes. Se conserva debajo el plan original
para poder contrastar sus previsiones con lo medido.

**Objetivo de producto.** Con el SDK instalado, un proyecto nuevo se compila con `celta build`.
La definición del proyecto, el grafo, la planificación y las decisiones incrementales se escriben
en Celta. Ninguno de esos pasos necesita CMake, Ninja, archivos generados por ellos ni una
configuración previa. Telar en su rama `c23` es la prueba de aceptación.

**Objetivo de rendimiento propuesto.** Bajar primero de 18 s y después de **15 s** para
todo Telar Release en el M3 de ocho núcleos, conservando el comportamiento y rendimiento
del programa. Los 12 s son un escenario de investigación. Son metas pendientes de medir.
La referencia histórica de 21,09 s ya usaba el planificador de Celta.

**Primeras decisiones.** Medir el flujo actual y congelar los productos de referencia.
Construir primero `memory → text → json` en la ruta nativa. En paralelo, desglosar
el coste de análisis en Terminal y el servidor con el compilador actual. Reordenar
tareas ahorraría como máximo 0,33 s en el perfil disponible. El escenario de
14,82 s requiere acelerar 1,70× el análisis, LLVM por objeto y el enlazador a la vez,
antes de sumar los costes nuevos. La integración por sí sola no acredita esa mejora.

1. [Experiencia y arquitectura](#experiencia-y-arquitectura)
2. [Entregas y pruebas de aceptación](#entregas-y-pruebas-de-aceptación)
3. [Cuánto se puede ganar](#cuánto-se-puede-ganar)
4. [Experimentos de rendimiento](#experimentos-de-rendimiento)
5. [Protocolo de medición y cierre](#protocolo-de-medición-y-cierre)

## Experiencia y arquitectura

Interfaz propuesta para un proyecto nuevo, una vez instalada la herramienta.

```sh
celta init hola
cd hola
celta build
celta test
celta build --release -j8
```

`build.c` es código Celta ordinario. La siguiente API es una propuesta. El SDK incluye la
declaración de `build` y aporta el `main` del programa de configuración.

```c
#include <celta/build.h>

void build(celta::Build* b) {
  auto core = b.static_library(b"core");

  core.source(b"src/core.c");

  auto app = b.executable(b"hola");

  app.source(b"src/main.c");
  app.link(core);

  auto tests = b.test(b"core_tests");

  tests.source(b"tests/core.c");
  tests.link(core);
}
```

`celta build` alcanza el ejecutable y su biblioteca. `celta test` alcanza el binario de
prueba, lo ejecuta y propaga su estado. El orden de declaración no fuerza barreras entre
tareas independientes. En Telar, `celta build --release --target telar-runtime` debe poder
omitir la GUI. La comparación de rendimiento usa siempre el conjunto completo.

### Frontera entre el proyecto y el compilador

1. **Arranque.** Mantener el [bootstrap de Clang y LLVM](../compiler/CMakeLists.txt).
   Con el `celta cc` recién construido, compilar [`std`](../src/std/CMakeLists.txt),
   la biblioteca de configuración y el motor de build. Usar el patrón de
   [`celta_native`](../cmake/CELTANative.cmake). No se invoca `celta build` para crear su
   primera versión. CMake sigue disponible para construir el SDK y para clientes existentes.
2. **Motor del SDK.** Instalar la API en `include/celta/build.h` y los cuerpos en
   `tools/celta/build/`. Para evitar una dependencia circular, el driver carga el motor
   compilado en Celta desde una ruta fija de su propio `libexec`. Una entrada con ABI de C
   recibe la versión, el tamaño de la tabla y las funciones del driver. Comprobar la ABI
   antes de llamar. Pasar identificadores opacos, buffers con tamaño y códigos de error.
   Cada lado libera lo que reserva. Mantener tipos de LLVM y genéricos dentro de su binario.
3. **Configuración.** El motor compila y enlaza `build.c` para la máquina anfitriona con la
   biblioteca del SDK. La clave incluye sus inclusiones, el compilador, la biblioteca y
   las opciones del anfitrión. Ejecutar el programa en un hijo una vez por invocación.
   Pasarle el destino y el perfil como datos. Así, una opción del destino jamás se deduce
   de las macros de plataforma del programa de configuración.
4. **Transferencia.** El hijo entrega las declaraciones por un descriptor dedicado.
   Usar registros privados con versión y longitudes comprobadas, siguiendo
   [`wire.h`](../compiler/frontend/wire.h), [`std::Descriptor`](../include/std/descriptor.h)
   y [`std::read_le`](../include/std/binary.h). El contexto copia nombres y rutas,
   conserva el primer error y rechaza el plan entero ante fallo de reserva, diagnóstico
   fatal, salida incompleta o terminación anómala. Liberar el contexto al terminar.
5. **Ejecución.** El motor valida y expande el grafo. Celta decide qué lanzar y cuándo.
   El puente de C++ aporta los servicios ya implementados de Clang, LLVM y el grupo
   de trabajadores. Las unidades C y Celta compatibles se compilan dentro de
   `celta-compiler`. Los procesos externos reciben argumentos separados y entorno explícito.
   El código del proyecto se ejecuta con los permisos del usuario. El proceso hijo
   separa el estado del compilador, pero no ofrece aislamiento de seguridad.

La caché guarda el **ejecutable de configuración**. Reevaluar `build.c` permite detectar
lecturas de archivos, entorno o catálogos que cambian sin editar el propio programa.
Cachear el grafo completo exigiría demostrar que se conocen todas sus entradas.
El editor solo lee los datos publicados por una invocación explícita de confianza.

### Código que se conserva

| Código actual | Trabajo del build nativo |
|---|---|
| [`build.cpp`](../compiler/driver/build.cpp) | Separar `exportPlan`, `readCommands` y `readEdges` del resto. Conservar la conducta de `prioritize`, `precompile`, `shareNativeObjects` y `execute` mediante pruebas de paridad. |
| [`compiler.cpp`](../compiler/driver/compiler.cpp) | Reutilizar `runInvocation`, el SDK, los diagnósticos y el modo trabajador de `batch`. Mantener las restricciones de indexado, entrada estándar y salidas. |
| [`program.cpp`](../compiler/driver/program.cpp) | Extraer el seguimiento de archivos y búsquedas fallidas de `Snapshot`. Reutilizar las comprobaciones de contenido y los costes históricos donde proceda. Los grupos de IR de un ejecutable tienen otras reglas de extracción que una biblioteca. |
| [`cache.cpp`](../compiler/frontend/cache.cpp) | Reutilizar directorio, huellas y publicación atómica. Añadir la identidad de las herramientas y bibliotecas que no cubre `compilerStamp()`. |
| [`link.cpp`](../compiler/driver/link.cpp) y [`instances.cpp`](../compiler/frontend/instances.cpp) | Mantener `addInstances`, la resolución por enlace, la caché de especializaciones y el escritor de archivos de LLVM. |
| [`std`](std.md) | Usar `Vector`, `HashMap`, `Bytes` y memoria con propietario explícito. Reutilizar el grupo de hilos existente. La cola de `std` admite un productor y un consumidor. |

## Entregas y pruebas de aceptación

Cada entrega termina con una comprobación reproducible. Las rutas de Telar son relativas
a `../telar-worktrees/c23/`. Mantener sus cambios locales y trabajar en una copia para
las pruebas que editan fuentes o reemplazan productos.

### 0 · Fijar la referencia y el medidor

- [ ] Registrar revisión y diferencias locales de ambos repositorios, versión del SDK real,
  máquina, CPU disponibles, bibliotecas y opciones efectivas por unidad. Al preparar el plan,
  Telar estaba en `c5cb26beb` con cambios locales. La serie histórica venía de una copia de
  `5f1cd59f4` con cambios y códecs separados. Volver a medir antes de comparar.
- [ ] Adaptar el medidor local de `build/telar-pr1/accel/` al esquema de
  [`tests/perf/compile.py`](../tests/perf/compile.py). Registrar por tarea identificador,
  predecesores, tipo, prioridad, trabajador, tiempo monotónico, CPU por fase, procesos
  hijos, caché y causa de invalidación. Separar configuración, planificación y ejecución.
- [ ] Guardar el inventario de referencia como datos de prueba. Incluir órdenes efectivas
  después de PCH y ThinLTO, miembros y orden de cada archivo, símbolos, huella del
  protocolo, destinos y contenido de los paquetes. Prohibir usar ese inventario como
  entrada del build nativo.

**Salida.** El simulador reproduce el perfil sin cambios con un error inferior al 1 %.
Se publica una serie actual sin instrumentar y otra traza separada. No se asigna a Celta
ningún ahorro de la antigua configuración de CMake dentro de los 21,09 s.

### 1 · Primer proyecto desde el SDK

- [ ] Añadir la carga del motor, la biblioteca del anfitrión y un objetivo ejecutable.
  Actualizar [el lanzador](../tools/celta/main.cpp), el driver, la instalación y la ayuda.
  Reservar `--target` para seleccionar un producto. Conservar `celta build <directorio>`
  para el adaptador de proyectos CMake existentes. Un error de `build.c` nunca activa
  ese adaptador.
- [ ] Compilar un ejecutable Celta con `std` mediante `celta cc`, desde un prefijo trasladado
  y en una ruta con espacios. Verificar que cambiar un encabezado del script lo recompila
  y que cambiar solo una fuente del programa reutiliza el ejecutable de configuración.
- [ ] Probar memoria insuficiente, plan truncado, ABI incompatible, error del hijo y un
  destino distinto del anfitrión. Ningún fallo publica un producto válido nuevo.

**Salida.** Un `build.c` escrito a mano construye y ejecuta el ejemplo del SDK en una
máquina sin CMake ni Ninja. El comando existente `celta cc` funciona aun sin el motor.

### 2 · Grafo y ejecución en Celta

- [ ] Representar por separado los productos y sus acciones concretas. Empezar por objeto,
  biblioteca estática, enlace, prueba y archivo generado. Distinguir dependencia de
  contenido y dependencia de orden. Admitir varias salidas de una acción. Conservar la
  secuencia de entradas del enlazador, incluidas las repeticiones necesarias.
- [ ] Completar el ejemplo e implementar `celta test` con el mismo grafo. Ejecutar las
  pruebas seleccionadas incluso cuando el ejecutable ya esté al día. Propagar fallos,
  señales y diagnósticos. Comprobar que la compilación normal no ejecuta pruebas.
- [ ] Validar antes de producir archivos. Rechazar ciclos mostrando la cadena, objetivos
  inexistentes, productores duplicados, rutas que escapan del árbol mediante `..` o
  enlaces simbólicos y colisiones con entradas. Aceptar salidas existentes solo si
  pertenecen al estado del build. Nunca borrar archivos ajenos.
- [ ] Portar al motor en Celta las políticas de planificación del driver y comprobarlas
  contra [D-05](../tests/celta/build.sh). Alimentar el mismo ejecutor desde el adaptador
  antiguo y eliminar las políticas duplicadas al alcanzar paridad. Mantener `-jN`,
  prioridades, enlaces en cuanto están listos y parada ordenada al primer fallo.
- [ ] Construir las opciones desde los datos del objetivo. Para PCH agrupar por cabecera
  C, entorno de macros, destino, rutas ordenadas y opciones compatibles. Preservar el
  umbral actual de cuatro fuentes. Para compartir objetos nativos conservar las
  exclusiones de instrumentación y la decisión por biblioteca. Conservar un miembro
  por objeto, símbolos débiles y extracción selectiva de archivos `.a`.
- [ ] Integrar C23, Celta, dependencias públicas y privadas, opciones por fuente,
  `-fPIC`, objetos de terceros y módulos dinámicos conforme los necesite Telar.
  Mantener los enlaces complejos, Objective-C y el indexado en procesos independientes
  mientras tengan estado global. Usar `celta cc` para resolver genéricos al enlazar.

**Salida.** Dos programas y una prueba comparten una biblioteca. Con `-j1` y `-j8`
coinciden las entradas, los símbolos y el resultado. Una orden generadora con dos
salidas se ejecuta una vez. Un fallo bloquea consumidores, espera a trabajadores en curso
y permite reintentar. Pasan también [programa](../tests/celta/program.sh),
[enlace separado](../tests/celta/separate-link.sh) y [ABI](../tests/celta/abi.sh).

### 3 · Incremental correcto, incluido el enlace

- [ ] Guardar por acción la versión del formato, identidad de las herramientas, destino,
  opciones y entorno relevante, directorio, rutas ordenadas, contenido de las entradas,
  búsquedas negativas y huellas de todas las salidas. La clave del enlace incluye objetos
  y bibliotecas en orden, scripts, SDK, bibliotecas resueltas y opciones de genéricos.
  Si es imposible conocer todas las entradas, repetir esa acción.
- [ ] Para un generador, declarar entradas y salidas. Si cambia un generador pero sus
  productos conservan el contenido, detener la propagación. Las dependencias de orden
  solo condicionan la disponibilidad. Una ejecución correcta actualiza su manifiesto al
  final. Usar temporales, exclusión entre escritores del mismo árbol y recuperación
  ante estados incompletos. No reemplazar un ejecutable válido por un enlace fallido.
- [ ] Probar una edición con tamaño y fecha conservados, una cabecera que aparece antes en
  la búsqueda, borrado de una salida secundaria, cambio de SDK en la misma ruta, cambio
  de flags y de orden de bibliotecas, corrupción de caché, cancelación y dos procesos.
  Incluir avisos, macros de tiempo y cambios de una definición genérica separada.

**Salida.** La segunda invocación sin cambios ejecuta la configuración y hace **cero**
compilaciones, archivados y enlaces del proyecto. Cada edición produce lo mismo que
reconstruir en un árbol vacío. Medir sin cambios, fuente, cabecera privada, cabecera
pública, `build.c` y biblioteca externa por separado.

### 4 · Migrar Telar C23 por productos ejecutables

El `build.c` de Telar compone funciones por familia de módulos. Las decisiones sobre
`banned.h`, la biblioteca de memoria, el catálogo y las exportaciones del SDK pertenecen
a Telar. La biblioteca de build ofrece mecanismos generales.

| Orden | Cambio en Telar | Prueba que desbloquea el siguiente paso |
|---|---|---|
| 4.1 | Portar `modules/flags.txt`, la semántica de `cmake/CeltaBuild.cmake`, C23, macros por unidad, inclusiones públicas y privadas y las variantes de `std`. Construir `memory → text → json`. | Ejecutar `json.read`, `memory.celta` y el consumidor C de la biblioteca PIC. Comparar opciones efectivas, incluidas las trampas aritméticas. |
| 4.2 | Añadir `wire`, `protocol`, `grid_records` y `frames`. Mantener las familias de códecs separadas. Registrar `modules/contract/frames/tools/fingerprint.py`, sus entradas, el listado de archivos y su resultado como dependencia de la compilación. | Misma huella para las mismas fuentes. Probar alta, edición y baja de un archivo. Pasan las pruebas de protocolo y se rechaza una sonda incompatible. |
| 4.3 | Incorporar las dependencias externas preparadas, `VERSION`, CLI, gateway, runtime y aplicaciones. Implementar los generadores y las copias del catálogo y los manifiestos con acciones explícitas. | Construir por separado `telar`, `telar-gateway` y `telar-runtime`. Ejecutar la CLI y su sonda con `tools/isolated`. Comprobar paquetes, permisos y rutas. |
| 4.4 | Portar escritorio, vistas y Terminal. En macOS usar el compilador Objective-C seleccionado, ARC, frameworks y sysroot. En Linux respetar la variante sin ventana y la generación de fuentes de Wayland cuando proceda. | El producto `whole` contiene binarios, vistas, aplicaciones y recursos. Las pruebas de runtime y GUI usan un entorno aislado. |
| 4.5 | Trasladar `modules/packages/sdk/ffi.cmake`. Mantener filtros de objetos, archivos nativos del SDK, dos enlaces de genéricos, enlace reubicable y listas de exportación. Hacer que el driver declare el archivo de instancias de cada enlace en vez de recorrer un directorio de caché. | Verificar nombres y ABI de las exportaciones, cabeceras públicas y clientes C, Echo y Terminal. Contrastar el inventario Release completo. |
| 4.6 | Sustituir en la ruta nativa las recetas de `cmake/managed_build.cmake` y el arranque de `tools/build`. Conservar versiones, integridad, licencias, bloqueo y claves de caché. Usar las fuentes fijadas de FreeType y HarfBuzz, el compilador C++ externo donde corresponda, las recetas de OpenSSL, zlib y SQLite y el flujo de Ghostty. | Reconstruir desde una caché de dependencias vacía sin CMake ni Ninja. Repetir con artefactos preparados y sin red. Cronometrar la preparación aparte. |

Los 21,09 s presuponen dependencias ya disponibles. La entrega 4.6 impide que esa
convención de medida oculte una dependencia obligatoria de instalación. Se mantienen
el SDK del sistema, el enlazador y las herramientas de terceros que sus fuentes requieran.

### 5 · Adopción por las herramientas

- [ ] Cambiar [`celta init`](../tools/celta/init.cpp) para crear `build.c` y `src/main.c`
  en proyectos nuevos. Conservar código existente, `CMakeLists.txt`, personalizaciones y
  el contrato de `--update`. Actualizar plantillas, instalación, ejemplos, README de raíz
  y del compilador, la skill compartida y pruebas T-03 y V-03.
- [ ] Emitir `compile_commands.json` de las órdenes efectivas, incluidas las variantes de
  un archivo y la configuración del anfitrión para `build.c`. Usar la búsqueda de
  [`database.cpp`](../tools/celta/database.cpp). Probar `celta lsp --where`, recarga,
  encabezados y Neovim sin ejecutar el proyecto al abrirlo ni pisar una base ajena.
- [ ] Migrar en Telar las consultas de `cmake/celta/{build_tree,abi,artifacts,verify}.py`,
  `tools/tests/test_celta_build.py`, recetas de `just`, comandos de CI y pruebas que
  invocan CTest o consultan Ninja. Leer de la base de compilación y del inventario de
  productos. Mantener el adaptador de CMake para sus consumidores externos.
- [ ] Separar la etapa que construye el compilador de la imagen de consumo en
  [`packaging/Dockerfile`](../packaging/Dockerfile). Probar SDK instalado y trasladado
  en Linux y macOS. El conjunto nativo de pruebas se ejecuta aunque D-05 omita Ninja.

**Salida.** Desde un checkout limpio y sin árboles heredados, compilar el ejemplo y
Telar, repetir sin cambios, editar una cabecera y ejecutar pruebas. Comprobar que no
existen `cmake`, `ctest` ni `ninja` en la imagen de consumo, tampoco bajo `.toolchain`.
Verificar en la traza de procesos que ningún paso los invoca mediante rutas absolutas.
Conservar la suite de compatibilidad por separado.

## Cuánto se puede ganar

### Referencia y alcance

En la serie local `keep` del 1 de enero de 2027, las tres rondas duraron **21,98,
19,88 y 21,09 s**. La mediana es **21,09 s**. Apple M3, macOS arm64, ocho trabajadores,
Release a `-O3`, códecs separados, PCH de `modules/banned.h`, objetos nativos compartidos
y `memory` en ThinLTO. Los 620 objetos ya compartidos forman parte del punto de partida.

La medición incluye importar el grafo, compilar, enlazar y empaquetar. Excluye la
configuración de CMake, la preparación de bibliotecas externas y las pruebas. Los
registros de esas rondas indican 6,2 s, 2,0 s y 1,6 s de configuración y generación,
respectivamente. Evitar ese paso puede mejorar el tiempo total de uso. No se puede
restar de 21,09 s.

La ejecución instrumentada tardó **22,12 s** y registró **133,21 s de CPU** distribuidos
entre 1.775 tareas. Hubo 13,12 s de solapamiento entre compilación y enlace.
Antes del primer trabajo transcurrieron 0,168 s. Ese tramo incluye importar el grafo.
Después del último transcurrieron 0,030 s. Hay que medir el nuevo coste de compilar y
ejecutar `build.c` incluso si desaparece toda la importación.

Con duraciones fijas, la cota inferior por ocupación de los ocho trabajadores es

```text
F + max(camino crítico, suma de duraciones / 8)
= 0,198 + max(7,169, 172,737 / 8) = 21,790 s
```

Eso deja **0,33 s** de mejora máxima en el perfil de 22,12 s cambiando solo el orden.
La cota cambia si se elimina trabajo, si varía la contención o si cambia el grafo.

### Regla para evaluar cada optimización

Para un componente con fracción `p` del tiempo y aceleración local `k`, Amdahl da
`S = 1 / (1 − p + p/k)`. Para varias fases disjuntas, usamos el modelo de la serie
anterior. El coste fijo queda fuera del reparto y añadimos cualquier coste nuevo.

```text
T₀ = 21,09 s                       F = 0,198 s
pᵢ = CPU de la fase / CPU total    kᵢ = tiempo anterior / tiempo nuevo de la fase
T estimado = F + (T₀ − F) × [1 − Σ pᵢ × (1 − 1/kᵢ)] + coste nuevo
Techo por fase = T₀ / [T₀ − (T₀ − F) × pᵢ]    si kᵢ → ∞ y el coste nuevo es cero
```

El reparto por CPU supone concurrencia efectiva constante. Para contrastarlo,
reducir en cada tarea solo la duración de la fase afectada y volver a ejecutar la
planificación con dependencias, prioridades y ocho trabajadores. Para comparar con
el informe previo, multiplicar el tiempo simulado por `21,09 / 22,12`. La simulación
reproduce 22,118 s sin normalizar. No modela cambios de presión de memoria, la
competencia entre hilos internos del enlazador ni nuevas dependencias. Los dos
modelos orientan qué medir. La decisión final depende del reloj real.

| Fase aislada | CPU (s) | Peso CPU | Techo global por CPU | Amdahl a 2× | Grafo a 2× | Ahorro en el grafo |
|---|---:|---:|---:|---:|---:|---:|
| Análisis y generación de IR | 36,21 | 27,2 % | 1,37× | 18,25 s | 17,47 s | 3,62 s |
| LLVM por objeto | 28,27 | 21,2 % | 1,27× | 18,87 s | 18,19 s | 2,90 s |
| Driver, PCH y frontend restante | 12,76 | 9,6 % | 1,11× | 20,09 s | 19,69 s | 1,40 s |
| Enlazador con ThinLTO | 37,27 | 28,0 % | 1,38× | 18,17 s | 19,98 s | 1,11 s |
| Archivos, Objective-C y otras herramientas | 10,03 | 7,5 % | 1,08× | 20,30 s | 20,12 s | 0,97 s |
| Resolución y enlace de Celta | 8,67 | 6,5 % | 1,07× | 20,41 s | 20,57 s | 0,52 s |

La columna del techo solo vale bajo el supuesto de reparto por CPU. El enlazador
usa varios núcleos simultáneamente. Su peso en CPU lo hace parecer más rentable
que el análisis, pero a igual aceleración la simulación del grafo favorece el análisis.
Los ahorros de filas distintas no se suman.

### Trabajar hacia atrás desde el objetivo

Las tres fases principales suman el 76,38 % de CPU. La tercera columna indica cuánto
trabajo variable tendría que desaparecer en el modelo de Amdahl. Las tres últimas
usan una aceleración común de esas fases para dimensionar el esfuerzo. Dejan el
resto intacto y suponen coste adicional cero.

| Meta | Aceleración global | Trabajo variable a eliminar | Ejemplo local en las tres fases | Amdahl | Grafo |
|---|---:|---:|---:|---:|---:|
| 18 s | 1,17× | 14,8 % | 1,30× | 17,41 s | 17,56 s |
| 15 s | 1,41× | 29,2 % | 1,70× | 14,52 s | 14,82 s |
| 12 s | 1,76× | 43,5 % | 2,50× | 11,52 s | 11,97 s |

El escenario de 15 s deja solo 0,18 s de margen en el grafo para nuevo trabajo
neto. Duplicar únicamente análisis y LLVM por objeto da 16,03 s por CPU y 14,56 s
en el grafo. Esa diferencia obliga a probar la hipótesis antes de comprometer una fecha
o un resultado. Si la nueva referencia cambia, recalcular todos los porcentajes.

## Experimentos de rendimiento

Se pueden empezar tras la entrega 0 con el driver actual y repetir con el nativo.
Cada experimento cambia una sola variable, mide el subconjunto que realmente toca
y vuelve a calcular Amdahl con la nueva traza. La columna de ahorro simulado supone
**duplicar la velocidad de ese subconjunto**, sin repercusiones en las demás tareas.

| Prioridad | Subconjunto observado | CPU del total | Ahorro según Amdahl | Ahorro según el grafo |
|---|---|---:|---:|---:|
| 1 | Análisis de Terminal y `runtime/server` | 5,11 % | 0,53 s | 1,07 s |
| 2 | LLVM por objeto del SDK, protocolo y Lua | 5,27 % | 0,55 s | 0,62 s |
| 3 | Construcción de archivos `.a` | 3,91 % | 0,41 s | 0,59 s |
| 4 | Enlazador de CLI y GUI | 9,02 % | 0,94 s | 0,38 s |
| 5 | Generación de instancias en todos los enlaces | 5,47 % | 0,57 s | 0,41 s |

1. **Cabeceras e IR.** Desglosar los 36,21 s de CPU en lectura, preprocesado, análisis
   semántico y emisión de IR antes de elegir una intervención. Medir repeticiones por
   cabecera y entorno de macros en Terminal y el servidor. Compartir primero los bytes
   inmutables de `Snapshot` y medir el coste de comprobarlos. Para prefijos C compatibles,
   medir PCH adicionales incluyendo su creación. Cada unidad conserva su preprocesador,
   AST y estado semántico. Las cabeceras con interfaces o genéricos de Celta requieren
   reconstruir su registro antes de experimentar con reutilización semántica. Validar
   macros divergentes, orden de inclusión, avisos y diagnósticos.
2. **Trabajo de LLVM.** Separar optimizador (17,27 s CPU), generación de máquina
   (10,11 s) y resto (0,89 s). Medir pases y módulos en SDK, protocolo y Lua.
   Ensayar reutilizar el objeto cuando coincidan el bitcode de entrada, destino,
   opciones, información de depuración y metadatos de Celta. Comparar el coste de
   calcular la clave frente al código generado que se evita. Mantener `-O3` y los
   límites de cada miembro de archivo estático.
3. **Archivos estáticos.** Medir el tiempo de crear procesos, leer objetos y escribir
   índices. Comparar `llvm-ar` con el escritor LLVM que ya utiliza `link.cpp`, con los
   mismos miembros, orden, formato y tabla de símbolos. Separar las dos bibliotecas
   finales del SDK que incluyen trabajo adicional. Probar símbolos homónimos,
   extracción perezosa, bitcode y fuentes con el mismo nombre en directorios distintos.
4. **ThinLTO.** Separar lectura, índice, importaciones, backend y enlace final. Medir
   en CLI y GUI el solapamiento con compilaciones y los trabajos internos de ThinLTO.
   Ensayar un presupuesto común de concurrencia y reutilizar solo resultados de módulos
   con importaciones y resoluciones compatibles. Conservar `memory` en ThinLTO. Si se
   altera la frontera de optimización, verificar el binario resultante en cada consumidor.
5. **Genéricos.** Contar solicitudes, aciertos y generaciones simultáneas de la misma
   especialización. Si hay duplicación real, coordinar una sola generación por clave
   completa entre enlaces. Mantener la resolución, visibilidad y extracción de cada
   binario. El escaneo ocupa apenas el 0,37 % de CPU. Acelerar solo ese tramo al doble
   proyecta unos 0,06 s de ahorro en el grafo.

**Control contra falsas ganancias.** En el perfil hay 1.495 compilaciones de C y
Celta para 1.359 rutas distintas. Entre las 86 fuentes repetidas encontré 119 copias
adicionales de objetos idénticos byte a byte agrupando por fuente. Al retirar `-o`
y ajustar ThinLTO al tipo de objeto real, ninguna pareja tenía la misma orden de la
base de compilación y directorio. La igualdad observada no permite omitir compilaciones
por nombre de archivo. Incluso conservando la copia más barata de cada grupo y
eliminando gratis las demás, el ahorro teórico por CPU sería unos 0,80 s (5,10 s CPU).
Este ahorro se solapa con los de análisis y LLVM.

**Primer ensayo combinado.** Si los experimentos individuales justifican los supuestos,
simular y medir juntos un 25 % menos de tiempo en análisis, un 20 % menos en LLVM por
objeto y un 50 % menos en archivos. Aplicados a la totalidad de esas fases, dan 18,38 s
por CPU y 17,49 s en el grafo. Llegar a 15 s exige extender las mejoras más allá de
las primeras familias de Telar. Reperfilar antes de elegir el bloque siguiente.

## Protocolo de medición y cierre

### Tres relojes separados

| Medición | Inicio y final |
|---|---|
| Ejecución comparable | Desde el arranque del driver con el proyecto preparado hasta el último paquete. Registrar aparte importación o lectura del plan. Sirve para contrastar la serie histórica. |
| **Flujo completo, criterio principal** | Desde el proyecto sin árbol de salida hasta todos los paquetes. En la referencia sumar dentro de cada ronda la configuración de CMake y la ejecución actual. En la ruta nativa incluir compilar, enlazar y ejecutar `build.c` en frío, validar el grafo, compilar y empaquetar. Aplicar aquí las metas de 18 y 15 s. |
| Ciclo de edición | Desde cada invocación hasta que la salida está lista. Separar sin cambios, cada edición y la reconstrucción con cachés calientes. Usar sus propias fracciones de Amdahl. |

Mantener disponibles las mismas dependencias externas en ambas rutas. Publicar otra
medida del arranque sin dependencias preparadas. Una caché caliente o un único
ejecutable constituyen mediciones distintas de la compilación limpia completa.

### Ejecución del ensayo

1. Fijar fuentes, entorno, compilador anfitrión, bibliotecas y SDK de destino.
   Para cada par, crear directorios nuevos y cachés vacías para Celta, el programa de
   configuración, los objetos y ThinLTO. No purgar la caché del sistema operativo.
   Usar exactamente ocho trabajadores en la máquina de referencia.
2. Repetir la referencia con `cmake --preset release`, `TELAR_THIN_LTO=ON` y
   `celta build -j8 --pch="$TELAR/modules/banned.h" --shared-native --keep-thin=modules/base/memory/libmemory.a "$BUILD"`.
   La ruta propuesta ejecuta `celta build --release -j8` en la raíz de Telar. Las
   opciones específicas residen en su `build.c`. Probar primero el mismo compilador
   en ambas rutas para aislar el motor. Medir después cada cambio de compilador.
3. Hacer al menos siete pares intercalados, rotando el orden, sin otra compilación
   simultánea. Publicar muestras crudas, mediana, dispersión, diferencias emparejadas,
   CPU, memoria máxima, bytes, tiempos de CLI y GUI y final del último paquete.
   Si el ruido oculta la mejora, ampliar la serie antes de atribuirla al cambio.
   Recoger perfiles instrumentados aparte.
4. Para cada optimización guardar `fase → fracción afectada → techo → aceleración local
   medida → predicción por CPU → simulación → tiempo real → diferencias de producto`.
   Ante una discrepancia revisar el solapamiento y la traza. Recalcular desde el último
   resultado aceptado. Descartar un cambio que solo desplaza trabajo fuera del cronómetro.
5. En incremental, medir por separado arranque, evaluación de `build.c`, comprobación
   de entradas, acciones invalidadas y enlace. Si el recorrido sin cambios no compila
   ni enlaza, acelerar LLVM tiene fracción afectada cero. Calcular el techo para el
   recorrido de archivos y el programa de configuración antes de introducir una caché
   adicional o un proceso residente.

### Condiciones de aceptación

- **Cobertura.** La traza inicial tiene 756 objetos nativos C/Celta, 739 en ThinLTO,
  10 Objective-C, 80 PCH, 154 acciones de archivo, 19 enlaces y 17 tareas auxiliares.
  Son 17 ejecutables y dos módulos de genéricos. Verificar los productos lógicos y cada
  variante. Documentar cualquier reducción de tareas mediante equivalencia demostrada.
- **Compatibilidad.** Comparar objetos deterministas, miembros extraídos, símbolos
  públicos, dependencias, recursos y huellas. Exigir las mismas listas de exportación
  del SDK (54 y 45 símbolos en la serie), 82 cabeceras, clientes externos y las pruebas
  de `wire`, `protocol` y `frames`. Ejecutar la suite completa de Celta y las pruebas
  de Telar con `tools/isolated`, separadas del Telar instalado y de los datos del usuario.
- **Rendimiento del programa.** Repetir `protocol.random` con semilla `0x7e1a4` y
  2.000 entradas por tipo. Contrastar las 408.000 decisiones con la referencia.
  Para tiempos usar el binario sin instrumentar, calentamiento y 15 rondas intercaladas.
  Medir también arranque de CLI, runtime y latencia de GUI. La variante histórica de
  19,09 s tardaba 64,90 ms en protocolo frente a 45,82 ms con `memory` en ThinLTO.
  Rechazar regresiones reproducibles aunque el build termine antes.
- **Independencia y uso diario.** El flujo completo funciona desde un SDK trasladado con
  CMake y Ninja ausentes, también para una segunda invocación, compilaciones parciales,
  pruebas, recuperación tras fallo y editor. Las pruebas antiguas continúan como control
  mientras existan usuarios del adaptador.

### Procedencia de los cálculos

Se reutilizaron los archivos locales `output/telar-amdahl-series.csv`,
`output/telar-amdahl-resultados.zip` y `output/telar-amdahl-resultado.html`. La duración
por fase y tarea, las prioridades y las dependencias provienen de
`build/telar-pr1/pf-countkeep/`. Los cálculos adicionales usan `parse("countkeep")`
y `model` de `build/telar-pr1/accel/analyze.py` y la agrupación de `rollup.py`.
El CSV de tareas del ZIP conserva la CPU, pero para reproducir exactamente la
simulación hacen falta también los tiempos por fase y las prioridades de la traza.
Son resultados históricos y simulaciones. La primera entrega debe preservar esos datos
en cada nueva serie antes de descartar el árbol de compilación.
