# haldx

**haldx** es una consola de recompilación estática para juegos x86 de PC. Su
objetivo es ejecutar código de juego ya traducido a C nativo sobre distintos
sistemas, con una interfaz pequeña y común, sin usar un emulador ni un
recompilador dinámico.

- Consola y HLE en **C++20**.
- Código de juego generado en **C**.
- Herramientas de host y algunos servicios en **Rust**.
- Fronteras entre módulos mediante **ABI C**.
- **DXVK** como backend de Direct3D 9; no se reescribe.

> Estado: la consola carga cartuchos, ejecuta su ciclo de vida, puede lanzar
> una entrada interactiva propia del cartucho y ofrece servicios comunes de
> plataforma (configuración, audio, entrada, ventana SDL3, puente D3D9 → DXVK,
> diagnóstico y perfil de juego). El runtime del invitado y los hooks de cada
> juego viven en el proyecto del cartucho.

## Inicio rápido

En Linux (Arch/CachyOS, Debian/Ubuntu, Fedora, openSUSE, Alpine o Void) o
macOS con Homebrew, el script de bootstrap instala las librerías de
compilación que correspondan al sistema, compila el preset Release y lo instala
en `../haldx-install`:

```bash
./scripts/bootstrap.sh
```

Para habilitar el puente D3D9 → DXVK (necesario para los cartuchos con player
Linux), indicá los headers de DXVK Native o dejá que detecte el checkout
vecino:

```bash
./scripts/bootstrap.sh \
  --dxvk-include ../nfsu2-haldx/work/dxvk-native/usr/include/dxvk \
  --prefix ../haldx-install
```

Opciones útiles: `--skip-deps` (no instala paquetes del sistema), `--no-install`
(solo compila), `--test` (corre `ctest --preset release`) y `--jobs N`.

### Instalación y desinstalación

`scripts/install.sh` instala un build Release ya compilado (`build/release`)
como prefijo autocontenido: host `haldx`/`haldx-console`, librerías, headers,
paquete CMake, herramientas de lift/parches y los CLIs Rust `haldx-forge` y
`haldx-cartridge-check`. Por defecto enlaza los ejecutables en `~/.local/bin`
para dejarlos disponibles en el `PATH`:

```bash
./scripts/install.sh --prefix ~/.local/share/haldx
./scripts/install.sh --prefix ~/.local/share/haldx --uninstall
```

Opciones útiles: `--build-dir DIR` (árbol CMake alternativo), `--link-bin DIR`
(directorio de enlaces), `--no-link-bin`, `--skip-tools` (no compila ni
instala los CLIs Rust) y `--uninstall [PREFIX]`. El `scripts/bootstrap.sh`
también delega la instalación final en este script. Tras instalar, los
cartuchos la consumen con `cmake -DCMAKE_PREFIX_PATH="$prefix"`.

### Compilación manual

Requisitos: CMake ≥ 3.22, Ninja, compilador C++20 (clang recomendado) y, para
las herramientas Rust, un toolchain de Rust.

```bash
CC=clang CXX=clang++ cmake --preset release
cmake --build --preset release
ctest --preset release

# Host principal: usa la entrada interactiva del cartucho si existe;
# si no, corre el ciclo headless.
./build/release/bin/haldx ./build/release/bin/libdemo_cartridge.so --ticks 3

# Host explícitamente headless.
./build/release/bin/haldx-console \
  --cartridge ./build/release/bin/libdemo_cartridge.so \
  --ticks 3
```

Para un proyecto de cartucho con manifiesto `haldx.cartridge`:

```bash
./build/release/bin/haldx --project /ruta/al/proyecto \
  --game-root /ruta/a/los-datos-del-juego

./build/release/bin/haldx-console --project /ruta/al/proyecto \
  --game-root /ruta/a/los-datos-del-juego --ticks 3
```

También se puede pasar un ejecutable directamente. haldx busca un proyecto
cuyo manifiesto declare `executable = <nombre>` en `HALDX_CARTRIDGE_PATH`,
`HALDX_CARTRIDGE` y el directorio actual; la carpeta del ejecutable se usa como
`game_root`:

```bash
HALDX_CARTRIDGE_PATH=/ruta/al/proyecto \
  ./build/release/bin/haldx /ruta/al/juego/GAME.EXE
```

`--cartridge` acepta una biblioteca, un directorio de proyecto o un archivo
`haldx.cartridge`; `--project` es el alias explícito para directorios.

### Compilar con DXVK Native y SDL3

El puente D3D9 → DXVK y el host SDL3 son opcionales. Para activarlos, indicar
los headers de DXVK Native y tener SDL3 disponible:

```bash
cmake --preset release \
  -DHALD_X_DXVK_INCLUDE_DIR=/ruta/a/dxvk-native/usr/include/dxvk
cmake --build --preset release
cmake --install build/release --prefix ../haldx-install
```

Con eso se instalan también los targets `haldx::d3d9` y `haldx::sdl3_host`.

## Qué incluye

- `libhaldx`: ABI C de la consola (contexto, carga de cartuchos, ciclo de vida,
  logging, diagnóstico y metadata).
- `haldx`: ejecutable principal. Intenta la entrada interactiva del cartucho y
  si no existe corre el ciclo headless.
- `haldx-console`: ejecutable headless explícito.
- `haldx::port`: configuración, remapeo de teclas y mandos, tabla DIK, lector
  de perfiles AntiMicroX, mezclador PCM, watchdog de audio, salida SDL3 y
  ajuste de hilos/CPU.
- `haldx::d3d9`: puente genérico D3D9 → DXVK Native, reemplazo genérico de
  texturas, post-procesado (escalar y LUT de color), ventana DXVK y hooks de
  plataforma Linux.
- `haldx::sdl3_host`: ventana SDL3, eventos, entrada de teclado/ratón/mando,
  perfiles AntiMicroX, capturas y teclas programadas.
- `haldx/runtime`: cabeceras comunes del runtime (memoria y heap invitado,
  frame pacer, arena del puente, guard de thunks, log con `HALDX_LOG_LEVEL`) y
  `GameProfile`.
- Módulos HLE genéricos en `include/haldx/runtime/hle/`: archivos, hilos y
  timers, audio DirectSound, kernel32, compat, ventanas, core/GDI/TAPI/comm,
  charset/formato/recursos y feedback de DirectInput.
- Herramientas de lift en `tools/lift/` y parches de `pcrecomp` en
  `patches/pcrecomp/`.
- Herramientas Rust `haldx-cartridge-check` y `haldx-forge` para inspeccionar
  cartuchos y analizar el C liftado.

## Arquitectura en breve

haldx no conoce ningún juego en particular. Todo lo específico de un juego se
empaqueta en un **cartucho** (una biblioteca `.so`/`.dll`) acompañado de un
manifiesto `haldx.cartridge`.

1. El usuario convierte su copia legal del juego en C con las herramientas de
   lift de haldx y mantiene ese resultado en un proyecto de cartucho aparte.
2. El proyecto declara en `GameProfile` los datos del juego (rutas, ejecutable,
   módulos, aliases, clamps, hooks de política).
3. haldx carga el cartucho, valida su ABI y ejecuta su entrada interactiva o
   su ciclo `init`/`tick`/`shutdown`.
4. El cartucho se encarga del runtime del invitado, del C liftado y de sus
   hooks; haldx aporta los servicios comunes.

Ver [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md),
[docs/ABI.md](docs/ABI.md), [docs/CARTRIDGE.md](docs/CARTRIDGE.md),
[docs/GAMEPROFILE.md](docs/GAMEPROFILE.md),
[docs/GRAPHICS.md](docs/GRAPHICS.md) y [docs/ROADMAP.md](docs/ROADMAP.md).

## Lift y análisis

El flujo de trabajo alrededor de un juego es:

1. **Lift local**: normalizar el ejecutable, escanear seeds de vtables/RTTI,
   catalogar funciones y levantar el C con `pcrecomp` y sus parches. El C
   generado y `work/` son locales y nunca se versionan.
2. **Índice y auditoría**: `haldx-forge index --project <dir>` crea un índice
   estático en `work/forge/` (`symbols.tsv`, `xrefs.tsv`, `imports.tsv`,
   `unimplemented.tsv`, `map.md`, `tasks.md`, `findings.json`).
3. **Correcciones seguras**: `haldx-forge fix --project <dir> --apply` genera
   reglas HLE autocontenidas con self-tests; lo dudoso queda en
   `fix_plan.md`.
4. **Ejecución**: el proyecto construye su cartucho y haldx lo carga con
   `haldx <ruta>`, `--project` o `--cartridge`.
5. **Medición**: `haldx/diag.h` y la telemetría del cartucho sirven para
   iterar sobre hooks, HLE y rendimiento.

## Estructura del repositorio

```
include/haldx/        cabeceras públicas (ABI C y API C++)
include/haldx/port/   port kit: config, remap, DIK, audio, AntimicroX
include/haldx/player/ cabeceras del puente D3D9 y del host SDL3
include/haldx/runtime/ GameProfile, memoria/heap, logs y HLE genérico
src/core/             consola: contexto, cartuchos, manifiesto, diag
src/gfx/              costura del renderer (backend nulo)
src/port/             implementación del port kit
src/d3d9/             puente D3D9 → DXVK Native
src/platform/linux/   ventana DXVK, hooks D3D9 y host SDL3
apps/console/         ejecutables haldx y haldx-console
tools/lift/           herramientas de lift
patches/pcrecomp/     parches genéricos para pcrecomp
games/demo/           cartucho de ejemplo
crates/haldx-tools/   herramientas Rust
docs/                 arquitectura, ABI, cartuchos, GameProfile, etc.
```

### Compilación manual con Release

El bootstrap usa por defecto el preset `release` (sin sanitizers) y el
compilador clang. Los pasos equivalentes a mano son:

```bash
CC=clang CXX=clang++ cmake --preset release
cmake --build --preset release
ctest --preset release
cmake --install build/release --prefix ../haldx-install
```

También existe el preset `dev` (Ninja, Debug, sanitizers) para desarrollo y
`scripts/check.sh` para correr los gates completos:

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev

cargo test --manifest-path crates/haldx-tools/Cargo.toml

scripts/format.sh --check
scripts/lint.sh
scripts/check.sh
```

`scripts/check.sh` ejecuta configuración, build, tests, lint y tests Rust.

## Reglas de diseño

1. El código del juego generado se queda en C; no se reescribe por plataforma.
2. Cada módulo tiene un único dueño y una única implementación.
3. Las fronteras públicas usan ABI C: tipos fijos, handles opacos,
   `struct_size`, códigos de error y sin excepciones cruzando `extern "C"`.
4. Un backend gráfico principal por plataforma; DXVK es el backend.
5. No se incluyen assets, ejecutables ni código liftado de juegos en este
   repositorio.

## Licencia

MIT. Ver [LICENSE](LICENSE).

haldx es un proyecto independiente de preservación. No está afiliado ni
respaldado por ninguna editorial de videojuegos. Las marcas y assets de cada
juego pertenecen a sus dueños; cada usuario debe aportar su propia copia legal.
