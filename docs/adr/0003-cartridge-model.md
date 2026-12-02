# ADR-0003: Cartridges are shared libraries with a C descriptor

- **Status:** Accepted
- **Date:** 2026-12-01

## Context

The console must load a game-specific payload (lifted C, hooks, config) without
knowing the game at compile time. A manifest alone cannot carry executable
behavior; a full executable per game duplicates the console.

## Decision

- A cartridge is a shared library (`.so`/`.dll`).
- It exports exactly one required C symbol:
  `haldx_cartridge_get_desc`.
- The returned descriptor carries metadata and `init`/`tick`/`shutdown`
  callbacks.
- The console validates `struct_size` before using any field.
- Game-specific hooks, offsets and asset paths live inside the cartridge.

## Consequences

- Adding a game means building a cartridge, not the console.
- The same cartridge can be loaded on Windows and Android (recompiled per
  target) as long as the ABI matches.
- The descriptor is extensible via `struct_size`; no C++ ABI is exposed.
- A future `haldx.cartridge` manifest will add declarative metadata and asset
  discovery without replacing the descriptor.
