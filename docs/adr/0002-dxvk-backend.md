# ADR-0002: DXVK is the graphics backend

- **Status:** Accepted
- **Date:** 2026-12-01

## Context

Games call Direct3D 9. Writing a D3D9→Vulkan translator from scratch is a
multi-year project and duplicates proven work. DXVK already implements D3D9
(and D3D10/11) on Vulkan, and DXVK Native covers Android windowing.

The remaining complexity is integration: WSI, D3DX, state/shader quirks and
per-game rendering fixes.

## Decision

- The console exposes a small D3D9-facing graphics seam.
- DXVK is the primary backend on Android; on Windows it is an option, with
  native D3D9 as the reference/oracle.
- The renderer is never rewritten in Rust or C++.
- Per-game rendering fixes live in the cartridge (hooks/config), not in a
  second renderer.

## Consequences

- haldx depends on DXVK's build and license (zlib) rather than owning a
  renderer.
- WSI and device creation are platform-specific and stay behind the seam.
- One primary backend per platform; no simultaneous `native_d3d9` + GLES +
  DXVK paths.
