# Diagnóstico

haldx incluye un módulo de diagnóstico independiente del juego detrás del ABI
C (`haldx/diag.h`). El cartucho lo activa una vez al arrancar; la consola no
conoce offsets del juego.

## Qué ofrece

- Log estructurado de eventos (`haldx_diag_emit`) con un anillo en memoria de
  tamaño acotado (`HALDX_DIAG_MAX_EVENTS`, 64 por defecto).
- Log de texto opcional (`log_path`), creado junto con sus directorios.
- Captura opcional de señales fatales (`HALDX_DIAG_FLAG_INSTALL_SIGNALS`,
  POSIX): escribe `crash-<pid>.txt` en `crash_dir` con señal/`si_code`,
  `fault_addr`, `host_pc`/`host_offset` relativo al ejecutable principal, la
  traducción de memoria invitada registrada y los últimos eventos retenidos.
  Después vuelve a lanzar la señal con la disposición por defecto para que el
  sistema genere core dump.
- `haldx_diag_set_guest` registra un mapeo de RAM invitada
  (`host_base`/`host_size`/`guest_base`); las fallas dentro de ese rango se
  informan como `guest_fault=<dirección invitada>`.
- `haldx_diag_snapshot` devuelve los eventos retenidos como texto para
  herramientas y tests.

## Formato de línea de evento

```
<epoch_ms> [<LEVEL>] <category>: <message>
```

`LEVEL` es `TRACE`, `DEBUG`, `INFO`, `WARN` o `ERROR`. Si falta la categoría se
muestra `general`. Los textos se truncan a `HALDX_DIAG_MESSAGE_MAX` y
`HALDX_DIAG_CATEGORY_MAX`.

## Formato del resumen de crash

```
haldx crash summary
signal=11 (SIGSEGV) si_code=1 pid=123 tid=123
fault_addr=0x7f5d66003058
host_pc=0x562d47f0b458 host_offset=0x43b458
guest=guest-ram host_base=0x7f5ce8000000 host_size=0x20000000 guest_base=0x0
guest_fault=0x7e003058
events=3
<eventos retenidos>
```

Si `fault_addr` cae fuera del mapeo invitado, `guest_fault` no aparece.

## Uso desde un cartucho

- Inicializar con las rutas y metadata propias del cartucho; no poner offsets
  ni nombres de pantallas en haldx.
- Emitir eventos del juego (UI, overlays, input o progreso) con
  `haldx_diag_emit` y mantener los mensajes estables para parsear logs.
- Registrar el mapeo de RAM invitada después de mapearla; actualizarlo si
  cambia.
- La captura de señales es POSIX por ahora; en Windows funcionan el log y el
  anillo, y la captura de crash queda pendiente.
- El llamador debe serializar `haldx_diag_init`/`haldx_diag_shutdown`;
  `haldx_diag_emit` es seguro entre hilos porque usa mutex.

## Verificación

`tests/test_diag.cpp` cubre configuración inválida, truncado del anillo y del
snapshot, formato del log, registro de memoria invitada, shutdown y (en POSIX)
un proceso hijo que recibe `SIGSEGV` y genera `crash-<pid>.txt` con
`fault_addr`, `guest_fault` y el último evento.
