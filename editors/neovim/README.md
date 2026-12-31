# Celta para Neovim

Resaltado, sangría, formato y servidor de lenguaje para Celta.
Necesita Neovim 0.12 y `celta` instalado.

## Instalar

La instalación de Celta incluye este plugin con el parser compilado. En LazyVim
crea `~/.config/nvim/lua/plugins/celta.lua`.

```lua
return {
  { dir = "~/.local/share/celta/neovim", name = "celta", opts = {} },
}
```

Así el plugin y el compilador son siempre de la misma versión. Con lazy.nvim sin
LazyVim la especificación es la misma. Sin gestor de plugins usa

```lua
vim.opt.runtimepath:prepend(vim.fn.expand("~/.local/share/celta/neovim"))
require("celta").setup()
```

## Usar

Abre un archivo de Celta. El servidor busca la base de compilación en la raíz y en las
carpetas de compilación del proyecto. Neovim pregunta la primera vez si confías en ella,
porque nombra el programa que se ejecuta. Sin base, el servidor lo avisa y usa opciones por
defecto. `:checkhealth celta` muestra qué ha encontrado.

LazyVim aporta los atajos habituales. `gd` va a la definición, `gr` lista los usos,
`K` muestra la ayuda, `<leader>cr` renombra en todo el proyecto y `<leader>ca`
completa un `impl` o aplica una corrección. Al guardar formatea con el servidor y
respeta `<leader>uf`. Sin LazyVim, el plugin formatea al guardar y ofrece `:CeltaFormat`.

Con `<std/span.h>` incluido, escribe `b"hola".` para completar los campos
y métodos de `std::Bytes`. El resaltado incluye el prefijo `b` y distingue
los escapes. El formateador mantiene el prefijo unido a las comillas.

## Opciones

Todas son opcionales y van en `opts`.

| Opción | Significado |
|---|---|
| `celta` | Ruta del ejecutable. Por defecto el de la misma instalación, el del `PATH` o `~/.local/bin/celta`. |
| `build_dir` | Carpeta de `compile_commands.json`, o una función que la devuelve a partir de la raíz. Se considera de confianza. |
| `format_on_save` | `true` o `false`. Sin valor, formatea salvo que LazyVim ya lo haga. |
| `lsp` | `false` deja solo el resaltado y el formato. |
| `cmd_env` | Variables de entorno del servidor. |
| `parser` | Ruta del parser de Tree-sitter. |
