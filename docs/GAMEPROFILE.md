# GameProfile

`haldx::runtime::GameProfile` (`include/haldx/runtime/game_profile.h`) es el
estándar que conecta el HLE genérico de haldx con los datos y políticas de un
juego concreto. El cartucho lo completa **antes** de arrancar el invitado; los
módulos HLE genéricos leen de ahí rutas, nombres, módulos liftados, aliases,
clamps y hooks en lugar de tenerlos fijos.

## Reglas

1. **Un solo dueño para cada dato.** Nombres, rutas, bases de módulos, clamps
   de registro o aliases de archivos van en el `GameProfile` del cartucho, no
   en haldx.
2. **Se completa una vez antes del boot.** Se configura después de conocer
   `host_game_root` y antes de mapear/cargar la imagen PE.
3. **Los hooks son opcionales.** `nullptr` significa comportamiento genérico
   por defecto (sin alias, sin skip, sin clamp).
4. **Callbacks C simples** con `void* user`; `user` sale de `GameProfile::user`.
5. **Nada de assets ni C generado en haldx.** El perfil es solo metadata y
   política.

## Campos

| Grupo | Campos | Uso |
|---|---|---|
| Datos del invitado | `guest_root`, `guest_root_lower`, `guest_executable`, `executable_name`, `executable_name_lower`, `command_line`, `guest_environment_path` | rutas y nombres Windows devueltos por archivos/kernel |
| Datos del host | `host_game_root`, `persisted_registry_file` | carpeta del juego del usuario y nombre del registro persistido |
| PE/módulos | `image_base`, `image_size`, `entry_rva`, `pointer_xor`, `modules` | validación de la imagen principal, encoding de punteros y DLLs liftadas |
| Hooks de política | `map_guest_path`, `resolve_host_path`, `is_disc_check_switch`, `is_expected_missing_path`, `skip_file`, `observe_file_read`, `clamp_registry_write`, `persist_registry`, `apply_extra_options`, `tune_worker_thread` | aliases, overlays de mods, probes, clamps, persistencia y tuning de hilos |

## Ejemplo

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

    // Ejemplo de hook opcional:
    p.skip_file = [](void*, const std::string& requested_lower) {
        return requested_lower.ends_with(".vp6");
    };
}
```

Los módulos `guest_files.inc`, `guest_kernel.inc`, `guest_modules.inc` y los
demás HLE genéricos leen estos campos. El cartucho conserva solo su
configuración de perfil, hooks, runtime/HLE específico y `widescreen.c`.

## Overlays de archivos del host

`resolve_host_path(user, relative_lower, host_path)` permite que el cartucho
resuelva un archivo del juego a un path del host fuera de `host_game_root`
(por ejemplo, archivos sueltos de un mod local). Se llama después de normalizar
la ruta del invitado, quitar `guest_root` y aplicar `map_guest_path`; recibe la
ruta relativa en minúsculas y con `/`. Si devuelve `true`, el HLE usa
`host_path` y lo cachea; si devuelve `false`, sigue la resolución normal dentro
de `host_game_root`.

`map_guest_path(user, normalized_guest, mapped)` permite reescribir la ruta
lógica del invitado antes de resolverla. El callback solo debe devolver paths
seguros y relativos al conjunto de datos que el cartucho quiere exponer.

```cpp
#include <haldx/runtime/game_profile.h>
#include <unordered_map>

void configureOverlayProfile(std::unordered_map<std::string, std::string>& overlay) {
    auto& p = haldx::runtime::gameProfile();
    p.user = &overlay;
    p.resolve_host_path = [](void* user, const std::string& relativeLower,
                             std::string& hostPath) {
        const auto& files = *static_cast<std::unordered_map<std::string, std::string>*>(user);
        const auto it = files.find(relativeLower);
        if (it == files.end())
            return false;
        hostPath = it->second;
        return true;
    };
}
```

Este es el hook que usa `nfsu2-haldx` para sus overlays de mods; el catálogo y
el escaneo de archivos quedan en el cartucho.

## Cómo incluir los módulos HLE

Los `.inc` están en `include/haldx/runtime/hle/`. Se incluyen dentro de la
unidad de compilación del runtime del cartucho, donde existen `arg`, `ret`,
`ptr`, `memory`, `heaps` y `callGuest`. Primero hay que incluir las cabeceras
de haldx en **ámbito global**, nunca dentro de un `.inc` que se incluya en un
namespace anónimo:

```cpp
#include <haldx/runtime/game_profile.h>
#include <haldx/port/audio_mixer.h>
#include <haldx/port/audio_watchdog.h>
#include "runtime_log.h"

// Más tarde, dentro del namespace del runtime:
#include <haldx/runtime/hle/guest_files.inc>
```
