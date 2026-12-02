// SPDX-License-Identifier: MIT
#include "demo_guest.h"
#include "haldx/cartridge.h"
#include "haldx/hal.h"

#include <cstdint>
#include <cstdio>

namespace {

struct DemoState {
    int ticks = 0;
};

DemoState g_state;

haldx_status demo_init(void* user, haldx_ctx* ctx) {
    auto* state = static_cast<DemoState*>(user);
    state->ticks = 0;
    haldx_log(ctx, HALDX_LOG_INFO, "demo cartridge initialized");
    return HALDX_OK;
}

haldx_status demo_tick(void* user, haldx_ctx* ctx, double dt_seconds) {
    auto* state = static_cast<DemoState*>(user);
    const int value = demo_guest_step(state->ticks);
    char message[160];
    std::snprintf(message, sizeof(message), "tick=%d dt=%.4f guest=%d", state->ticks, dt_seconds,
                  value);
    haldx_log(ctx, HALDX_LOG_INFO, message);
    ++state->ticks;
    return HALDX_OK;
}

void demo_shutdown(void* user, haldx_ctx* ctx) {
    auto* state = static_cast<DemoState*>(user);
    char message[96];
    std::snprintf(message, sizeof(message), "demo cartridge shutdown after %d ticks", state->ticks);
    haldx_log(ctx, HALDX_LOG_INFO, message);
}

constexpr haldx_cartridge_desc kDemoDesc = {
    .struct_size = static_cast<uint32_t>(sizeof(haldx_cartridge_desc)),
    .id = "demo",
    .name = "haldx demo cartridge",
    .version = "0.1.0",
    .user = &g_state,
    .init = demo_init,
    .tick = demo_tick,
    .shutdown = demo_shutdown,
};

} // namespace

extern "C" HALDX_CARTRIDGE_API const haldx_cartridge_desc* haldx_cartridge_get_desc(void) {
    return &kDemoDesc;
}
