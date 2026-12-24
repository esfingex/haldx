# Graphics

## The contract

Recompiled games call **Direct3D 9**. That is the stable contract the console
must satisfy. The renderer is not rewritten; it is translated.

```
game (recompiled C)
      │  D3D9 API
      ▼
haldx gfx seam (C ABI / C++ interface)
      │
      ├── DXVK backend        D3D9 → Vulkan (Android and optionally Windows)
      └── native D3D9 backend Windows reference / oracle
```

## What is already solved

DXVK implements Direct3D 9/10/11 on Vulkan, including shader translation and
state management. It exists for Windows and as DXVK Native for Android. haldx
links it through its C entry points (`Direct3DCreate9`) and never reimplements
it.

## What remains

- **WSI**: swapchain creation on `HWND` (Windows) vs `ANativeWindow` (Android).
- **D3DX**: if the game statically links D3DX, it runs as recompiled guest code;
  if it loads a DLL, the HLE must resolve it. DXVK handles the resulting DXSO
  bytecode, not D3DX itself.
- **Per-game fixes**: state blocks, formats, fixed-function quirks, shader
  patches, render targets, widescreen/HUD offsets. These are hooks/config in
  the cartridge, not a second renderer.
- **Other APIs**: D3D8 (D8VK), DDraw (separate layer), OpenGL (platform GL).
  They are future backends, not part of v0.1.

## Rules

1. **One primary backend per platform.** No `native_d3d9` + `native_gles` +
   DXVK live at the same time.
2. **The seam is small**: create device, begin/end frame, present, resource
   helpers. Game-specific behavior stays in the cartridge.
3. **No host pointers in guest 32-bit slots.**
4. **Log every unsupported call once**, with the guest return address, so the
   cartridge can add a targeted hook instead of guessing.

## Current state

`src/gfx/backend.h` defines the console's presentation seam; `NullGfx` accepts
frames and does nothing. The generic Linux D3D9 → DXVK Native bridge lives in
`haldx::d3d9` (`src/d3d9/`, `src/platform/linux/`, headers under
`include/haldx/player/`) and is built when `HALD_X_DXVK_INCLUDE_DIR` points at
DXVK Native headers. Game-specific quirks stay in the cartridge and are passed
through small profile setters or config.
