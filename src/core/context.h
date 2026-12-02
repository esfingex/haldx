// SPDX-License-Identifier: MIT
#ifndef HALDX_CONTEXT_H
#define HALDX_CONTEXT_H

#include "core/cartridge.h"
#include "core/log.h"
#include "gfx/backend.h"
#include "haldx/hal.h"

#include <cstdint>
#include <memory>
#include <string>

namespace haldx {

struct Context {
    haldx_config config{};
    std::string game_root;
    Logger logger;
    std::unique_ptr<Cartridge> cartridge;
    std::unique_ptr<GfxBackend> gfx;
    uint64_t frame_count = 0;
};

} // namespace haldx

/* The C header only forward-declares this type. The definition lives here so
 * public headers stay pure C. */
struct haldx_ctx {
    haldx::Context context;
};

namespace haldx {

Context* to_context(haldx_ctx* ctx);
const Context* to_context(const haldx_ctx* ctx);

} // namespace haldx

#endif // HALDX_CONTEXT_H
