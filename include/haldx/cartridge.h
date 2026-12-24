// SPDX-License-Identifier: MIT
#ifndef HALDX_CARTRIDGE_H
#define HALDX_CARTRIDGE_H

#include "haldx/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#define HALDX_CARTRIDGE_API __declspec(dllexport)
#else
#define HALDX_CARTRIDGE_API __attribute__((visibility("default")))
#endif

/* A cartridge is a shared library with exactly one required exported C entry
 * point:
 *
 *     HALDX_CARTRIDGE_API const haldx_cartridge_desc* haldx_cartridge_get_desc(void);
 *
 * The console dlopen()s/LoadLibrary()s the file, resolves the entry point, and
 * validates struct_size before touching any callback. */
#define HALDX_CARTRIDGE_ENTRY "haldx_cartridge_get_desc"

/* Optional interactive entry point for hosts that can present a full game
 * window/event loop instead of driving tick()/present() themselves:
 *
 *     int haldx_cartridge_run(haldx_ctx* ctx);
 *
 * It returns the process exit code. Cartridges without it remain headless
 * tick/present cartridges. */
#define HALDX_CARTRIDGE_RUN_ENTRY "haldx_cartridge_run"

typedef struct haldx_cartridge_desc {
    uint32_t struct_size; /* sizeof(haldx_cartridge_desc) */
    const char* id;       /* stable machine id, e.g. "example" */
    const char* name;     /* human readable */
    const char* version;  /* cartridge version */
    void* user;           /* passed back to every callback */

    /* Optional. Called once after load, before the first tick. */
    haldx_status (*init)(void* user, haldx_ctx* ctx);

    /* Required. One simulation step; dt_seconds is finite and >= 0. */
    haldx_status (*tick)(void* user, haldx_ctx* ctx, double dt_seconds);

    /* Optional. Called on unload/destroy if init succeeded. */
    void (*shutdown)(void* user, haldx_ctx* ctx);
} haldx_cartridge_desc;

typedef const haldx_cartridge_desc* (*haldx_cartridge_get_desc_fn)(void);

HALDX_CARTRIDGE_API const haldx_cartridge_desc* haldx_cartridge_get_desc(void);

/* Optional interactive entry point. Cartridges that want a host-driven window
 * loop export it; the console calls it before falling back to tick/present. */
HALDX_CARTRIDGE_API int haldx_cartridge_run(haldx_ctx* ctx);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* HALDX_CARTRIDGE_H */
