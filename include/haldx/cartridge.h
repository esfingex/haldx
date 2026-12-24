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

/* A cartridge is a shared library with exactly one exported C entry point:
 *
 *     HALDX_CARTRIDGE_API const haldx_cartridge_desc* haldx_cartridge_get_desc(void);
 *
 * The console dlopen()s/LoadLibrary()s the file, resolves the entry point, and
 * validates struct_size before touching any callback. */
#define HALDX_CARTRIDGE_ENTRY "haldx_cartridge_get_desc"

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

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* HALDX_CARTRIDGE_H */
