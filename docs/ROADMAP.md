# Hoja de ruta

Cada hito tiene una verificación concreta antes de considerarse terminado.

## v0.1 — Esqueleto de la consola

- [x] ABI C (`haldx/hal.h`, `haldx/cartridge.h`).
- [x] Contexto, carga de cartuchos, ciclo tick/present y logging.
- [x] Cartucho demo (C++ + invitado C).
- [x] Backend gráfico nulo detrás de una costura.
- [x] Inspector de cartuchos en Rust.
- [x] Tests, CI Linux/Windows y formato.
- [x] ADR y documentación de arquitectura.

Verificación: `ctest`, `cargo test`, formato y build Linux/Windows x86.

## v0.2 — Plataforma y HLE

- [x] Kit de portabilidad: config, remap de teclado/mando, tabla DIK, perfiles
      AntiMicroX, mezclador PCM y salida SDL3.
- [x] Diagnóstico genérico: log estructurado y resumen de crash
      (`haldx/diag.h`; captura de señales en Windows pendiente).
- [x] Manifiesto `haldx.cartridge`, carga por directorio y `game_root`.
- [x] Host SDL3 genérico (`haldx::sdl3_host`): ventana, eventos, remap,
      perfiles, capturas y teclas programadas.
- [x] `GameProfile` estándar (`haldx/runtime/game_profile.h`).
- [x] Módulos HLE genéricos: archivos, hilos/timers, audio DirectSound,
      kernel32, compat, ventanas, core/GDI/TAPI/comm, charset/formato/recursos
      y feedback de DirectInput.
- [ ] Backend Android y HLE completo de Win32.

Verificación: un punto de entrada invitado llega a un stub determinista en
ambos targets.

## v0.3 — Gráficos

- [x] Puente D3D9 → DXVK Native genérico en `haldx::d3d9`.
- [x] Hooks genéricos Linux: reemplazo de texturas (BGRA8/DXT con mipmaps),
  post-procesado (contraste/saturación/nitidez/brillo) y LUT de color 2D.
- [ ] Backend DXVK detrás de la costura de presentación de la consola.
- [ ] Backend D3D9 nativo en Windows como oráculo.
- [ ] Un frame blanco/limpio desde un cartucho en Windows y Android.

Verificación: paridad de captura entre D3D9 nativo y DXVK para la misma escena.

## v0.4 — Runtime invitado

- [ ] Cargador PE, memoria invitada, dispatch, TLS e hilos dentro de haldx.
- [ ] Integrar el runtime de `pcrecomp` y el C generado.
- [ ] Ejecutar la primera función liftada y comparar con el host Windows.

Verificación: alcanzar el límite documentado del CRT invitado en ambos
targets.

## v0.5 — Cartucho de referencia

- [ ] Arranque, intros, menús, gameplay y guardar/cargar.
- [ ] Compatibilidad de vídeo/entrada, hooks del juego y detección de assets
      aportados por el usuario.
- [ ] Los hooks de cada juego viven en su repositorio de cartucho, no aquí.

Verificación: un recorrido guionado de gameplay alcanza el mismo estado que el
host de referencia.

## v1.0 — Familia multi-cartucho

- [ ] Segundo juego como cartucho sobre la misma consola.
- [ ] Extraer HLE/gráficos compartidos y eliminar forks por juego.
- [ ] Documentar qué es reutilizable y qué es propio de cada juego.

A largo plazo la misma consola puede alojar otros juegos x86; eso requiere
backends D3D8/DDraw/OpenGL y más cobertura Win32, y no es un compromiso de
v1.0.
