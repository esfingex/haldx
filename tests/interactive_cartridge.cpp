// SPDX-License-Identifier: MIT
#include "haldx/cartridge.h"
#include "haldx/hal.h"

namespace {

struct State {
    int ticks = 0;
};

State g_state;

haldx_status interactive_tick(void* user, haldx_ctx* /*ctx*/, double /*dt_seconds*/) {
    auto* state = static_cast<State*>(user);
    ++state->ticks;
    return HALDX_OK;
}

constexpr haldx_cartridge_desc kDesc = {
    .struct_size = static_cast<uint32_t>(sizeof(haldx_cartridge_desc)),
    .id = "interactive-test",
    .name = "interactive test cartridge",
    .version = "0.1.0",
    .user = &g_state,
    .init = nullptr,
    .tick = interactive_tick,
    .shutdown = nullptr,
};

} // namespace

extern "C" HALDX_CARTRIDGE_API const haldx_cartridge_desc* haldx_cartridge_get_desc(void) {
    return &kDesc;
}

extern "C" HALDX_CARTRIDGE_API int haldx_cartridge_run(haldx_ctx* /*ctx*/) {
    return 42;
}
