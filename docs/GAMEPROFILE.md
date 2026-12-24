# GameProfile standard

`haldx::runtime::GameProfile` (`include/haldx/runtime/game_profile.h`) is the
standard seam between the generic console/HLE and a cartridge. The cartridge
fills it **before** booting the guest; generic HLE modules read facts and policy
hooks from it instead of hardcoding game paths, executable names, registry
quirks or lifted-module lists.

## Rules

1. **One owner per fact.** A game name, path, module base, registry clamp or
   file alias belongs in the cartridge's `GameProfile` setup, not in `haldx`.
2. **Fill once before boot.** Call the cartridge profile setup after discovering
   `host_game_root` and before mapping/loading the PE image.
3. **Hooks are optional.** `nullptr` means the generic default (no alias, no
   skip, no clamp).
4. **Callbacks are plain C functions** with `void* user`; `user` comes from
   `GameProfile::user`.
5. **No game assets or generated C in `haldx`.** The profile is metadata and
   policy only.

## Fields

| Group | Fields | Purpose |
|---|---|---|
| Guest facts | `guest_root`, `guest_root_lower`, `guest_executable`, `executable_name`, `executable_name_lower`, `command_line`, `guest_environment_path` | Windows-visible paths/names returned by file/kernel HLE |
| Host facts | `host_game_root`, `persisted_registry_file` | User-owned game directory and registry sidecar filename |
| PE/module facts | `image_base`, `image_size`, `entry_rva`, `pointer_xor`, `modules` | Main image validation, pointer encoding, lifted DLL specs |
| Policy hooks | `map_guest_path`, `is_disc_check_switch`, `is_expected_missing_path`, `skip_file`, `observe_file_read`, `clamp_registry_write`, `persist_registry`, `apply_extra_options`, `tune_worker_thread` | Game-specific paths, probes, registry quirks and thread tuning |

## Example

```cpp
#include <haldx/runtime/game_profile.h>

void configureExampleGameProfile(const std::string& host_root) {
    haldx::runtime::resetGameProfile();
    auto& p = haldx::runtime::gameProfile();
    p.guest_root = "C:\\example";
    p.guest_root_lower = "c:/example";
    p.guest_executable = "C:\\example\\GAME.EXE";
    p.executable_name = "GAME.EXE";
    p.executable_name_lower = "game.exe";
    p.command_line = "\"C:\\example\\GAME.EXE\"";
    p.guest_environment_path = "C:\\example";
    p.host_game_root = host_root;
    p.image_base = 0x00400000u;
    p.image_size = 0x00500000u;
    p.entry_rva = 0x00300000u;
    p.modules = {{"server.dll", 0x00a00000u, 0x10000000u, 0x00050000u}};
    // Set hooks only for game-specific policy, e.g.:
    p.skip_file = [](void*, const std::string& requested_lower) {
        return requested_lower.ends_with(".vp6"); // only if the game needs it
    };
}
```

`guest_files.inc`, `guest_kernel.inc`, `guest_modules.inc` and future generic
HLE read these fields. The cartridge keeps only the profile setup, hooks,
game-specific input/network/overlay modules and `widescreen.c`/patches.

## Including generic HLE modules

The `.inc` modules live under `include/haldx/runtime/hle/`. They are included
inside the cartridge runtime translation unit (where `arg`/`ret`/`ptr`/`memory`/
`heaps`/`callGuest` are available). Include the required haldx headers at global
scope before including them, e.g.:

```cpp
#include <haldx/runtime/game_profile.h>
#include <haldx/port/audio_mixer.h>
#include <haldx/port/audio_watchdog.h>
#include "runtime_log.h"
// later, inside the runtime namespace:
#include <haldx/runtime/hle/guest_files.inc>
```

Do not add `#include <haldx/...>` inside an `.inc` that is included inside an
anonymous namespace: that would define the haldx namespace inside the anonymous
namespace. Include haldx headers once at global scope in the cartridge runtime.
