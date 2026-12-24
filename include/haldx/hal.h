// SPDX-License-Identifier: MIT
#ifndef HALDX_HAL_H
#define HALDX_HAL_H

#include "haldx/version.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Binary contract between the console and its modules. Bump only for
 * incompatible changes; additive changes use struct_size fields instead. */
#define HALDX_ABI_VERSION 1u

#if defined(_WIN32)
#if defined(HALD_X_BUILDING)
#define HALDX_API __declspec(dllexport)
#else
#define HALDX_API __declspec(dllimport)
#endif
#else
#define HALDX_API __attribute__((visibility("default")))
#endif

typedef enum haldx_status {
    HALDX_OK = 0,
    HALDX_ERR_INVALID_ARGUMENT = 1,
    HALDX_ERR_OUT_OF_MEMORY = 2,
    HALDX_ERR_UNSUPPORTED = 3,
    HALDX_ERR_NO_CARTRIDGE = 4,
    HALDX_ERR_CARTRIDGE_LOAD = 5,
    HALDX_ERR_CARTRIDGE_SYMBOL = 6,
    HALDX_ERR_CARTRIDGE_ABI = 7,
    HALDX_ERR_ALREADY_LOADED = 8,
    HALDX_ERR_CARTRIDGE_FAILED = 9,
    HALDX_ERR_INTERNAL = 10
} haldx_status;

typedef enum haldx_log_level {
    HALDX_LOG_TRACE = 0,
    HALDX_LOG_DEBUG = 1,
    HALDX_LOG_INFO = 2,
    HALDX_LOG_WARN = 3,
    HALDX_LOG_ERROR = 4
} haldx_log_level;

/* Called synchronously from the thread that logged. Must not throw, block for
 * long, or call back into haldx. */
typedef void (*haldx_log_fn)(void* user, haldx_log_level level, const char* message);

typedef struct haldx_config {
    uint32_t struct_size;  /* sizeof(haldx_config) at the caller's build */
    haldx_log_fn log;      /* optional */
    void* log_user;        /* passed to log */
    const char* game_root; /* optional UTF-8 path used by cartridges */
    uint32_t flags;
} haldx_config;

enum { HALD_X_FLAG_HEADLESS = 1u << 0 };

typedef struct haldx_ctx haldx_ctx;

HALDX_API const char* haldx_version(void);
HALDX_API uint32_t haldx_abi_version(void);
HALDX_API const char* haldx_status_string(haldx_status status);

/* Creates a console instance. config may be NULL for defaults. Returns NULL on
 * invalid arguments or allocation failure. The context is single-threaded:
 * every call must come from the same thread. */
HALDX_API haldx_ctx* haldx_create(const haldx_config* config);
HALDX_API void haldx_destroy(haldx_ctx* ctx);

/* Loads a cartridge and runs its init callback. `path` may be a shared
 * library, a directory containing haldx.cartridge, or the manifest file.
 * Returns HALDX_ERR_ALREADY_LOADED if one is already loaded. */
HALDX_API haldx_status haldx_load_cartridge(haldx_ctx* ctx, const char* path);
HALDX_API void haldx_unload_cartridge(haldx_ctx* ctx);

/* Advances the cartridge by dt_seconds. Haldx does not own a clock yet; the
 * embedder decides the cadence. dt must be finite and >= 0. */
HALDX_API haldx_status haldx_tick(haldx_ctx* ctx, double dt_seconds);

/* Presents one frame through the graphics backend (a null backend in v0.1). */
HALDX_API haldx_status haldx_present(haldx_ctx* ctx);

/* Convenience loop: tick + present max_ticks times, stopping on the first
 * error. max_ticks == 0 is a no-op. */
HALDX_API haldx_status haldx_run(haldx_ctx* ctx, uint64_t max_ticks);

/* Runs the optional interactive entry point exported by the cartridge
 * (HALDX_CARTRIDGE_RUN_ENTRY). Returns HALDX_ERR_UNSUPPORTED when the
 * cartridge only supports headless tick/present. exit_code may be NULL. */
HALDX_API haldx_status haldx_run_interactive(haldx_ctx* ctx, int* exit_code);

HALDX_API void haldx_log(haldx_ctx* ctx, haldx_log_level level, const char* message);

/* Metadata of the loaded cartridge; empty strings when none is loaded. The
 * pointers stay valid until unload/destroy. */
HALDX_API const char* haldx_cartridge_id(const haldx_ctx* ctx);
HALDX_API const char* haldx_cartridge_name(const haldx_ctx* ctx);
HALDX_API const char* haldx_cartridge_version(const haldx_ctx* ctx);

HALDX_API const char* haldx_game_root(const haldx_ctx* ctx);

HALDX_API uint64_t haldx_frame_count(const haldx_ctx* ctx);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* HALDX_HAL_H */
