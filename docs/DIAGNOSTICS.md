# Diagnostics (structured events + crash summary)

haldx exposes a small, game-agnostic diagnostics module behind the public C ABI
(`haldx/diag.h`). Cartridges and embedders opt in once at startup; the console
does not depend on any game offsets.

## What lives in haldx

- Process-wide structured event log (`haldx_diag_emit`) with a bounded
  in-memory ring (`HALDX_DIAG_MAX_EVENTS`, default 64).
- Optional append-only text log (`log_path`), created with parent directories.
- Optional fatal-signal handler (`HALDX_DIAG_FLAG_INSTALL_SIGNALS`, POSIX):
  writes `crash-<pid>.txt` in `crash_dir` with signal/`si_code`, `fault_addr`,
  `host_pc`/`host_offset` (offset relative to the main executable image), the
  registered guest memory translation, and the retained ring events. It then
  re-raises with the default disposition so a core dump is still produced.
- `haldx_diag_set_guest` registers one host mapping of guest RAM
  (`host_base`/`host_size`/`guest_base`); fault addresses inside it are
  reported as `guest_fault=<guest address>`.
- `haldx_diag_snapshot` returns the retained events as text for tools/tests.

## Event line format

```
<epoch_ms> [<LEVEL>] <category>: <message>
```

`LEVEL` is one of `TRACE`, `DEBUG`, `INFO`, `WARN`, `ERROR`; a missing
category is printed as `general`. Messages/categories are truncated to
`HALDX_DIAG_MESSAGE_MAX`/`HALDX_DIAG_CATEGORY_MAX`.

## Crash summary format

```
haldx crash summary
signal=11 (SIGSEGV) si_code=1 pid=123 tid=123
fault_addr=0x7f5d66003058
host_pc=0x562d47f0b458 host_offset=0x43b458
guest=guest-ram host_base=0x7f5ce8000000 host_size=0x20000000 guest_base=0x0
guest_fault=0x7e003058
events=3
<retained event lines>
```

If `fault_addr` is outside the guest mapping, `guest_fault` is omitted.

## Rules for cartridges

- Initialize with the cartridge's own paths and game metadata; do not add
  game offsets or screen names here.
- Emit game-specific events (UI, overlay, input or progression state) through
  `haldx_diag_emit`; keep messages stable for log parsing.
- Register the guest RAM mapping after the guest memory is mapped; update it if
  the mapping changes.
- The signal handler is POSIX-only currently; Windows uses the same event
  log/ring, and crash summarization there is a follow-up.
- `haldx_diag_init`/`haldx_diag_shutdown` must be serialized by the caller;
  `haldx_diag_emit` is mutex-protected and safe from multiple threads.

## Verification

`tests/test_diag.cpp` covers invalid config, event ring/snapshot truncation,
log file format, guest registration, shutdown, and (POSIX) a forked `SIGSEGV`
child producing `crash-<pid>.txt` with `fault_addr`, `guest_fault` and the
last event.
