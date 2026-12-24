# Cartridges

A cartridge is a **shared library** (`.so`/`.dll`) that plugs a game into the
haldx console. The console knows nothing about the game; the cartridge knows
nothing about the host platform.

## Entry points

The required exported symbol is:

```c
const haldx_cartridge_desc* haldx_cartridge_get_desc(void);
```

The console opens the file, resolves the symbol, validates `struct_size` and
`id`/`tick`, then calls `init` (optional) and later `tick`.

A cartridge that owns a full window/event loop may also export the optional
interactive entry point:

```c
int haldx_cartridge_run(haldx_ctx* ctx);
```

`haldx` calls it before the headless loop and returns its exit code. If the
symbol is absent, `haldx` and `haldx-console` both drive `tick`/`present`.
`haldx-console` always drives the headless loop.

## Descriptor

```c
typedef struct haldx_cartridge_desc {
    uint32_t struct_size;
    const char* id;       /* stable machine id, e.g. "example" */
    const char* name;     /* human-readable title */
    const char* version;  /* cartridge version */
    void* user;           /* passed back to callbacks */
    haldx_status (*init)(void* user, haldx_ctx* ctx);
    haldx_status (*tick)(void* user, haldx_ctx* ctx, double dt_seconds);
    void (*shutdown)(void* user, haldx_ctx* ctx);
} haldx_cartridge_desc;
```

Rules:

- `tick` is required; `init`/`shutdown` are optional.
- Callbacks must not throw. Catch internally or return
  `HALDX_ERR_CARTRIDGE_FAILED`.
- `shutdown` runs only if `init` succeeded.
- The descriptor and its strings must outlive the cartridge load.

## Lifecycle

```
haldx_load_cartridge(path-or-directory)
  resolve manifest/library if needed
  open library
  resolve haldx_cartridge_get_desc
  validate descriptor (and manifest id if present)
  init(user, ctx)            optional
  -> loaded

haldx_run_interactive(ctx)   optional; cartridge-driven window/event loop
  or
haldx_tick(ctx, dt)          one or more times
haldx_present(ctx)           once per frame (host-driven headless)

haldx_unload_cartridge(ctx)
  shutdown(user, ctx)        optional
  close library
```

## What goes in a cartridge

- the generated C code from the lifter (`gen/`);
- game-specific hooks, patches and the game runtime;
- optional use of `haldx::sdl3_host` / `haldx::d3d9` for the generic
  window, input and D3D9 → DXVK services;
- a `GameProfile` setup (`haldx/runtime/game_profile.h`) declaring paths,
  executable facts, lifted modules and game policy hooks; see
  `docs/GAMEPROFILE.md`;
- config: offsets, widescreen, input mappings, file redirections;
- a `haldx.cartridge` manifest with metadata and asset root.

The cartridge must **not** contain game assets in this repository. Users
provide their own legally owned files.

## Manifest (`haldx.cartridge`)

A cartridge project can place a `haldx.cartridge` file at its root:

```ini
# optional comments with # or ;
id = example
name = Example Game
version = 1.0
executable = GAME.EXE
library = build/bin/example_cartridge.so
assets = game_data
```

Fields:

- `id` (optional): stable machine id; if present, it must match the loaded
  descriptor's `id` or loading fails with `HALDX_ERR_CARTRIDGE_ABI`.
- `name` / `version` (optional): metadata for tools and diagnostics.
- `library` (required): shared library path relative to the manifest
  directory (or absolute). If it has no extension, the host tries the
  platform suffix (`.so` / `.dll` / `.dylib`) with and without a `lib`
  prefix.
- `executable` (optional): filename of the game executable this project
  supports. `haldx <path-to-executable>` matches it against
  `HALDX_CARTRIDGE_PATH` (platform-separated project directories),
  `HALDX_CARTRIDGE` (one project) and the current directory, and uses the
  executable's directory as `game_root`.
- `assets` (optional): directory with user-provided game data, relative to
  the manifest directory. It becomes `haldx_game_root(ctx)` when the context
  was created without `game_root` (`--game-root` overrides it).

Loading forms:

```bash
# main host, explicit shared library or project directory
haldx build/bin/example_cartridge.so
haldx /path/to/example-cartridge
haldx --project /path/to/example-cartridge --game-root /path/to/game

# game executable lookup through the manifest's executable field
HALDX_CARTRIDGE_PATH=/path/to/example-cartridge \
  haldx /path/to/game/GAME.EXE

# explicit headless host
haldx-console --cartridge build/bin/example_cartridge.so --ticks 3
haldx-console --project /path/to/example-cartridge --ticks 3
haldx-console --cartridge /path/to/example-cartridge/haldx.cartridge
```

`haldx_load_cartridge(ctx, path)` accepts the same library, directory,
manifest and executable path forms. A positional path given to `haldx` is the
main entry point; the executable name decides whether the optional interactive
entry point is attempted (`haldx`) or the headless loop is used
(`haldx-console`).

## External cartridge repositories

A real cartridge lives in its own repository, not in this console repository.
The console provides the generic lift tools and scaffolding; the resulting
project contains everything the game needs:

- the lifted C (gitignored, generated locally from the user's own copy);
- the hook layer (platform/game compatibility patches and input mappings);
- the game runtime/config and a cartridge descriptor that boots the guest
  entry point;
- tests, telemetry setup and the parity oracle.

The console stays generic; it does not ship game code, lifted C, game hooks or
game-specific runtimes. It only provides the tools and loads the project's
shared library, driving the cartridge lifecycle.
