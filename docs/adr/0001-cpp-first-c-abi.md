# ADR-0001: C++ first, C core, C ABI, Rust tools

- **Status:** Accepted
- **Date:** 2026-12-01

## Context

haldx needs to run recompiled x86 games on Windows and Android. The pieces have
different natures:

- the game core is generated **C** and must stay the parity oracle;
- Win32/COM/D3D9/DXVK are **C++** territory;
- host tools and future services benefit from **Rust**'s safety;
- modules written in different languages still have to call each other.

## Decision

- Keep the generated game core in C.
- Implement the console, HLE and platform backends in C++20.
- Expose every module boundary through a **C ABI**.
- Use Rust for host tools and for services where it clearly wins, attached via
  the same C ABI.
- Do not maintain duplicate C++ and Rust implementations of the same module.

## Consequences

- One stable seam; languages can be swapped behind it without recompiling the
  world.
- The Windows x86 host can start in C++ and migrate pieces to Rust later
  without a big-bang rewrite.
- DXVK remains C++ and is wrapped, not rewritten.
- “100% Rust” is explicitly not a goal.
