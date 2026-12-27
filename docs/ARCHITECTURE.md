# Arquitectura

haldx es una **consola** con **cartuchos** enchufables; no es un port
monolítico de un juego.

```
┌───────────────────────────────────────────────────────────────┐
│ aplicaciones                                                   │
│   haldx / haldx-console   (Linux/Windows)                     │
├───────────────────────────────────────────────────────────────┤
│ libhaldx (ABI C)                                               │
│   contexto · cartuchos · manifiesto · logs · diagnóstico      │
├───────────────────────────────────────────────────────────────┤
│ servicios comunes (C++20)                                     │
│   port kit · D3D9/DXVK · host SDL3 · HLE genérico · GameProfile│
├───────────────────────────────────────────────────────────────┤
│ cartuchos (un repositorio por juego)                          │
│   C liftado · GameProfile · runtime/HLE propio · hooks/config │
└───────────────────────────────────────────────────────────────┘
```

## Dos contratos

1. **Contrato de cartucho** (`haldx/cartridge.h`): una biblioteca compartida
   exporta una entrada obligatoria `haldx_cartridge_get_desc()` que devuelve un
   descriptor con `init`/`tick`/`shutdown`, y opcionalmente
   `haldx_cartridge_run(ctx)` para hosts con ventana y event loop propio. Un
   manifiesto `haldx.cartridge` añade `id`, `library`, `assets`, `executable` y
   metadata.
2. **ABI del host** (`haldx/hal.h`): superficie estable para cartuchos,
   embebedores y módulos futuros. Incluye `haldx_load_cartridge`,
   `haldx_run`, `haldx_run_interactive`, logging, diagnóstico y metadata.

Las calling conventions x86 del invitado (`cdecl`, `stdcall`, `thiscall`,
`fastcall`) son un tercer ABI, interno al lifter/HLE, y nunca aparecen en las
cabeceras del host.

## Lenguajes y responsabilidades

| Capa | Lenguaje | Motivo |
|---|---|---|
| Código del juego recompilado | C | lo genera el lifter; es el oráculo de paridad |
| Consola, HLE y plataforma | C++20 | Win32, COM, D3D9, DXVK y SDL están en C++ |
| Fronteras públicas | ABI C | estable entre compiladores, lenguajes y versiones |
| Herramientas y servicios de host | Rust | seguridad y ergonomía; se conecta por ABI C |
| Shell Android | Java/Kotlin | actividad, permisos, ciclo de vida |

La regla es **un dueño por módulo y un solo ABI en la frontera**. Duplicar una
misma función en C++ y Rust es un error de arquitectura.

## Port kit (`haldx::port`)

| Target | Contenido |
|---|---|
| `haldx::haldx_port` | config `clave=valor`, parser de remap teclado/mando, tabla DIK, lector AntiMicroX, mezclador PCM, resampler, watchdog de audio y ajuste de CPU/hilos |
| `haldx::haldx_port_sdl` | salida de audio SDL3 y contadores `SdlAudioStats` |
| `haldx::d3d9` | puente D3D9 → DXVK Native, reemplazo de texturas, post-procesado (escalar y LUT), ventana DXVK y hooks Linux |
| `haldx::sdl3_host` | ventana SDL3, eventos, remap, perfiles, capturas y teclas programadas |

Las claves, voces, offsets y hooks de cada juego quedan en el cartucho.

## Runtime y HLE genérico

En `haldx/runtime/` viven las cabeceras comunes del runtime invitado:
memoria y heap, frame pacer, arena del puente D3D9, guard de thunks, log con
filtro `HALDX_LOG_LEVEL` y `GameProfile`.

En `haldx/runtime/hle/` están los módulos HLE genéricos (se incluyen en la
unidad de compilación del runtime del cartucho): archivos Win32, hilos/timers,
audio DirectSound, kernel32, compatibilidad, ventanas, core/GDI/TAPI/comm,
charset/formato/recursos y feedback de DirectInput. Los datos que cambian entre
juegos se obtienen de `GameProfile`.

Ver [GAMEPROFILE.md](GAMEPROFILE.md) y [CARTRIDGE.md](CARTRIDGE.md).

## Gráficos

La consola presenta el contrato **Direct3D 9**. En Linux el puente genérico
`haldx::d3d9` traduce a DXVK Native; en Windows se puede usar D3D9 nativo como
oráculo. DXVK es una dependencia y no se reescribe. El puente expone hooks
genéricos de reemplazo de texturas y post-procesado (escalar y LUT de color);
los ajustes de shaders, estados, HUD, presets o widescreen de un juego son
hooks/config del cartucho, no un segundo renderer. Ver [GRAPHICS.md](GRAPHICS.md).

## Fuera del alcance de la versión inicial

- HLE completo de Win32.
- Runtime de invitado dentro de `haldx` (hoy lo aporta cada cartucho).
- Empaquetado Android.
- Assets o código recompilado de juegos en este repositorio.

## Relación con proyectos de cartucho

Un proyecto de cartucho incluye el C liftado, su `GameProfile`, los hooks y
parches propios del juego, el runtime/HLE específico y su build. `haldx` no
depende de ningún cartucho concreto y se mantiene genérico.
