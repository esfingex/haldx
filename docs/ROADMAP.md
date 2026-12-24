# Roadmap

Each milestone has a concrete verification gate before it is considered done.

## v0.1 — Console skeleton (current)

- [x] C ABI (`haldx/hal.h`, `haldx/cartridge.h`).
- [x] Console context, cartridge loader, tick/present loop, logging.
- [x] Demo cartridge (C++ + C guest stub).
- [x] Null graphics backend behind a renderer seam.
- [x] Rust cartridge inspector.
- [x] Unit tests, Linux/Windows CI, formatting.
- [x] ADRs and architecture documentation.

Gate: `ctest`, `cargo test`, format check, build on Linux and Windows x86.

## v0.2 — Platform services and HLE foundation

- Files, threads, time and logging behind the C ABI.
- Generic diagnostics: structured event log + crash summary (`haldx/diag.h`;
  Windows signal capture still pending).
- Win32 HLE skeleton (kernel32/user32 subset) with a strict “unimplemented”
  path that names the import and guest return address.
- Android platform backend (dlopen, AAudio, ANativeWindow) — compile-only first.
- Port kit: generic config loader, SDL3 key/pad remap parser, AntiMicroX
  `.amgp` reader, PCM mixer and SDL3 audio output (`haldx::port`). Landed
  early; runtime-header ownership is now shared from `haldx/runtime/` and
  `haldx/port/dik.h` .
- Cartridge manifest (`haldx.cartridge`), project-directory loading and
  asset root .
- Generic SDL3 host kit (`haldx::sdl3_host`) with window/event loop, D3D9
  host-window binding, remap, AntiMicroX profiles, screenshots and scripted
  keys .
- Standard `GameProfile` seam (`haldx/runtime/game_profile.h`) and generic HLE
  modules for Win32 core/GDI/TAPI/comm/compat/window/threads/audio/files
  ; cartridge supplies game facts and policy hooks.

Gate: a guest entry point reaches a deterministic stub on both targets.

## v0.3 — Graphics

- Generic D3D9 → DXVK Native bridge and DXVK window helper moved into
  `haldx::d3d9` ; per-game profile hooks are passed in by
  the cartridge.
- DXVK backend behind the seam (device creation, swapchain, present).
- Windows native D3D9 backend as oracle.
- One white/clear frame from a cartridge on Windows and Android.

Gate: frame capture parity between the D3D9 oracle and DXVK for the same scene.

## v0.4 — Guest runtime

- PE loader, guest memory, dispatch, TLS, threads.
- Integrate the existing `pcrecomp` runtime and generated C.
- First lifted function executes; difftest against the Windows host.

Gate: the documented guest CRT boundary is reached on both targets.

## v0.5 — Reference cartridge

- Boot, intro, menu, gameplay loop and save/load flow.
- Display/input compatibility, game hooks and user-provided asset discovery.
- Per-game hooks live in an external cartridge repository, not in the
  console.

Gate: a scripted gameplay path reaches the same state as the reference host.

## v1.0 — Multi-cartridge family

- Second game as a cartridge using the same console.
- Extract shared HLE/gfx work; delete per-game forks.
- Document what is reusable and what is game-specific.

Long-term, the same console can host other x86 PC games. That requires D3D8/
DDraw/OpenGL backends and broader Win32 coverage; it is not a v1.0 promise.
