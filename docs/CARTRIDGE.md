# Cartridges

A cartridge is a **shared library** (`.so`/`.dll`) that plugs a game into the
haldx console. The console knows nothing about the game; the cartridge knows
nothing about the host platform.

## Entry point

The only required exported symbol is:

```c
const haldx_cartridge_desc* haldx_cartridge_get_desc(void);
```

The console opens the file, resolves the symbol, validates `struct_size` and
`id`/`tick`, then calls `init` (optional) and later `tick`.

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
haldx_load_cartridge(path)
  open library
  resolve haldx_cartridge_get_desc
  validate descriptor
  init(user, ctx)            optional
  -> loaded

haldx_tick(ctx, dt)          one or more times
haldx_present(ctx)           once per frame (console-driven)

haldx_unload_cartridge(ctx)
  shutdown(user, ctx)        optional
  close library
```

## What goes in a cartridge

- the generated C code from the lifter (`games/<id>/gen/`);
- game-specific hooks and patches;
- config: offsets, widescreen, input mappings, file redirections;
- a `haldx.cartridge` manifest (planned) with metadata and asset root.

The cartridge must **not** contain game assets in this repository. Users
provide their own legally owned files.

## Planned manifest

v0.1 uses the descriptor for metadata. A future `haldx.cartridge` file will add:

```ini
id = example
name = Example Game
version = 1.0
library = example_cartridge.so
assets = game_root
```

The console will validate the manifest and the descriptor agree.

## External cartridge repositories

A real cartridge lives in its own repository, not in this console repository.
That repository contains:

- the lifted C (gitignored, generated locally from the user's own copy);
- the hook layer (platform/game compatibility patches and input mappings);
- a cartridge descriptor that boots the guest entry point;
- config, tests and the parity oracle setup.

The console stays generic; it only loads the shared library and drives the
cartridge lifecycle.
