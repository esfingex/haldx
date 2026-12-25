# ADR-0003: los cartuchos son bibliotecas compartidas con descriptor C

- **Estado:** aceptado
- **Fecha:** 2026-12-01

## Contexto

La consola debe cargar el payload de un juego (C liftado, hooks y config) sin
conocerlo en tiempo de compilación. Un manifiesto solo no puede llevar
comportamiento ejecutable, y un ejecutable por juego duplica la consola.

## Decisión

- Un cartucho es una biblioteca compartida (`.so`/`.dll`).
- Exporta el símbolo C obligatorio `haldx_cartridge_get_desc`.
- El descriptor devuelto tiene metadata y callbacks `init`/`tick`/`shutdown`.
- La consola valida `struct_size` antes de usar cualquier campo.
- Los hooks, offsets y rutas de assets del juego viven dentro del cartucho.
- Un manifiesto `haldx.cartridge` añade metadata declarativa, ruta de
  biblioteca, `executable` y `assets`.

## Consecuencias

- Agregar un juego significa construir un cartucho, no tocar la consola.
- El mismo cartucho puede cargarse en Windows y Android (recompilado por
  target) mientras coincida el ABI.
- El descriptor es extensible mediante `struct_size`; no se expone ABI C++.
- El manifiesto no reemplaza al descriptor: solo lo acompaña.
