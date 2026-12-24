// SPDX-License-Identifier: MIT
#include "core/context.h"

#include "core/cartridge_manifest.h"
#include "gfx/null_gfx.h"
#include "haldx/version.h"

#include <cmath>
#include <new>
#include <utility>

namespace haldx {

Context* to_context(haldx_ctx* ctx) {
    return ctx != nullptr ? &ctx->context : nullptr;
}

const Context* to_context(const haldx_ctx* ctx) {
    return ctx != nullptr ? &ctx->context : nullptr;
}

} // namespace haldx

extern "C" HALDX_API const char* haldx_version(void) {
    return HALDX_VERSION_STRING;
}

extern "C" HALDX_API uint32_t haldx_abi_version(void) {
    return HALDX_ABI_VERSION;
}

extern "C" HALDX_API const char* haldx_status_string(haldx_status status) {
    switch (status) {
    case HALDX_OK:
        return "ok";
    case HALDX_ERR_INVALID_ARGUMENT:
        return "invalid argument";
    case HALDX_ERR_OUT_OF_MEMORY:
        return "out of memory";
    case HALDX_ERR_UNSUPPORTED:
        return "unsupported";
    case HALDX_ERR_NO_CARTRIDGE:
        return "no cartridge loaded";
    case HALDX_ERR_CARTRIDGE_LOAD:
        return "cartridge could not be loaded";
    case HALDX_ERR_CARTRIDGE_SYMBOL:
        return "cartridge entry point missing";
    case HALDX_ERR_CARTRIDGE_ABI:
        return "cartridge ABI mismatch";
    case HALDX_ERR_ALREADY_LOADED:
        return "cartridge already loaded";
    case HALDX_ERR_CARTRIDGE_FAILED:
        return "cartridge callback failed";
    case HALDX_ERR_INTERNAL:
        return "internal error";
    default:
        return "unknown status";
    }
}

extern "C" HALDX_API haldx_ctx* haldx_create(const haldx_config* config) {
    if (config != nullptr && config->struct_size < static_cast<uint32_t>(sizeof(haldx_config))) {
        return nullptr;
    }

    auto* ctx = new (std::nothrow) haldx_ctx();
    if (ctx == nullptr) {
        return nullptr;
    }

    try {
        if (config != nullptr) {
            ctx->context.config = *config;
            if (config->game_root != nullptr) {
                ctx->context.game_root = config->game_root;
            }
            ctx->context.logger = haldx::Logger(config->log, config->log_user);
        }
        ctx->context.gfx = std::make_unique<haldx::NullGfx>();
    } catch (...) {
        delete ctx;
        return nullptr;
    }
    return ctx;
}

extern "C" HALDX_API void haldx_destroy(haldx_ctx* ctx) {
    if (ctx == nullptr) {
        return;
    }
    haldx_unload_cartridge(ctx);
    delete ctx;
}

extern "C" HALDX_API haldx_status haldx_load_cartridge(haldx_ctx* ctx, const char* path) {
    auto* context = haldx::to_context(ctx);
    if (context == nullptr || path == nullptr || path[0] == '\0') {
        return HALDX_ERR_INVALID_ARGUMENT;
    }
    if (context->cartridge != nullptr) {
        return HALDX_ERR_ALREADY_LOADED;
    }

    try {
        std::string resolved_path;
        haldx::CartridgeManifest manifest;
        std::string error;
        haldx_status status = haldx::resolve_cartridge(path, resolved_path, manifest, error);
        if (status != HALDX_OK) {
            context->logger.log(HALDX_LOG_ERROR, error);
            return status;
        }
        if (context->game_root.empty() && !manifest.assets.empty()) {
            context->game_root = manifest.assets;
        }
        auto cartridge = std::make_unique<haldx::Cartridge>();
        status = cartridge->load(resolved_path, ctx, error,
                                 manifest.present ? manifest.id.c_str() : nullptr);
        if (status != HALDX_OK) {
            context->logger.log(HALDX_LOG_ERROR, error);
            return status;
        }
        context->cartridge = std::move(cartridge);
        return HALDX_OK;
    } catch (...) {
        context->logger.log(HALDX_LOG_ERROR, "out of memory while loading the cartridge");
        return HALDX_ERR_OUT_OF_MEMORY;
    }
}

extern "C" HALDX_API void haldx_unload_cartridge(haldx_ctx* ctx) {
    auto* context = haldx::to_context(ctx);
    if (context == nullptr || context->cartridge == nullptr) {
        return;
    }
    context->cartridge->unload(ctx);
    context->cartridge.reset();
}

extern "C" HALDX_API haldx_status haldx_tick(haldx_ctx* ctx, double dt_seconds) {
    auto* context = haldx::to_context(ctx);
    if (context == nullptr) {
        return HALDX_ERR_INVALID_ARGUMENT;
    }
    if (!std::isfinite(dt_seconds) || dt_seconds < 0.0) {
        return HALDX_ERR_INVALID_ARGUMENT;
    }
    if (context->cartridge == nullptr) {
        return HALDX_ERR_NO_CARTRIDGE;
    }
    return context->cartridge->tick(ctx, dt_seconds);
}

extern "C" HALDX_API haldx_status haldx_present(haldx_ctx* ctx) {
    auto* context = haldx::to_context(ctx);
    if (context == nullptr || context->gfx == nullptr) {
        return HALDX_ERR_INTERNAL;
    }

    haldx_status status = context->gfx->begin_frame();
    if (status != HALDX_OK) {
        return status;
    }
    status = context->gfx->present();
    if (status != HALDX_OK) {
        return status;
    }
    status = context->gfx->end_frame();
    if (status != HALDX_OK) {
        return status;
    }
    ++context->frame_count;
    return HALDX_OK;
}

extern "C" HALDX_API haldx_status haldx_run(haldx_ctx* ctx, uint64_t max_ticks) {
    constexpr double kFixedDelta = 1.0 / 60.0;
    for (uint64_t frame = 0; frame < max_ticks; ++frame) {
        haldx_status status = haldx_tick(ctx, kFixedDelta);
        if (status != HALDX_OK) {
            return status;
        }
        status = haldx_present(ctx);
        if (status != HALDX_OK) {
            return status;
        }
    }
    return HALDX_OK;
}

extern "C" HALDX_API haldx_status haldx_run_interactive(haldx_ctx* ctx, int* exit_code) {
    auto* context = haldx::to_context(ctx);
    if (context == nullptr) {
        return HALDX_ERR_INVALID_ARGUMENT;
    }
    if (context->cartridge == nullptr) {
        return HALDX_ERR_NO_CARTRIDGE;
    }
    int code = 0;
    const haldx_status status = context->cartridge->run_interactive(ctx, code);
    if (status == HALDX_OK && exit_code != nullptr) {
        *exit_code = code;
    }
    return status;
}

extern "C" HALDX_API void haldx_log(haldx_ctx* ctx, haldx_log_level level, const char* message) {
    auto* context = haldx::to_context(ctx);
    if (context == nullptr || message == nullptr) {
        return;
    }
    context->logger.log(level, message);
}

extern "C" HALDX_API const char* haldx_cartridge_id(const haldx_ctx* ctx) {
    const auto* context = haldx::to_context(ctx);
    if (context == nullptr || context->cartridge == nullptr) {
        return "";
    }
    return context->cartridge->id();
}

extern "C" HALDX_API const char* haldx_cartridge_name(const haldx_ctx* ctx) {
    const auto* context = haldx::to_context(ctx);
    if (context == nullptr || context->cartridge == nullptr) {
        return "";
    }
    return context->cartridge->name();
}

extern "C" HALDX_API const char* haldx_cartridge_version(const haldx_ctx* ctx) {
    const auto* context = haldx::to_context(ctx);
    if (context == nullptr || context->cartridge == nullptr) {
        return "";
    }
    return context->cartridge->version();
}

extern "C" HALDX_API const char* haldx_game_root(const haldx_ctx* ctx) {
    const auto* context = haldx::to_context(ctx);
    return context != nullptr ? context->game_root.c_str() : "";
}

extern "C" HALDX_API uint64_t haldx_frame_count(const haldx_ctx* ctx) {
    const auto* context = haldx::to_context(ctx);
    return context != nullptr ? context->frame_count : 0;
}
