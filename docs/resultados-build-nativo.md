# Build nativo de Celta en Telar C23

Estos son los resultados de las entregas 0 a 5. La [medición posterior del
frontend y el enlace](rendimiento-telar.md) compara el build nativo de esta
serie con la receta optimizada.

**21,54 s** de mediana para un Release limpio de Telar en el M3, con dependencias ya
preparadas. El flujo anterior tarda **25,17 s** contando la configuración de CMake y
**22,58 s** con el árbol configurado. El ahorro es del **14,44 %** o del **4,60 %**,
respectivamente. El objetivo del [plan](plan-build-nativo.md) de bajar de 18 s sigue
pendiente. Los 21,09 s históricos proceden de otras fuentes y ya usaban el ejecutor
paralelo de Celta. La serie nueva no acredita una mejora sobre ese dato histórico.

## Alcance de las entregas

| Entrega | Implementación | Verificación |
|---|---|---|
| 0 | Medidor por parejas, inventario de productos, traza del driver y simulación de planificación | Siete pares sin instrumentación. El modelo reproduce la traza instrumentada con un error del 0,12 % |
| 1 | El SDK compila y ejecuta el `build.c` del proyecto como programa del anfitrión, con una biblioteca y una ABI de C | SDK trasladado, rutas con espacios, cambios de cabeceras, fallos del hijo y del motor. El compilador independiente sigue operativo |
| 2 | Declaraciones, generación del grafo y planificador en Celta. El adaptador antiguo usa el mismo planificador | Bibliotecas, ejecutables, módulos, pruebas, ciclos, salidas duplicadas, generadores con varias salidas, orden de enlace, `-j1` y `-j8` |
| 3 | Estado por acción, seguimiento de lecturas y búsquedas, comprobación de contenido, temporales y bloqueo por árbol | Cero acciones de proyecto sin cambios. Probados cambios de contenido conservando tamaño y fecha, otra cabecera anterior en la búsqueda, daño del estado, fallo de enlace, sustitución del SDK en el mismo prefijo y dos escritores |
| 4 | Telar declara módulos, dependencias, CLI, gateway, runtime, aplicaciones, escritorio, vistas y SDK en `build.c` y `tools/native/` | Inventario Release de macOS, ABI, SDK y protocolo. Compilación Linux sin escritorio y con Wayland. Preparación desde caché vacía de Telar en macOS y compilación sin red en Linux |
| 5 | `celta init`, instalación, documentación, editor, imagen de consumo, recetas de Telar, consultas de productos y verificación | Proyecto nuevo sin CMake, base de compilación con variantes, Neovim, pruebas nativas y traza de procesos en Linux |

El [contrato del SDK](../include/celta/build.h) y la [guía del compilador](../compiler/README.md#compilar-un-proyecto)
describen la API. [project.c](../tools/celta/build/project.c) declara productos y
los transforma en acciones. [schedule.c](../tools/celta/build/schedule.c) valida y
planifica. El [driver C++](../compiler/driver/native.cpp) ejecuta las acciones, verifica
los manifiestos y reutiliza Clang, LLVM y el código de PCH y ThinLTO. El motor de caché
y la lectura del sistema de archivos permanecen en el driver. Las recetas específicas de
proveedores, SDK y Wayland usan también Python en Telar. La configuración ejecuta código
del proyecto con los permisos del usuario en cada invocación.

## Qué se ha medido

Mac Apple M3, ocho trabajadores, macOS 26.6.2 arm64, Celta 0.1.3 local y Clang 23.1.5.
Bases de los dos árboles de trabajo con cambios locales del 1 de enero de 2027:

- Celta en `286505383d8793a4dc58d3b1c0184bbfaed6311a`.
- Telar C23 en `7e3347fb54ba13871c7e3abca106d1d91d16a6f8`.

Se usó una copia de las fuentes de Telar para ambos métodos y el mismo SDK. Cada
ejecución tuvo su propio árbol y caché del compilador. Las dependencias externas estaban
preparadas en los prefijos correspondientes con las versiones fijadas. Las recetas de
ambos métodos difieren y no se presupone identidad binaria de esas bibliotecas. El
orden alternó en cada par. Las correcciones posteriores del banco gráfico y de las
pruebas de Linux se validaron aparte. Se descarta la serie exploratoria anterior a la
corrección del orden de un archivo estático.

| Par | CMake (s) | Adaptador sobre árbol configurado (s) | Suma por ronda (s) | Nativo completo (s) |
|---:|---:|---:|---:|---:|
| 1 | 6,610 | 24,269 | 30,879 | 20,492 |
| 2 | 1,930 | 24,118 | 26,049 | 21,539 |
| 3 | 2,419 | 22,095 | 24,514 | 22,200 |
| 4 | 2,597 | 22,385 | 24,982 | 20,004 |
| 5 | 1,936 | 24,743 | 26,679 | 20,811 |
| 6 | 2,596 | 22,578 | 25,173 | 21,613 |
| 7 | 1,920 | 22,427 | 24,346 | 23,499 |
| **Mediana** | **2,419** | **22,578** | **25,173** | **21,539** |

El nativo fue más rápido en 7 de 7 pares con configuración y en 5 de 7 frente al
árbol ya configurado. Las desviaciones absolutas medianas son 0,827 s, 0,483 s y
0,728 s para la suma anterior, el adaptador y el nativo, respectivamente. La mediana
de las diferencias por pareja es 4,509 s con configuración y 2,381 s sin ella.
Los porcentajes del resumen comparan medianas de tiempos. El contador nativo incluye
compilar, enlazar y ejecutar la configuración, validar el grafo y construir los paquetes.

| Otras medianas de la fase de build | Adaptador | Nativo |
|---|---:|---:|
| CPU del proceso y descendientes | 138,98 s | 124,36 s |
| Hasta terminar el enlace de telar-gui | 13,497 s | 12,355 s |
| Hasta terminar el enlace de telar | 13,878 s | 12,727 s |
| Máximo de memoria residente registrado por time | 273,0 MB | 978,9 MB |
| Pico de huella física registrado por time | 163,6 MB | 167,4 MB |
| Suma de tamaños de archivos del árbol | 418,3 MB | 515,7 MB |

El máximo de memoria residente varía entre 428,2 y 1.377,7 MB en la ruta nativa.
Es una regresión que requiere perfilado. Las dos métricas de memoria de
`/usr/bin/time -lp` miden cosas distintas y ninguna suma los picos simultáneos de
todos los trabajadores. El nuevo árbol incluye manifiestos y copias del SDK.
La diferencia de 97,4 MB corresponde a los árboles completos. Los tiempos de
enlace indican disponibilidad del ejecutable durante el build.

## Amdahl y el límite de la integración

Para una fracción `p` del tiempo y una aceleración local `s`,
`S = 1 / ((1 - p) + p / s)`. El techo es `1 / (1 - p)`.
La mediana de la fracción de tiempo de configuración en los siete flujos anteriores
es 9,87 %. Eliminar ese coste por completo da un techo de **1,109×** para esa
intervención. El resto de la diferencia observada no puede atribuirse solo a CMake.

Se midió por separado una ejecución nativa instrumentada de 22,539 s, desde la
entrada al driver. De ellos, 0,136 s corresponden al arranque y preparación de
`build.c`, 0,397 s a ejecutar el script y 0,060 s a planificación y publicación.
El total, 0,593 s, es el 2,63 %. Incluso eliminarlo solo permite **1,027×**.
Sobre la mediana de 21,539 s, llegar a 18 s requiere eliminar el 16,43 % del
tiempo, o duplicar la velocidad de una fracción de al menos el 32,86 %.
Para llegar a 15 s las fracciones son 30,36 % y 60,72 %.

Los siguientes porcentajes se refieren a los **125,582 s de CPU de las tareas**.
Las dos últimas columnas reproducen el grafo con ocho trabajadores, las mismas
prioridades y la duración de cada fase reducida a la mitad o eliminada. El modelo
sin cambios da 22,567 s. Las fases de análisis y optimización forman parte de
compilación. No se pueden sumar sus ahorros al de compilar.

| Intervención aislada | CPU (s) | Fracción CPU | Techo CPU | Reloj simulado a 2× | Reloj con coste cero |
|---|---:|---:|---:|---:|---:|
| Toda la compilación | 76,631 | 61,02 % | 2,566× | 14,606 s | 9,154 s |
| Análisis de las unidades | 32,396 | 25,80 % | 1,348× | 19,065 s | 15,615 s |
| Optimización LLVM por unidad | 17,507 | 13,94 % | 1,162× | 20,701 s | 18,875 s |
| Enlaces | 47,967 | 38,20 % | 1,618× | 19,828 s | 17,112 s |
| Enlazador externo, incluido ThinLTO | 39,218 | 31,23 % | 1,454× | 20,352 s | 18,185 s |
| Instanciación de genéricos en los enlaces | 7,430 | 5,92 % | 1,063× | 22,130 s | 21,740 s |
| Análisis y enlazador externo | 71,614 | 57,03 % | 2,327× | 16,883 s | 11,279 s |
| Análisis, optimización por unidad y enlazador externo | 89,121 | 70,97 % | 3,444× | 14,965 s | 7,433 s |
| Generadores y copias | 0,619 | 0,49 % | 1,005× | 22,453 s | 22,331 s |
| Archivos estáticos del driver | 0,365 | 0,29 % | 1,003× | 22,499 s | 22,496 s |

La prioridad para intentar bajar de 18 s es reducir análisis repetido y trabajo de
enlace sin alterar las variantes de código. Duplicar solo una de esas dos fases
no alcanza la meta en la simulación. Al duplicar el análisis y la invocación del
enlazador externo a la vez, el modelo da **16,88 s**. Para acercarse a 15 s también
habría que duplicar la optimización por unidad. Estos escenarios combinan intervalos
disjuntos de la traza. La simulación mantiene fija la contención
observada. Cambiar la carga puede alterar el paralelismo, la memoria y las frecuencias.

## Incremental y preparación

Cinco invocaciones sin cambios tardaron 0,882, 0,574, 0,515, 0,530 y 0,532 s.
La mediana fue **0,532 s**, con **cero** compilaciones, archivados, enlaces y
generadores del proyecto. La preparación tuvo una mediana de 0,223 s, un 42 %
aproximado y un techo de 1,72× en ese escenario. El tiempo sin cambios depende de
la ruta, del estado del sistema de archivos y de la carga. En el árbol de trabajo
de Telar se registraron repeticiones de 1,346 y 0,539 s con 1.881 aciertos.

| Cambio en una copia privada | Tiempo | Trabajo repetido |
|---|---:|---|
| Comentario en read.c de JSON | 0,569 s | 3 compilaciones |
| Comentario en json_internal.h | 0,587 s | 15 compilaciones |
| Comentario en json.h pública | 7,204 s | 693 compilaciones y 1 herramienta |
| Comentario en build.c | 0,666 s | Solo configuración |
| Otro miembro en una copia de libcrypto.a | 0,415 s | Solo el enlace de telar-gateway, objetivo seleccionado |
| Restaurar esa biblioteca | 0,400 s | Un enlace. La siguiente invocación ejecutó cero acciones |

Los comentarios conservaron el contenido de los objetos. Una modificación funcional
puede propagar trabajo a más productos. La prueba de alta, edición y baja de una
fuente de protocolo cambió la huella y recuperó el valor inicial tras eliminarla.
Pasaron los cinco casos de la prueba de huellas. Se construyeron por separado
`telar`, `telar-gateway` y `telar-runtime` sin arrastrar la ventana.

Preparar los proveedores desde un directorio de dependencias de Telar vacío tardó
**111,87 s** en macOS, en una ejecución con red y seis trabajadores. LLVM, Zig y su
caché global ya estaban disponibles. Esta cifra se midió por separado. Con los
prefijos obtenidos se completó el Release y la siguiente invocación tuvo 1.881
aciertos. En Linux se repitió sin red usando las dependencias ya preparadas.

## Equivalencia y pruebas

El comparador usa los productos de la primera pareja. El build nativo se alimenta
de las declaraciones de Telar. Los inventarios obtenidos solo sirven de control.

- 1.505 variantes de objeto por fuente y objetivo. Coinciden los formatos de los 756
  objetos C/Celta nativos, los 10 Objective-C y los 739 de ThinLTO. Cada árbol tiene
  80 PCH. El driver comparte 620 objetos nativos.
- Coinciden los miembros y su orden en 154 archivos estáticos, 36 rutas de paquete,
  sus permisos y el contenido de los recursos sin permiso de ejecución. Se hicieron
  19 enlaces, de los que 17 son programas y dos son módulos de genéricos. El driver
  nativo contabiliza 152 archivados y 125 herramientas. Dos archivos se producen
  desde el script del SDK. Las copias y cabeceras se contabilizan individualmente.
- Se contrastaron las 82 cabeceras públicas y los nombres de las 54 exportaciones
  de aplicación y 45 de vista. Se probaron consumidores C externos, Echo y Terminal.
  En macOS, el runtime del árbol comprobado solo enlaza dinámicamente con libSystem.
- La sección de código de los ejecutables examinados difiere entre métodos.
  Se ha comprobado el inventario y se han hecho pruebas funcionales. No se acredita
  identidad binaria ni equivalencia de todos los caminos de ejecución.
- Ambas CLI contienen la huella de protocolo
  `ebdd5bf0524862a56ccfda50593584c2283c224bc6c2d6ed53e1b2925e93a927`.
  Con semilla `0x7e1a4` y 2.000 entradas por tipo coincidieron **408.000 de 408.000**
  decisiones, 9.728 aceptaciones y el SHA-256 de la secuencia completa
  `296c77f16d188e7e4e47959326d1ed73a298100210cc1ef205a91d3c730ad076`.
- Celta pasó 78/78 pruebas y las 16 del parser del editor. Se comprobaron Neovim,
  LSP y formato al guardar. Se volvió a ejecutar D-06 ampliada en macOS y en
  la imagen Linux, incluyendo la inversión del orden de bibliotecas, señales,
  versión del plan, recuperación del estado y límite de memoria en Linux.
- Telar pasó 33 pruebas de herramientas y 148 pruebas nativas en macOS. En Linux
  arm64 pasaron 145 pruebas nativas sin escritorio en un contenedor con `--init`.
  Se omitieron subcasos que exigen shells no instaladas o un directorio fuera de
  las rutas temporales. Las pruebas usan `tools/isolated`.
- Se movieron a almacenamiento por hilo dos buffers de rutas de tamaño PATH_MAX
  para respetar el límite de pila en Linux. Se corrigieron supuestos de los tests
  sobre el enlace simbólico /bin, el búfer de un socket con receptor detenido y
  el crédito sobrante al leer de un pseudoterminal.
- En Linux, con el SDK instalado y la red desactivada, se registraron con
  `strace` las invocaciones de una compilación limpia sin escritorio, una
  repetición y `json.read`. No se invocaron CMake, CTest ni Ninja. La repetición
  reutilizó las 1.266 acciones. La variante Wayland también compiló y reutilizó
  1.908 acciones en otra ejecución. Falta validar la ventana interactiva en Linux.

## Rendimiento del programa generado

Dos series sin instrumentar con calentamiento y 15 rondas alternas por caso.
Todos los tiempos de la tabla son medianas en milisegundos. La disponibilidad del
runtime se midió desde la creación del proceso hasta conectar a su socket local,
con una carpeta aislada nueva, historial en memoria y sin restaurar sesiones.

| Caso | Adaptador 1 | Nativo 1 | Adaptador 2 | Nativo 2 |
|---|---:|---:|---:|---:|
| protocol.random | 43,086 | 42,818 | 42,130 | 41,976 |
| telar --version | 4,412 | 5,199 | 4,725 | 4,619 |
| Runtime hasta conexión | 2,822 | 3,038 | 3,640 | 4,012 |

En las dos series la mediana de arranque del runtime fue mayor en la ruta nativa.
Para comprobar si la diferencia se repetía, se hicieron 60 rondas con directorios de
igual longitud, alternando los seis órdenes de dos builds y un control idéntico
al adaptador. Las medianas fueron 3,208 ms para el adaptador, 3,259 ms para el nativo
y 3,156 ms para el control. La mediana de la diferencia emparejada fue +0,028 ms
para el nativo y −0,100 ms para el control. El nativo fue más rápido en 29 de 60
rondas. Con esta dispersión no se puede afirmar una mejora ni una regresión estable
del arranque.

El banco de escritorio se enlazó con los productos de cada método. Se habilitó
la lectura de los glifos del terminal y se esperó el primer dibujo de la vista
asíncrona de historial. Se ejecutó una vez por método, con 100 muestras por caso,
sin esperar el refresco del monitor ni medir la finalización de la GPU.
Los valores son microsegundos. Son mediciones descriptivas de una ronda por
método. No permiten atribuir al compilador las diferencias pequeñas.

| Caso | Adaptador p50 | Nativo p50 | Adaptador p95 | Nativo p95 |
|---|---:|---:|---:|---:|
| Tecla hasta pintar | 821 | 768 | 1.229 | 1.055 |
| Un panel, nueva fila | 414 | 392 | 624 | 559 |
| Cuatro paneles, nueva fila | 710 | 727 | 1.063 | 1.262 |
| Cuatro paneles, contenido nuevo | 1.971 | 2.027 | 2.558 | 2.662 |
| Abrir la paleta | 1.094 | 1.251 | 1.664 | 1.804 |
| Abrir el historial | 198.035 | 191.207 | 356.730 | 262.558 |

## Límites de la migración

El SDK local incluye el motor nativo. Una instalación anterior con el mismo número
de versión puede carecer de él. El compilador de Celta aún se construye con CMake
y Ninja. El SDK de consumo permite construir proyectos sin ambos. Telar necesita
las herramientas del sistema, Python, Clang y los proveedores fijados. La primera
preparación utiliza también Git, curl, Make, Perl, patch y Zig.

`just build`, `just native-test`, `just celta-check` y las recetas de desarrollo
usan el flujo nuevo. Se conservan el adaptador de Celta y el flujo de compatibilidad
de Telar. `just test`, `just modules`, `just runtime-test`, los sanitizadores,
la cobertura y la distribución histórica siguen usando CMake o CTest. La CI
mantiene ese control y activa el nuevo cuando encuentra el motor en el SDK.
El conjunto nativo cubre parte de la suite histórica. La CI remota y todos los
perfiles históricos no se han ejecutado en esta validación.

Los generadores necesitan declarar sus entradas. Los enlaces con opciones como
`-l` sin resolver o ficheros de respuesta se vuelven a ejecutar por precaución.
No se ha verificado cada combinación posible de opciones del enlazador, destinos
cruzados ni interrupciones en
cada punto de publicación. Telar selecciona un SDK nativo del anfitrión.

## Reproducción

Con un SDK construido desde este árbol de Celta, desde la raíz de Telar C23:

~~~sh
celta build --release -j8
CELTA_BUILD_TRACE=1 celta build --release -j8
celta test -j6
just celta-check
~~~

Para obtener una serie nueva en macOS, ejecutar desde la raíz de Celta. Se necesitan
las herramientas del adaptador para construir la referencia, las dependencias de
los dos métodos preparadas y un directorio de resultados nuevo.

~~~sh
export TELAR="$(cd ../telar-worktrees/c23 && pwd -P)"
export CELTA="$PWD/build/native-work/sdk/bin/celta"
export CELTA_PREFIX="$(dirname "$(dirname "$CELTA")")"
work="$(mktemp -d)"
python3 -B tests/perf/telar.py "$work/serie" --pairs 7
python3 -B tests/perf/telar_inventory.py "$work/serie"
"$TELAR/tools/isolated" python3 -B tests/perf/telar_protocol.py "$work/serie"
python3 -B tests/perf/telar_incremental.py
~~~

El archivo de resultados incluye `serie/samples.csv`, tiempos de los programas,
inventarios, bases de compilación, logs de las pruebas, traza de procesos y dos
parches por separado para Celta y Telar. Los parches no incluyen los cambios ajenos
del árbol de Telar. Los hashes iniciales y las revisiones están en `revisions.json`.
Desde la raíz del archivo descomprimido se puede repetir el cálculo sin recompilar:

~~~sh
python3 -B summary.py serie
python3 -B tests/perf/telar_trace.py phase.json pf
~~~

`CELTA_BUILD_TRACE=1` registra los tiempos, los trabajadores, la CPU de las tareas y
sus hijos y los motivos de invalidación. Los desgloses internos del frontend y del
enlazador proceden de una copia local instrumentada del compilador, separada del SDK
de los siete pares. Se incluyen sus sondas en `pf/` para auditoría. Los scripts
auxiliares de laboratorio usan rutas de la máquina del ensayo.
