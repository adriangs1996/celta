# Celta

- Usa una ABI de C entre binarios independientes. Deja las decisiones de cada aplicación fuera de `std`.
- Consulta el [lenguaje](CELTA-design.md), el [compilador](compiler/README.md) o los [contratos de `std`](docs/contratos.md) según el cambio.
- En `std`, declara la API en `include/std/` y define los cuerpos en `src/std/`. Haz explícita la propiedad de los recursos.
- Para escribir Celta usa la [skill compartida](skills/celta/SKILL.md) y el [estilo del proyecto](CELTA-design.md#formato-del-código).
- [Prueba el comportamiento afectado](docs/tooling.md#build-and-test). Si cambia un contrato, actualiza sus ejemplos y documentación.
  Si cambia la sintaxis, comprueba también el [soporte del editor](docs/tooling.md#editor-support).
