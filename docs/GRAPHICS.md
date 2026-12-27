# Gráficos

## El contrato

Los juegos recompilados llaman a **Direct3D 9**. Ese es el contrato estable
que debe cumplir la consola. El renderer no se reescribe: se traduce.

```
juego (C recompilado)
      │  API D3D9
      ▼
costura gráfica de haldx (ABI C / interfaz C++)
      │
      ├── backend DXVK        D3D9 → Vulkan (Android y opcionalmente Windows)
      └── backend D3D9 nativo referencia / oráculo en Windows
```

## Qué aporta DXVK

DXVK implementa Direct3D 9/10/11 sobre Vulkan, incluida la traducción de
shaders y la gestión de estado. Existe para Windows y como DXVK Native para
Android. haldx lo enlaza por sus entradas C (`Direct3DCreate9`) y no lo
reimplementa.

## Qué queda pendiente o fuera de haldx

- **WSI**: creación del swapchain sobre `HWND` (Windows) o `ANativeWindow`
  (Android).
- **D3DX**: si el juego enlaza D3DX estáticamente, corre como código invitado;
  si lo carga como DLL, el HLE debe resolverla. DXVK procesa el bytecode DXSO,
  no D3DX.
- **Arreglos por juego**: estados, formatos, quirks de función fija, shaders,
  render targets, widescreen/HUD. Son hooks/config del cartucho, no un segundo
  renderer.
- **Otras APIs**: D3D8 (D8VK), DDraw y OpenGL son backends futuros, no parte
  de esta versión.

## Reglas

1. Un backend principal por plataforma; no usar D3D9 nativo + GLES + DXVK a la
   vez.
2. La costura es pequeña: crear dispositivo, begin/end frame, present y
   helpers de recursos.
3. Sin punteros del host en slots de 32 bits del invitado.
4. Registrar una vez cada llamada no soportada, con la dirección de retorno del
   invitado, para que el cartucho agregue un hook puntual.

## Estado actual

`src/gfx/backend.h` define la costura de presentación de la consola; `NullGfx`
acepta frames y no hace nada. El puente genérico Linux D3D9 → DXVK Native vive
en `haldx::d3d9` (`src/d3d9/`, `src/platform/linux/`, cabeceras en
`include/haldx/player/`) y se compila cuando `HALD_X_DXVK_INCLUDE_DIR` apunta a
los headers de DXVK Native. Los detalles de cada juego se pasan desde el
cartucho con setters de perfil o configuración.

### Hooks genéricos del puente D3D9

El puente no conoce ningún juego ni formato de mod: expone dos costuras
genéricas de C en `include/haldx/player/d3d9_bridge.h` para que cada cartucho
decida qué texturas reemplazar y qué post-procesado aplicar.

#### Reemplazo de texturas

`setD3D9TextureOverride(user, callback)` registra un callback que el puente
invoca al terminar de subir una textura del juego (unlock de la superficie
completa, nivel 0, sin `D3DLOCK_READONLY`, y solo la primera vez por textura):

```c
typedef int (*HaldxD3D9TextureOverrideFn)(
    void* user,
    const HaldxD3D9TextureUpload* upload,
    HaldxD3D9TextureReplacement* replacement);
```

- `HaldxD3D9TextureUpload` describe el upload original: `width`, `height`,
  `levels`, `format`, `pixels`, `pitch` y `size`. Los punteros solo son
  válidos durante la llamada al callback.
- El callback devuelve un valor distinto de cero y completa
  `HaldxD3D9TextureReplacement` con `width`, `height`, `format`, `level_count` y
  un array `levels` (`pixels`, `pitch`, `size`). Si devuelve `0`, se conserva
  la textura del juego.
- Formatos de reemplazo: BGRA8 (`format = 0` o `21`) o comprimidos
  `D3DFMT_DXT1`/`D3DFMT_DXT3`/`D3DFMT_DXT5`; cada nivel puede traer su propio
  `pitch`. Los píxeles se copian durante la llamada.
- Si se entrega un único nivel BGRA8 de dimensiones potencia de dos
  (`level_count = 1`), el puente genera la cadena de mipmaps; si se entregan
  varios niveles, los sube tal cual.
- El puente crea y cachea la textura de reemplazo y la sustituye en
  `SetTexture` sin tocar el objeto D3D9 original del juego ni sus descriptores.
- `setD3D9TextureOverride(nullptr, nullptr)` desactiva el hook.

El catálogo de mods, la decodificación de paquetes `.tpf`, los hashes TexMod y
las políticas de exclusión/ocultamiento viven en el cartucho (por ejemplo
`nfsu2-haldx`), no aquí.

#### Post-procesado y LUT de color

`setD3D9PostFx(&settings)` registra un pase fullscreen que se aplica sobre el
back buffer antes de presentar; `setD3D9PostFx(nullptr)` lo desactiva. La
estructura `HaldxD3D9PostFxSettings` (con `struct_size = sizeof(...)`) incluye:

| Campo | Rango efectivo | Uso |
|---|---|---|
| `contrast` | `0.25..2.5` | contraste (`1.0` = sin cambio) |
| `saturation` | `0..2.5` | saturación (`1.0` = sin cambio) |
| `sharpen` | `0..2.5` | nitidez (`0.0` = sin cambio) |
| `brightness` | `-0.5..0.5` | brillo (`0.0` = sin cambio) |
| `lut_width`, `lut_height` | `N*N` por `N`, `2 <= N <= 64` | tamaño de la LUT 2D |
| `lut_size` | `2..64` | lado `N` de la LUT |
| `lut_strength` | `0..1` | mezcla de la LUT (`0` la desactiva) |
| `lut_pixels` | `lut_width * lut_height * 4` bytes | píxeles BGRA8 de la LUT o `nullptr` |

La LUT es una imagen 2D BGRA8 con las slices de azul a lo largo de U, rojo
dentro de cada slice y verde a lo largo de V. `setD3D9PostFx` copia los
píxeles en el momento de configurarlo, así que el llamador puede liberar su
buffer después. El pase usa un shader `ps_3_0` propio, guarda/restaura el estado
del dispositivo con un StateBlock y restaura el render target y el depth
stencil anteriores. Si la LUT se declara pero su shader o textura no se pueden
crear, se registra un aviso y el pase cae al shader escalar sin LUT. Los
presets, valores por defecto y el parseo de PNG/LUT pertenecen al cartucho.

Ejemplo mínimo de registro desde un cartucho:

```cpp
#include <haldx/player/d3d9_bridge.h>

static int textureOverride(void* user, const HaldxD3D9TextureUpload* upload,
                           HaldxD3D9TextureReplacement* out) {
    // Buscar reemplazo para upload->width/height/format/pixels y completar out.
    // Devolver 1 para reemplazar o 0 para conservar la textura original.
    return 0;
}

void installGraphicsHooks(const uint8_t* lutBgra, uint32_t lutSize) {
    setD3D9TextureOverride(nullptr, textureOverride);

    HaldxD3D9PostFxSettings fx{};
    fx.struct_size = sizeof(fx);
    fx.contrast = 1.06f;
    fx.saturation = 1.06f;
    fx.sharpen = 0.25f;
    fx.brightness = 0.03f;
    fx.lut_width = lutSize * lutSize;
    fx.lut_height = lutSize;
    fx.lut_size = lutSize;
    fx.lut_strength = 0.65f;
    fx.lut_pixels = lutBgra;
    setD3D9PostFx(&fx);
}
```

Ver también la API completa en `include/haldx/player/d3d9_bridge.h`, los
overlays de archivos por `GameProfile` en [`GAMEPROFILE.md`](GAMEPROFILE.md) y la
implementación concreta de mods en `nfsu2-haldx`.
