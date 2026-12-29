# Rendimiento y auto-tuning por equipo

`haldx::port` incluye detección de hardware y ajuste automático de hilos para
cualquier equipo, sin valores hardcodeados por CPU/GPU.

## 1. Detección de hardware

`haldx::port::detectHardware()` devuelve `HardwareInfo`:

- `cpu_model`, `logical_cpus`, `physical_cores`, `smt`, `numa_nodes`,
  `max_freq_khz`, `cache_l3_kb`.
- `gpu_name` desde `/sys/class/drm/card*/device` (`vendor:device(driver)`), o
  la variable `HALDX_GPU_ID` como override.
- `fingerprint`: hash estable de las características anteriores (CPU, GPU,
  topología, caché, frecuencia), usado para guardar/reusar la calibración.

`getHardwareSummary()` y `getHardwareFingerprint()` exponen el resumen y el
fingerprint para logs/diagnóstico.

## 2. Políticas de hilos

`tuneThread(role, name)` asigna afinidad y prioridad (best-effort; si el
sistema no permite afinidad/prioridad, continúa sin fallar):

- `RENDER_MAIN`: con política `auto` (default), el hilo principal del guest se
  fija a un núcleo físico (sin hermano SMT) y prioridad alta; con `all` queda
  libre para el scheduler del SO.
- `GUEST_AUDIO`: núcleo físico dedicado distinto del principal (si hay ≥2
  núcleos físicos).
- `BACKGROUND_WORKER`: resto de CPUs permitidas, excluyendo el núcleo físico
  principal; así los workers no compiten con el hilo del guest.

`setThreadPolicy()` / `getThreadPolicy()` / `threadPolicyName()` permiten
elegir `ThreadPolicy::AUTO` o `ThreadPolicy::ALL_CORES`.

## 3. Auto-calibración empírica

`autotuneStart(false)` carga la calibración guardada si coincide el
fingerprint; si no existe, inicia una calibración comparando `auto` vs `all`
midiendo ventanas reales de frame time (`autotuneStep(avg_ms, cpu_ms)`):

- `HALDX_AUTOTUNE=0` desactiva la calibración.
- `HALDX_AUTOTUNE=1` o `force` fuerza recalibrar.
- `HALDX_AUTOTUNE_WINDOWS=N` ventanas por candidato (default 2).
- `HALDX_AUTOTUNE_FILE=path` cambia el archivo de caché (default
  `$XDG_CACHE_HOME/haldx/autotune.conf` o `~/.cache/haldx/autotune.conf`).

La calibración aplica cada candidato al hilo llamante, elige el menor
`avg_ms`, guarda `fingerprint/policy/avg_ms/cpu/gpu` y en arranques futuros se
reutiliza sola; si cambia CPU/GPU/topología el fingerprint cambia y se
recalibra. `autotuneRunning()` y `autotuneStatus()` permiten diagnostics.

El cartucho NFSU2 llama a `initTopology()`, `tuneThread(RENDER_MAIN, ...)` y
`autotuneStart(false)` al arrancar el guest, y alimenta `autotuneStep()` con
cada ventana `perf` de 3 s. Deja en stderr `[haldx] hardware: ...`,
`[haldx] CPU topology: ...` y `[haldx] autotune: start/done ...`; la línea
`perf` de telemetría añade `policy=<auto|all> tune=<0|1>`.

## Límites

El hilo del guest sigue siendo secuencial (~1 núcleo de trabajo pesado); el
auto-tuning elimina migraciones/competencia y elige el mejor núcleo para cada
equipo, no convierte el guest en multihilo. El perfilado fino de hot paths y
PGO/LTO son los siguientes incrementos.
