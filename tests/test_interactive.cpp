// SPDX-License-Identifier: MIT
#include "haldx/hal.h"
#include "test_util.h"

#include <cstdio>
#include <cstring>

int main(int argc, char** argv) {
    HALDX_CHECK(argc == 2);

    haldx_config config{};
    config.struct_size = static_cast<uint32_t>(sizeof(config));
    config.flags = HALD_X_FLAG_HEADLESS;
    haldx_ctx* ctx = haldx_create(&config);
    HALDX_CHECK(ctx != nullptr);
    HALDX_CHECK(haldx_load_cartridge(ctx, argv[1]) == HALDX_OK);
    HALDX_CHECK(std::strcmp(haldx_cartridge_id(ctx), "interactive-test") == 0);

    int exit_code = -1;
    HALDX_CHECK(haldx_run_interactive(ctx, &exit_code) == HALDX_OK);
    HALDX_CHECK(exit_code == 42);

    haldx_destroy(ctx);
    return 0;
}
