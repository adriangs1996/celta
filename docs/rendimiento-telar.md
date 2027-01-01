# Frontend y enlace de Telar C23

**14,43 s de mediana** para compilar Telar completo en Release, frente a
**21,71 s** con la versión nativa anterior. Es una reducción del
**33,5 %** (1,50×). De siete limpias, 4 bajaron de 15 s.
El rango observado fue de 13,78 a 16,69 s. La mejora se refiere
a la mediana en esta máquina. No garantiza una cota por ejecución.

## Qué se cronometra

Apple M3, macOS 26.6.2 arm64, Clang 23.1.5 y ocho trabajadores. Misma copia de
Telar C23 en cada par. Bases de los árboles con cambios locales del
1 de enero de 2027, Celta `286505383d8793a4dc58d3b1c0184bbfaed6311a`
y Telar `7e3347fb54ba13871c7e3abca106d1d91d16a6f8`.

Cada muestra empieza antes de lanzar `celta build --release -j8` y termina al
salir el proceso, incluidos compilar y ejecutar `build.c`, CLI, runtime, GUI,
aplicaciones, vistas, SDK y copias. Árbol nuevo y cachés de Celta y ThinLTO
vacías en cada ejecución. Se comprueba que hubo cero aciertos del grafo.
Las dependencias fijadas estaban preparadas. La caché del sistema operativo
se conserva. Se mide el proyecto completo sin CMake ni Ninja.

La referencia es el SDK nativo anterior con el anfitrión `-O3 -DNDEBUG`.
La versión nueva usa el compilador optimizado por perfil (PGO) y `-mcpu=native`.
Se reutilizó el perfil local de `std`, Telar y Lua. Clang ignoró contadores
de funciones cuyo flujo cambió. El entrenamiento queda fuera del reloj.

Se alternó el orden en cada pareja. No se ejecutaron otras compilaciones
del ensayo en paralelo. Se conservaron las siete parejas completas.

| Par | Anterior (s) | Nuevo (s) | Ahorro (s) |
|---:|---:|---:|---:|
| 1 | 22,2540 | 16,6897 | 5,5643 |
| 2 | 22,3545 | 14,3563 | 7,9982 |
| 3 | 19,6454 | 14,4284 | 5,2170 |
| 4 | 21,6897 | 15,4043 | 6,2854 |
| 5 | 20,8874 | 15,4688 | 5,4186 |
| 6 | 21,7113 | 13,7803 | 7,9310 |
| 7 | 23,4856 | 14,2056 | 9,2800 |
| **Mediana** | **21,7113** | **14,4284** | **6,2854** |

Ganó la versión nueva en 7 de 7 pares. La mediana de la diferencia
por pareja y la diferencia entre medianas (7,283 s) son medidas distintas.
Las desviaciones absolutas medianas fueron 0,643 y 0,648 s, respectivamente.

| Medianas | Anterior | Nuevo |
|---|---:|---:|
| CPU total | 124,140 s | 77,590 s |
| Preparación | 0,663 s | 0,716 s |
| CLI lista | 13,667 s | 13,179 s |
| GUI lista | 13,375 s | 9,714 s |
| Máximo RSS | 1371,1 MB | 376,7 MB |
| Pico de huella física | 215,1 MB | 231,1 MB |
| Tamaño en disco | 516,2 MB | 341,0 MB |

La memoria es el máximo RSS de `/usr/bin/time -lp`. No suma la memoria de todos
los procesos simultáneos. CLI y GUI indican cuándo acaba su enlace desde la
entrada al driver. La cifra de disco suma los tamaños lógicos del árbol completo.

En una serie intermedia con 27 módulos agrupados, siete rondas de tres
variantes dieron 24,169 s con el SDK anterior, 16,153 s con los cambios sin
PGO y 15,676 s con PGO y CPU local. El ahorro de la segunda variante frente
a la primera fue del 33,17 %. El perfil y la CPU local aportaron otro 2,96 %
sobre la segunda. Esa receta aún no alcanzaba el objetivo. La comparación
final usa 69 módulos agrupados. No se ha aislado el efecto de PGO en ella.

## Siete limpias consecutivas del SDK final

Después de las pruebas, se repitió la medición sin alternar versiones.
Las siete limpias tardaron 16,169 · 13,128 · 13,418 · 13,114 · 14,437 · 13,936 · 13,313 s.
La mediana fue **13,42 s** y 6 de 7 bajaron de 15 s.
Todas ejecutaron las 933 acciones sin aciertos de caché ni avisos. Se
verificaron los planes, las órdenes de compilación y la huella del protocolo.

En conjunto, **10 de 14** limpias del SDK final bajaron de 15 s.
La mediana de las dos series juntas fue **14,28 s**.
El porcentaje de mejora de la primera tabla usa solo la serie emparejada.

## Cómo se eligió el orden de enlace

Con los 69 módulos y el planificador previo se pasó de 21,58 a 14,29 s
en siete parejas. Cinco de las siete limpias quedaron por debajo de 15 s.
En ese ensayo, `ld` avisó al intentar crear el directorio de ThinLTO
en una limpia de referencia y dos de la versión nueva. Los enlaces podían
competir por crearlo. Telar lo prepara ahora una sola vez, comprueba el tipo
de archivo y rechaza enlaces simbólicos. En las siete limpias consecutivas
de comprobación desapareció el aviso. Se compararon el plan de productos
y la base de compilación con la primera muestra optimizada normalizando
las rutas de los árboles temporales y los nombres de PCH.

| Serie tras crear el directorio | Tiempos de reloj (s) | Mediana | Menos de 15 s |
|---|---|---:|---:|
| Consecutivas | 14,430 · 14,688 · 16,605 · 15,534 · 15,859 · 14,857 · 16,212 | 15,534 s | 3 de 7 |
| Prioridad anterior, por parejas | 14,624 · 16,108 · 13,113 · 16,397 · 13,745 · 14,612 · 14,652 | 14,624 s | 5 de 7 |
| Prioridad nueva, por parejas | 13,690 · 13,321 · 13,513 · 12,517 · 13,708 · 13,335 · 13,300 | 13,335 s | 7 de 7 |

Con la receta corregida, la mediana de las 14 limpias con la política
anterior fue 14,77 s, con ocho por debajo de 15 s. En las siete parejas se
cambió solo el módulo de planificación. Cuando hay un enlace en curso,
se prefieren las tareas listas de otros tipos. Si solo quedan enlaces
listos, los trabajadores disponibles pueden iniciarlos.

El conjunto de enlaces ocupaba el 26,15 % de la CPU en la traza de 69
módulos. Duplicar su velocidad habría reducido el trabajo total un 13,08 %.
La simulación a duración fija apenas cambiaba al variar la prioridad
(13,150 a 13,204 s). La contención entre procesos requiere medir en el equipo.
El cambio ganó seis parejas, ahorró 1,277 s de mediana por pareja y redujo
la mediana del tiempo total un 8,82 %. La CPU pasó
de 79,02 a 76,17 s. La CLI quedó lista más tarde, de 10,504 a 12,096 s.
Se priorizó el tiempo hasta completar todo el proyecto.

La primera tabla compara los SDK completos después de integrar el cambio.
La primera limpia del nuevo SDK tardó 16,690 s desde fuera y 13,700 s
dentro del driver. Se mantuvo la muestra completa en todos los cálculos.

## Amdahl y elección de los cambios

Para una fracción `p` del trabajo y una aceleración local `s`,
`S = 1 / (1 - p + p/s)`. El techo es `1 / (1 - p)`. La
[primera medición](resultados-build-nativo.md) daba 21,539 s de reloj.
Bajar a 15 s exigía recortar el 30,36 %. La preparación era solo el 2,63 %
del tiempo en la traza, con un techo de 1,027×. El análisis y el enlazador
externo reunían el 57,03 % de la CPU. Duplicar ambos daba 16,88 s al reproducir
el grafo. Hacía falta eliminar trabajo repetido en las dos fases.

La tabla usa dos limpias instrumentadas aparte, una por versión. Las fracciones
corresponden a CPU de las tareas. El análisis abarca el preprocesado, parser,
semántica y emisión inicial de IR en las unidades compiladas dentro del driver.
La fase de `ld` incluye el backend de ThinLTO del enlazador externo. La suma
de ambas fases no incluye la creación de instancias de genéricos.

| Fase | CPU anterior | Fracción anterior | Techo CPU | CPU nueva | Aceleración local | Fracción nueva |
|---|---:|---:|---:|---:|---:|---:|
| Análisis e IR | 33,609 s | 25,56 % | 1,343× | 11,946 s | 2,81× | 15,78 % |
| Enlazador externo | 42,134 s | 32,05 % | 1,472× | 11,151 s | 3,78× | 14,73 % |
| **Análisis e IR + enlazador** | 75,743 s | 57,61 % | 2,359× | 23,098 s | 3,28× | 30,51 % |
| Instancias durante el enlace | 7,416 s | 5,64 % | 1,060× | 7,139 s | 1,04× | 9,43 % |
| Optimización por unidad | 18,445 s | 14,03 % | 1,163× | 16,821 s | 1,10× | 22,22 % |
| Código máquina por unidad | 10,321 s | 7,85 % | 1,085× | 16,648 s | 0,62× | 21,99 % |
| **Todas las tareas** | **131,478 s** | | | **75,716 s** | **1,74×** | |

Las dos fases elegidas ahorraron 52,645 s de CPU, el 94,4 % del ahorro neto
de la traza. Con lo demás fijo, Amdahl predice 78,833 s de CPU. Parte del
trabajo pasó del enlace a la emisión de código máquina, que subió 6,327 s.
El total también recoge el menor número de invocaciones al frontend.

Para estimar el reloj, [el simulador](../tests/perf/telar_trace.py) conserva
las dependencias, prioridades y ocho trabajadores. Sin cambios reproduce
22,857 de 22,862 s y 13,234 de 13,236 s. En el grafo anterior, eliminar por
completo el análisis daría 15,113 s y eliminar solo el enlazador daría 19,941 s.
Aplicar a ambos sus aceleraciones medidas da 15,720 s. El grafo nuevo ejecuta
menos tareas y cambia el solapamiento. Las trazas miden desde el driver y
contienen instrumentación. El criterio de los 15 s usa las muestras externas.

Ahora optimización y emisión de código máquina suman el 44,20 % de CPU.
Duplicar la velocidad de ambas daría una aceleración total de CPU de 1,28×.
Duplicar de nuevo el análisis y `ld` daría 1,18× de CPU y 11,78 s
simulados en el grafo nuevo. Son proyecciones con la contención observada.

## Cambios y límites

- Celta mantiene una copia estable de cada ruta consultada en la compilación,
  incluidas las búsquedas fallidas. Cada unidad registra las rutas que consulta
  sin volver a copiarlas. Se conserva la validación del contenido y de las rutas ausentes.
- Enlaces simultáneos coordinan la generación de instancias por módulo.
  Tras obtener el bloqueo se vuelve a consultar la referencia y el objeto.
  En dos ensayos exploratorios de agrupación se pasó de 1.420 a 966
  objetos en caché para 966 referencias. La publicación atómica sigue
  funcionando si el sistema de archivos no ofrece el bloqueo.
- En macOS Release, Telar agrupa explícitamente 991 fuentes de 69 módulos
  privados en 231 unidades de hasta doce fuentes. Comparten preprocesador,
  nombres locales y miembro del archivo estático. Se verificó el orden de
  las fuentes. El miembro que una prueba sustituye, `output.c` del runtime
  de terminal, permanece separado. El editor recibe una fila de análisis
  por cada fuente incluida. Debug y Linux mantienen unidades independientes.
- El SDK reutiliza 133 objetos PIC que se compilaban de nuevo. Los objetos
  compartidos con el SDK omiten las rutas de compilación en los diagnósticos
  de sanitización. `memory` conserva su variante nativa y la de ThinLTO.
- Las bibliotecas restantes se compilan a código nativo con `-O3` y las
  mismas comprobaciones de división y desplazamiento. Los puntos de entrada
  Celta, `memory` y los enlaces de los 17 programas mantienen ThinLTO. Cambian
  la granularidad de archivo y las oportunidades de optimización entre módulos.
  Los binarios no son idénticos.

| Trabajo del grafo | Anterior | Nuevo |
|---|---:|---:|
| Combinaciones lógicas de fuente y destino | 1.505 | 1.505 |
| Objetos compilados | 1.505 | 612 |
| De ellos, entradas de ThinLTO | 739 | 32 |
| Cabeceras precompiladas | 80 | 25 |
| Bibliotecas estáticas del driver | 152 | 152 |
| Enlaces, incluidos dos módulos del SDK | 19 | 19 |
| Generadores, empaquetado y copias | 125 | 125 |
| **Acciones** | **1.881** | **933** |

Cambiar solo a LLD dio 23,69 s frente a 22,62 s de driver en dos pruebas
exploratorias. Se mantuvo el enlazador de Apple. Otra variante quitaba
`-flto=thin` del enlace de los programas. Dio 13,86 s de mediana en siete
limpias, pero `protocol.random` bajo esas opciones pasó de 44,23 a 51,44 ms
en 19 rondas. Se descartó. La prueba ahora toma las opciones de enlace del
producto `telar`.

## Verificación

El [inventario](../tests/perf/telar_inventory.py) encontró las mismas 1.368
fuentes, el mismo orden lógico por biblioteca al expandir las agrupaciones,
las mismas opciones de advertencias, aritmética y sanitización, y los 17
enlaces con ThinLTO. Coinciden los 54 y 45 símbolos públicos de los dos
archivos del SDK, las 82 cabeceras, los 36 archivos del paquete por nombre y
permisos, y el contenido de los recursos no ejecutables. La huella generada
del protocolo coincide y aparece en los dos pares de CLI y runtime.

Con la misma semilla, el decodificador tomó las mismas 408.000 decisiones,
9.728 de aceptación. En 15 rondas alternadas tras calentamiento, la mediana
de `protocol.random` fue 41,95 frente a 42,20 ms. La CLI con `--version` dio
5,19 frente a 5,14 ms y el arranque hasta conectar al socket, 2,78 frente a
3,03 ms. La diferencia de 0,24 ms en el socket cambió de signo entre series.
Estos casos no cubren la velocidad de todas las aplicaciones.

El banco de escritorio sin pantalla se ejecutó antes del último cambio de
planificación, con 100 muestras por escenario. La
mediana para repintar cuatro paneles de 200 × 50 celdas completos pasó de
2,074 a 2,010 ms. Abrir la paleta pasó de 1,193 a 1,154 ms y abrir el
historial de 189,17 a 193,27 ms. La latencia de tecla a pintura subió de
756 a 820 µs en esta primera comparación.
Se repitió solo la sección de teclado en seis pares alternados, 100 teclas
por ejecución. Las medianas de los p50 fueron 752,5 y 753,5 µs. Las de los
p95 fueron 994,5 y 1.066 µs (+7,2 %). El aumento inicial de la mediana
no se reprodujo. El p95 fue mayor en cuatro de seis pares y requiere
seguimiento. La prueba no incluye la espera al refresco de la pantalla.

En una copia privada con la receta corregida, la mediana de cinco
invocaciones sin cambios fue 0,387 s y hubo cero acciones. Añadir un
comentario en un miembro incluido de `git` recompiló una unidad en 0,526 s.
La misma edición en `json/src/read.c` recompiló una en 0,425 s. Una cabecera
privada de JSON invalidó cinco unidades y la pública 218. Los objetos no
cambiaron y no hubo reenlaces. Crear, modificar y borrar un archivo del
protocolo regeneró la huella y recuperó el valor inicial tras borrarlo.
La receta también rechazó un enlace simbólico en el directorio de caché de ThinLTO.

En macOS pasaron 78 de 78 pruebas de Celta con cada compilador, con y sin PGO.
Telar pasó 148 pruebas en Debug, 148 en Release y 33 de herramientas. También
se comprobaron los clientes C del SDK, Echo, Terminal, las 16 pruebas de
Tree-sitter, Neovim, LSP y el formato al guardar. Se verificaron los comandos
del editor para las doce fuentes de una unidad agrupada.

Tras cambiar la prioridad de los enlaces se repitieron las pruebas del
build nativo, el adaptador, la plantilla y la instalación en ambos árboles.
Con dos trabajadores, una prueba de 100 repeticiones comprobó que un objeto
listo compartía la primera tanda con un enlace y que el resto terminaba.
Las 148 pruebas de Release se repitieron con el SDK final. En el primer pase,
`desktop-app-loop` pasó con un aviso de pila en `main` (4.336 bytes frente
al umbral de 4.096). No apareció en el último pase ni al compilar los productos.
Algunas pruebas omiten comandos de shell ausentes en el equipo.

Con un árbol ya compilado, pasar de `build` a `test` y de vuelta a `build`
recompiló dos objetos de `memory` al cambiar el conjunto de fuentes que usa la
cabecera precompilada. Con el SDK final se ejecutó primero `test` en Release
y después `build`, que completó 336 acciones y reutilizó 597. La repetición
inmediata de `build` reutilizó las 933 acciones en 0,379 s de driver.

En Linux arm64 se probó el SDK en una imagen sin CMake, CTest ni Ninja.
Con la red desactivada, Telar sin escritorio pasó 145 pruebas y reutilizó
las 1.266 acciones en la segunda compilación Release. Algunas comprobaciones
internas se omitieron por shells ausentes y por el uso de rutas temporales.
Los tiempos de Linux no forman parte del objetivo de macOS.

## Repetir la medición

El [entrenamiento del compilador](../compiler/README.md#entrenar-el-compilador)
explica cómo generar un perfil nuevo. Para reproducir la comparación se necesitan
dos SDK, un árbol de Telar C23 con dependencias preparadas y la receta anterior
con `build.c` y `tools/native/{modules,sdk}.h`. La carpeta de resultados debe
ser nueva y quedar fuera de Telar. Desde Celta, con `TELAR` y `CELTA` exportados
y apuntando al árbol y al ejecutable optimizado respectivamente, ejecutar

```sh
python3 -B tests/perf/telar_native.py "$RESULTADOS" --pairs 7 \
  --before "$SDK_ANTERIOR/bin/celta" --recipe "$RECETA_ANTERIOR"
python3 -B tests/perf/telar_inventory.py "$RESULTADOS"
"$TELAR/tools/isolated" python3 -B tests/perf/telar_protocol.py "$RESULTADOS"
python3 -B tests/perf/telar_incremental.py
```

Se puede añadir `--control "$SDK_CONTROL/bin/celta"` al primer comando para
comparar también el compilador nuevo sin PGO.

Con las trazas de la entrega se puede repetir la proyección sin recompilar.
Desde la raíz del archivo descomprimido, ejecutar

```sh
python3 -B summary.py
python3 -B tests/perf/telar_trace.py --eager-links profile-before/trace.json pf-before trace-delivery.csv
python3 -B tests/perf/telar_trace.py profile-delivery/trace.json pf-delivery
```
