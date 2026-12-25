# ADR-0002: DXVK es el backend gráfico

- **Estado:** aceptado
- **Fecha:** 2026-12-01

## Contexto

Los juegos llaman a Direct3D 9. Escribir un traductor D3D9 → Vulkan desde cero
es un proyecto de años y duplica trabajo probado. DXVK ya implementa D3D9,
D3D10 y D3D11 sobre Vulkan, y DXVK Native cubre las ventanas en Android. La
complejidad restante es de integración: WSI, D3DX, estados, shaders y ajustes
por juego.

## Decisión

- La consola expone una costura gráfica pequeña orientada a D3D9.
- DXVK es el backend principal en Android; en Windows es una opción, con D3D9
  nativo como referencia/oráculo.
- El renderer nunca se reescribe en Rust ni en C++.
- Los ajustes de render de cada juego viven en el cartucho (hooks/config), no
  en un segundo renderer.

## Consecuencias

- haldx depende del build y la licencia de DXVK (zlib) en lugar de mantener un
  renderer propio.
- WSI y creación del dispositivo son específicos de plataforma y quedan detrás
  de la costura.
- Un backend principal por plataforma; no se usan D3D9 nativo + GLES + DXVK a
  la vez.
