# Juegos

Cada subdirectorio es un **cartucho**, no un fork de la consola.

Un cartucho contiene:

- El C generado por el lifter (ignorado por git, producido localmente).
- Hooks y parches propios del juego.
- Un manifiesto/configuración con offsets, rutas y mapeos de entrada.
- Una biblioteca compartida que exporta `haldx_cartridge_get_desc`.

No debe contener assets del juego ni binarios propietarios. Cada usuario aporta
sus propios archivos obtenidos legalmente.

- `demo/`: cartucho de referencia usado por los tests.

Los cartuchos de juegos reales viven en repositorios separados; este repositorio
no debe contener código de juegos, assets ni C generado.
