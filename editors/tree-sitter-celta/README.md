# Tree-sitter y Neovim para Celta

La gramática amplía `tree-sitter-c` para reconocer genéricos con `<T>`,
métodos, interfaces, restricciones, espacios de nombres y literales de bytes.
El nodo `string_literal` de `b"A\0B"` incluye el prefijo y conserva el
resaltado de los escapes. El parser generado
usa la ABI 15 de Tree-sitter. Se ha probado con Neovim 0.12.7.
El servidor `celta lsp` aporta los diagnósticos y la navegación semántica.

## Usar el editor

Al compilar con `-DCELTA_BUILD_FRONTEND=ON`, CMake incluye el parser, las
consultas y el [plugin de Neovim](../neovim/README.md) en la instalación. Ese archivo
explica cómo instalarlo y sus opciones.

El módulo busca `celta` en la misma instalación y después en el `PATH`. El editor
no necesita el SDK de LLVM.
Las consultas de sangría, plegado y ámbitos están disponibles para los
consumidores de Tree-sitter. Se conservan las preferencias del editor.

La detección usa las primeras 200 líneas de los archivos `.c` y `.h` y las
entradas de `compile_commands.json` con `-fcelta`. Una cabecera también es de
Celta si lo son todas las fuentes C y C++ de la carpeta más cercana que tenga
alguna en la base. El módulo asigna el tipo
de archivo `celta` antes de activar los servidores y formateadores. Si tienes
atajos específicos para C, añade `celta` a sus tipos de archivo. El módulo
ejecuta `celta format -` al guardar y ofrece `:CeltaFormat`. Si ya usas
Conform con `celta format -`, configura `format_on_save = false`.

En un archivo nuevo sin sintaxis distintiva puedes usar `:setfiletype celta`
si aún no tiene tipo, o `:set ft=celta`. En una sesión LSP, las cabeceras
y fuentes con identificador `celta` sin comando propio usan el de una fuente
cercana de la base. Si la base no tiene fuentes de Celta, se analizan
con las cabeceras de `include/` de la raíz y del SDK. Si la unidad necesita
opciones o macros adicionales, incluye su comando en la base.

En [panel.c](../../examples/panel.c), usa `:Inspect` sobre `Writer` para
ver el token semántico de interfaz. Prueba `vim.lsp.buf.implementation()`
en la restricción de `send` para localizar el bloque `impl`. Las referencias,
implementaciones y búsquedas de símbolos abarcan todo el proyecto.

El LSP busca la base de compilación según explica el [plugin](../neovim/README.md). Neovim
comprueba su confianza con `vim.secure.read`. Elige solo bases de proyectos de confianza.

## Trabajar desde las fuentes

Para usar el módulo desde el repositorio añade `editors/neovim` al
`runtimepath`. Compila el parser desde este directorio sin Node.js o llama
a `require("celta").build_parser()` antes de `setup()`.

```sh
cc -shared -fPIC -O2 -Isrc src/parser.c -o celta.so
```

`editors/neovim/export.sh carpeta` reúne el plugin, las consultas y el parser generado en
una carpeta que se puede publicar como repositorio propio. lazy.nvim compila entonces el
parser al instalarlo.

Para cambiar la gramática, regenera los archivos de `src/` y comprueba el
corpus desde este directorio. Las versiones de las herramientas están
fijadas en `package-lock.json`. Se incluye la [licencia de las fuentes de
Tree-sitter](LICENSE).

```sh
npm ci
npm run generate
npm test
```

Desde la raíz del repositorio comprueba también el SDK trasladado.

```sh
sh editors/check.sh build/celta/bin/celta
ctest --test-dir build/celta -R 'frontend.L-01' --no-tests=error -V
```

El script indica si falta la CLI de Tree-sitter para el corpus o Neovim
para la sesión interactiva. La prueba abre un proyecto mixto, detecta y
corrige un error en un método de `std::Vector<int>`, verifica el formato
al guardar y conserva intactos los archivos C y C++ ordinarios.
