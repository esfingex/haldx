// SPDX-License-Identifier: MIT
#ifndef HALDX_DIAG_H
#define HALDX_DIAG_H

#include "haldx/hal.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Process-wide diagnostics: structured event log + bounded crash ring.
 * The API is optional; a cartridge or embedder can initialize it once at
 * startup. All entry points are safe to call from multiple threads except
 * haldx_diag_init()/haldx_diag_shutdown(), which must be serialized. */

#define HALDX_DIAG_MESSAGE_MAX 384u
#define HALDX_DIAG_CATEGORY_MAX 24u
#define HALDX_DIAG_MAX_EVENTS 256u

enum haldx_diag_flags {
    /* Install fatal-signal handlers that write crash-<pid>.txt with signal,
     * fault address, host PC/offset, guest translation, guest last function,
     * best-effort host backtrace, loaded module maps and the last events,
     * then re-raise with the default disposition so a core dump is still
     * produced. POSIX only; ignored on unsupported platforms. */
    HALDX_DIAG_FLAG_INSTALL_SIGNALS = 1u << 0,
};

typedef struct haldx_diag_guest {
    uint32_t struct_size; /* sizeof(haldx_diag_guest) */
    const char* name;     /* optional label, kept by pointer */
    /* Host mapping of guest memory. If a crash address lies in
     * [host_base, host_base + host_size), the summary reports
     * guest_addr = guest_base + (fault_addr - host_base). */
    uint64_t host_base;
    uint64_t host_size;
    uint64_t guest_base;
} haldx_diag_guest;

typedef struct haldx_diag_config {
    uint32_t struct_size;  /* sizeof(haldx_diag_config) */
    const char* log_path;  /* optional append-only event log (UTF-8) */
    const char* crash_dir; /* optional directory for crash-<pid>.txt (UTF-8) */
    uint32_t ring_events;  /* events kept for crash dump; 0 -> 64, capped at 256 */
    uint32_t flags;        /* haldx_diag_flags */
} haldx_diag_config;

/* Configures the process-wide diagnostics module. Missing parent directories
 * for log_path/crash_dir are created. Replaces any previous configuration. */
HALDX_API haldx_status haldx_diag_init(const haldx_diag_config* config);
HALDX_API void haldx_diag_shutdown(void);

/* Records one event in the ring and, when configured, appends a line to the
 * log file. Format: "<epoch_ms> [<LEVEL>] <category>: <message>". */
HALDX_API void haldx_diag_emit(haldx_log_level level, const char* category, const char* message);

/* Registers the guest memory mapping used to translate fault addresses in
 * crash summaries. Returns HALDX_ERR_UNSUPPORTED when diagnostics is not
 * initialized. name may be NULL. */
HALDX_API haldx_status haldx_diag_set_guest(const haldx_diag_guest* guest);

/* Registers a pointer to a 32-bit slot holding the guest function address
 * currently executing (for example a cartridge's g_cur_func). The crash
 * handler samples the slot without locking and writes guest_func=<hex>.
 * Pass NULL to clear it. The slot must remain valid until cleared or until
 * haldx_diag_shutdown(). Returns HALDX_ERR_UNSUPPORTED before init. */
HALDX_API haldx_status haldx_diag_set_guest_func(const uint32_t* function_slot);

/* Number of events emitted since the last init. */
HALDX_API uint64_t haldx_diag_event_count(void);

/* Formats the retained ring events into buffer (NUL-terminated when size > 0).
 * Returns the number of bytes required excluding the terminator; if the
 * buffer is too small the output is truncated but still NUL-terminated. */
HALDX_API uint32_t haldx_diag_snapshot(char* buffer, uint32_t buffer_size);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* HALDX_DIAG_H */
