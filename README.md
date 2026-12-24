# haldx

**haldx** is a static-recompilation console for x86 PC games. It aims to run
recompiled game code natively on different platforms behind one small HAL,
without a dynamic recompiler or a general-purpose emulator.

- **C++ first** for the console, HLE and platform backends.
- **C** for the recompiled game code (the cartridge payload).
- **Rust** where it earns its place: host tools, protocol/settings modules,
  and future HAL services.
- **C ABI** between modules, so C, C++ and Rust can coexist without ABI
  surprises.
- **DXVK** as the planned Direct3D 9 → Vulkan backend; it is not rewritten.

> Status: **v0.1 skeleton + generic platform pieces**. The console boots,
> loads a cartridge shared library, runs ticks and presents frames through a
> null graphics backend, and can hand control to an optional interactive
> cartridge entry point. The generic D3D9 → DXVK Native bridge and DXVK window
> helper are available as `haldx::d3d9` when configured with DXVK Native
> headers. There is still no guest CPU/PE runtime or Win32 HLE in this
> repository.

## Quick start

Requirements: CMake ≥ 3.22, a C++20 compiler, Ninja, and (for the optional
tool) a Rust toolchain.

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev

# Main host: interactive if the cartridge exports haldx_cartridge_run,
# otherwise falls back to the headless tick/present loop.
./build/dev/bin/haldx ./build/dev/bin/libdemo_cartridge.so --ticks 3

# Explicit headless host.
./build/dev/bin/haldx-console \
  --cartridge ./build/dev/bin/libdemo_cartridge.so \
  --ticks 3
```

Para un proyecto de cartucho con manifiesto `haldx.cartridge` en su raíz:

```bash
./build/dev/bin/haldx \
  --project /path/to/cartridge-project \
  --game-root /path/to/user-game-files

./build/dev/bin/haldx-console \
  --project /path/to/cartridge-project \
  --game-root /path/to/user-game-files \
  --ticks 3
```

También se puede pasar un ejecutable de juego directamente; haldx busca un
proyecto cuyo manifiesto declare `executable = <nombre>` usando
`HALDX_CARTRIDGE_PATH` (varios directorios separados por `:`), `HALDX_CARTRIDGE`
(un proyecto) y el directorio actual. La carpeta del ejecutable se usa como
`game_root`:

```bash
HALDX_CARTRIDGE_PATH=/path/to/cartridge-project \
  ./build/dev/bin/haldx /path/to/game/game.exe
```

`--cartridge` acepta también un directorio de proyecto o el propio archivo
`haldx.cartridge`; `--project` es el alias explícito para directorios. La
diferencia entre `haldx` y `haldx-console` es solo el nombre del ejecutable:
`haldx` intenta primero la entrada interactiva opcional y, si no existe, corre
el mismo ciclo headless que `haldx-console`.

Para compilar el puente D3D9 → DXVK genérico (`haldx::d3d9`):

```bash
cmake --preset release -DHALD_X_DXVK_INCLUDE_DIR=/path/to/dxvk-native/include/dxvk
cmake --build --preset release
cmake --install build/release --prefix ../haldx-install
```

On Windows the cartridge is `demo_cartridge.dll` (usually under
`build/dev/bin/Debug/`), and the preset is `windows-x86`.

Rust tool:

```bash
cargo test --manifest-path crates/haldx-tools/Cargo.toml
cargo run  --manifest-path crates/haldx-tools/Cargo.toml -- \
  ./build/dev/bin/libdemo_cartridge.so
```

Static analysis:

```bash
scripts/lint.sh          # clang-tidy, clippy, shellcheck, yamllint, format
scripts/check.sh         # build + tests + lint + cargo test
```

## What exists today

- `libhaldx` — C ABI console: context, cartridge loading, tick/present loop,
  optional interactive entry dispatch, logging and metadata.
- `haldx` — main host executable: runs the cartridge's optional interactive
  entry point or falls back to the headless loop.
- `haldx-console` — explicit headless host that loads a cartridge and runs N
  frames.
- `haldx::d3d9` — optional generic D3D9 → DXVK Native bridge, DXVK window and
  platform hooks (built when `HALD_X_DXVK_INCLUDE_DIR` points at DXVK Native
  headers).
- `haldx::sdl3_host` — optional generic SDL3 host kit: window/event loop,
  D3D9 host-window binding, resize policy, keyboard/pad remap, AntiMicroX
  profile reload, screenshots and scheduled scripted keys. Game input policy
  and guest calls are supplied through callbacks.
- `haldx/port/dik.h` — generic SDL scancode → DirectInput (set-1) DIK table;
  `haldx/runtime/` also owns the shared guest memory/heap/frame-pacer, bridge
  arena, thunk code guard, runtime log headers and generic Win32 HLE modules
  (`haldx/runtime/hle/guest_win32_{compat,window,core,gdi,tapi,comm}.inc`, `guest_threads.inc`, `guest_audio.inc`, `guest_files.inc`, `guest_charset.inc`, `guest_format.inc`, `guest_resources.inc`,
  `guest_dinput_feedback.inc`, `guest_kernel.inc` and `guest_modules.inc`,
  textually included by a cartridge runtime with its guest primitives).
  `haldx::haldx_port_sdl` exposes lightweight `SdlAudioStats` counters for
  audio telemetry.
- `demo_cartridge` — C++ cartridge that calls a plain C "guest" function,
  proving the C/C++ boundary and the cartridge contract.
- `haldx::port` — reusable config loader, SDL3 key/pad remap parser,
  AntiMicroX `.amgp` reader and header-only PCM mixer; `haldx::port_sdl`
  provides the optional SDL3 audio output.
- `haldx-tools` — Rust CLIs:
  - `haldx-cartridge-check` inspects a cartridge binary (ELF/PE/Mach-O/WASM,
    size, FNV-1a fingerprint).
  - `haldx-forge` builds a local static index over a project's lifted C
    (`gen/`): symbols, xrefs, imports and unimplemented sites, plus queryable
    TSV/JSON tables for low-token investigation. `index` also runs a
    rule-based audit that writes `findings.json`, `map.md` and `tasks.md`.
    `fix` applies conservative, self-tested generated HLE rules for safe
    missing imports and writes `fix_plan.{md,json}` with remaining review
    items and verification gates.
- Tests + CI for Linux and Windows x86.

## Cómo funciona / cómo cargar un juego

haldx es un **host genérico**: no conoce títulos, offsets, assets ni reglas de
ningún juego en particular. Todo lo específico de un juego vive en un
**cartucho** separado (una biblioteca compartida `.so`/`.dll`). Los datos y
políticas del juego (rutas, ejecutable, módulos, aliases, clamps de registro,
thread tuning) se declaran en el estándar `GameProfile`
([`docs/GAMEPROFILE.md`](docs/GAMEPROFILE.md)).

Flujo de carga:

1. El usuario aporta su propia copia legal de un juego x86 y usa las
   herramientas de lift de haldx (normalización del ejecutable, escaneo de
   seeds, catálogo de funciones, `pcrecomp` y parches) para generar
   localmente el C recompilado. El resultado se guarda en un **proyecto de
   cartucho separado** (fuera de este repo; nunca se versiona). Ese proyecto
   contiene el C liftado, los hooks/parches propios del juego, su runtime y
   su configuración; haldx no incorpora nada de eso.
2. El proyecto del cartucho compila ese C junto con sus hooks, su
   configuración y su descriptor, y exporta la entrada C requerida
   `haldx_cartridge_get_desc()` y, opcionalmente, `haldx_cartridge_run(ctx)`
   para hosts con ventana/event loop propio.
3. El host abre la biblioteca con `haldx_load_cartridge(path)` (o
   `haldx <ejecutable|proyecto|manifiesto|biblioteca>`,
   `haldx --project <dir>` / `haldx-console --cartridge <ruta> --ticks N`).
   Si se pasa un directorio, un `haldx.cartridge` o un ejecutable, el host
   resuelve el manifiesto (`id`, `name`, `version`, `library`, `assets`,
   `executable`), valida que el `id` coincida con el descriptor y usa
   `assets` como `game_root` si no se pasó uno.
4. El host conduce el ciclo de vida: `init(user, ctx)` opcional, luego
   `haldx_run_interactive(ctx, &exit_code)` si existe la entrada interactiva,
   o el ciclo headless `haldx_tick(ctx, dt)` repetido y `haldx_present(ctx)`
   por frame; `shutdown(user, ctx)` al descargar.
5. El cartucho se encarga de la memoria invitada, la pila/CPU x86 traducida,
   los hooks de juego, los archivos y las rutas de assets; el host solo aporta
   los servicios comunes de `libhaldx` (contexto, logging, diagnóstico,
   ventana/entrada/audio/gráficos según plataforma).

El contrato completo del descriptor y del manifiesto planificado está en
[`docs/CARTRIDGE.md`](docs/CARTRIDGE.md); la separación de capas está en
[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md). Este repositorio no contiene
assets, ejecutables ni C recompilado de ningún juego.

## Flujo de trabajo

El valor de la consola está en el ciclo completo alrededor de un proyecto de
cartucho:

1. **Lift local**: las herramientas de haldx convierten la copia legal del
   juego en un proyecto de cartucho separado; el C generado y los hooks
   específicos viven en ese proyecto, no en este repo.
2. **Índice y auditoría**: `haldx-forge index --project <dir>` construye un
   índice estático del C liftado en `work/forge/` (`symbols.tsv`, `xrefs.tsv`,
   `imports.tsv`, `unimplemented.tsv`, `map.md`, `tasks.md`,
   `findings.json`), para consultar el código sin leer millones de líneas.
3. **Correcciones seguras**: `haldx-forge fix --project <dir> --apply` genera
   reglas HLE autocontenidas y con self-tests para imports con semántica
   segura; los casos dudosos quedan en `fix_plan.md` para revisión.
4. **Ejecución**: el proyecto construye su cartucho/player; haldx lo carga
   con `<ruta>`, `--project <dir>` o `--cartridge <ruta>` y aporta el ciclo de
   vida, servicios de plataforma y diagnóstico. `haldx <ejecutable>` resuelve
   el proyecto por el campo `executable` del manifiesto.
5. **Medición y mejora**: telemetría, eventos estructurados y crash summaries
   (`haldx/diag.h`) alimentan la siguiente iteración de hooks, HLE y
   rendimiento.

## Repository layout

```
include/haldx/     public C headers (the ABI)
include/haldx/port reusable config, input remap, .amgp and PCM/audio headers
src/core/          console implementation (C++)
src/gfx/           renderer seam (null backend in v0.1)
src/port/          port kit implementation + optional SDL3 audio
src/d3d9/          optional generic D3D9 → DXVK Native bridge
src/platform/      optional generic Linux DXVK window, D3D9 hooks, SDL3 host kit
apps/console/      haldx + haldx-console executables
tools/lift/        generic lift driver (normalize_exe, run_lift, haldx_lift)
patches/pcrecomp/  generic pcrecomp patches used by the lift driver
games/demo/        demo cartridge (C++ + C guest stub)
crates/haldx-tools Rust host-side tooling
docs/              architecture, ABI, cartridge, graphics, roadmap, ADRs
```

## Design rules

1. The game core stays C. It is generated by the lifter and is the parity
   oracle; do not rewrite it per platform.
2. Platform-specific code lives behind the C ABI and one owner per module.
   No duplicate C/C++ and Rust implementations of the same feature.
3. C ABI at every module boundary: fixed-width types, opaque handles,
   `struct_size`, error codes, no exceptions crossing the boundary.
4. One primary graphics path per platform. DXVK is the backend; per-game
   fixes are hooks/config, not a second renderer.
5. No game assets, executables or lifted proprietary code in this repository.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), [docs/ABI.md](docs/ABI.md),
[docs/CARTRIDGE.md](docs/CARTRIDGE.md), [docs/GAMEPROFILE.md](docs/GAMEPROFILE.md)
and [docs/ROADMAP.md](docs/ROADMAP.md).

## License

MIT. See [LICENSE](LICENSE).

haldx is an independent preservation project. It is not affiliated with or
endorsed by any game publisher. Game titles, assets and trademarks belong to
their respective owners. Users must provide their own legally owned game
files.
