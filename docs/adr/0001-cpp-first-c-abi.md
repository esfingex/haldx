# ADR-0001: C++ para la consola, C para el juego, ABI C y Rust para herramientas

- **Estado:** aceptado
- **Fecha:** 2026-12-01

## Contexto

haldx debe ejecutar juegos x86 recompilados en Windows y Android. Las piezas
tienen naturalezas distintas: el núcleo del juego es **C** generado y debe
seguir siendo el oráculo de paridad; Win32/COM/D3D9/DXVK son territorio
**C++**; las herramientas de host y algunos servicios se benefician de la
seguridad de **Rust**; y módulos en distintos lenguajes tienen que llamarse
entre sí.

## Decisión

- El núcleo del juego generado queda en C.
- La consola, el HLE y los backends de plataforma se implementan en C++20.
- Toda frontera entre módulos se expone con **ABI C**.
- Rust se usa para herramientas de host y servicios donde aporta una ventaja
  clara, conectados por el mismo ABI C.
- No se mantienen implementaciones duplicadas en C++ y Rust del mismo módulo.

## Consecuencias

- Hay una costura estable; los lenguajes pueden cambiar por detrás sin
  recompilar todo.
- DXVK sigue siendo C++ y se envuelve, no se reescribe.
- “100% Rust” no es un objetivo.
