# Cartuchos

Un cartucho es una **biblioteca compartida** (`.so`/`.dll`) que conecta un
juego con la consola haldx. La consola no conoce el juego; el cartucho no
necesita conocer los detalles de la plataforma.

## Entradas del cartucho

La entrada obligatoria es:

```c
const haldx_cartridge_desc* haldx_cartridge_get_desc(void);
```

Opcionalmente, un cartucho con ventana y event loop propio exporta:

```c
int haldx_cartridge_run(haldx_ctx* ctx);
```

`haldx` llama primero a la entrada interactiva y devuelve su código de salida.
Si no existe, tanto `haldx` como `haldx-console` usan el ciclo
`tick`/`present`. `haldx-console` siempre usa el ciclo headless.

## Descriptor

```c
typedef struct haldx_cartridge_desc {
    uint32_t struct_size;
    const char* id;       /* id estable, por ejemplo "example" */
    const char* name;     /* nombre legible */
    const char* version;  /* versión del cartucho */
    void* user;           /* se devuelve a los callbacks */
    haldx_status (*init)(void* user, haldx_ctx* ctx);
    haldx_status (*tick)(void* user, haldx_ctx* ctx, double dt_seconds);
    void (*shutdown)(void* user, haldx_ctx* ctx);
} haldx_cartridge_desc;
```

Reglas:

- `tick` es obligatorio; `init` y `shutdown` son opcionales.
- Los callbacks no deben lanzar excepciones; si algo falla devuelven
  `HALDX_ERR_CARTRIDGE_FAILED`.
- `shutdown` solo corre si `init` terminó bien.
- El descriptor y sus strings deben vivir mientras el cartucho esté cargado.

## Ciclo de vida

```
haldx_load_cartridge(ruta)
  resuelve manifiesto/biblioteca si hace falta
  abre la biblioteca
  busca haldx_cartridge_get_desc
  valida descriptor (y el id del manifiesto)
  init(user, ctx)              opcional
  -> cargado

haldx_run_interactive(ctx)     opcional: ventana/event loop del cartucho
  o
haldx_tick(ctx, dt)            una o más veces
haldx_present(ctx)             una vez por frame (host headless)

haldx_unload_cartridge(ctx)
  shutdown(user, ctx)          opcional
  cierra la biblioteca
```

## Qué va dentro de un cartucho

- El C generado por el lifter (`gen/`), que se produce localmente y se ignora
  en git.
- El `GameProfile` del juego (rutas, ejecutable, módulos, hooks de política).
- Hooks, parches y runtime/HLE específicos del juego.
- Configuración: offsets, widescreen, input, redirecciones de archivos.
- Un manifiesto `haldx.cartridge`.

El cartucho **no** debe incluir assets del juego; el usuario aporta su copia
legal.

## Manifiesto (`haldx.cartridge`)

```ini
# comentarios con # o ;
id = example
name = Example Game
version = 1.0
executable = GAME.EXE
library = build/bin/example_cartridge.so
assets = game_data
```

Campos:

- `id` (opcional): id estable; si está presente debe coincidir con el
  descriptor o la carga falla con `HALDX_ERR_CARTRIDGE_ABI`.
- `name` / `version` (opcionales): metadata para herramientas y diagnóstico.
- `library` (obligatorio): ruta de la biblioteca relativa al manifiesto (o
  absoluta). Si no tiene extensión se prueban `.so`/`.dll`/`.dylib` con y sin
  prefijo `lib`.
- `executable` (opcional): nombre del ejecutable del juego que soporta el
  proyecto. `haldx <ejecutable>` lo compara con `HALDX_CARTRIDGE_PATH`,
  `HALDX_CARTRIDGE` y el directorio actual, y usa la carpeta del ejecutable
  como `game_root`.
- `assets` (opcional): carpeta con datos del usuario relativa al manifiesto.
  Se convierte en `haldx_game_root(ctx)` si el contexto no recibió uno
  (`--game-root` tiene prioridad).

## Formas de carga

```bash
# host principal
haldx build/bin/example_cartridge.so
haldx /ruta/al/proyecto
haldx --project /ruta/al/proyecto --game-root /ruta/al/juego

# búsqueda por ejecutable mediante el manifiesto
HALDX_CARTRIDGE_PATH=/ruta/al/proyecto \
  haldx /ruta/al/juego/GAME.EXE

# host headless explícito
haldx-console --cartridge build/bin/example_cartridge.so --ticks 3
haldx-console --project /ruta/al/proyecto --ticks 3
haldx-console --cartridge /ruta/al/proyecto/haldx.cartridge
```

`haldx_load_cartridge(ctx, path)` acepta las mismas formas: biblioteca,
directorio, manifiesto o ejecutable. `haldx` intenta primero la entrada
interactiva si el programa se llama `haldx`; `haldx-console` usa siempre el
modo headless.

## Repositorios de cartuchos

Un cartucho real vive en su propio repositorio, separado de la consola. haldx
aporta las herramientas de lift, la plataforma y el HLE genérico; el proyecto
del cartucho contiene todo lo necesario para ejecutar ese juego: C liftado
local, `GameProfile`, hooks/parches, runtime/HLE propio y tests.
