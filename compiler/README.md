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
