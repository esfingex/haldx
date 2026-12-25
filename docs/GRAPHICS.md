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
