// SPDX-License-Identifier: MIT
#include "haldx/hal.h"
#include "test_util.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

int main(int argc, char** argv) {
    HALDX_CHECK(argc == 2);
    const char* cartridge_path = argv[1];

    haldx_config config{};
    config.struct_size = static_cast<uint32_t>(sizeof(config));
    config.flags = HALD_X_FLAG_HEADLESS;

    haldx_ctx* ctx = haldx_create(&config);
    HALDX_CHECK(ctx != nullptr);

    HALDX_CHECK(haldx_load_cartridge(ctx, "this-path-must-not-exist.so") ==
                HALDX_ERR_CARTRIDGE_LOAD);

    haldx_status status = haldx_load_cartridge(ctx, cartridge_path);
    if (status != HALDX_OK) {
        std::fprintf(stderr, "load failed: %s\n", haldx_status_string(status));
        haldx_destroy(ctx);
        return 1;
    }

    HALDX_CHECK(std::strcmp(haldx_cartridge_id(ctx), "demo") == 0);
    HALDX_CHECK(std::strcmp(haldx_cartridge_version(ctx), "0.1.0") == 0);
    HALDX_CHECK(haldx_cartridge_name(ctx) != nullptr);
    HALDX_CHECK(haldx_load_cartridge(ctx, cartridge_path) == HALDX_ERR_ALREADY_LOADED);

    HALDX_CHECK(haldx_run(ctx, 3) == HALDX_OK);
    HALDX_CHECK(haldx_frame_count(ctx) == 3);

    haldx_unload_cartridge(ctx);
    HALDX_CHECK(std::strcmp(haldx_cartridge_id(ctx), "") == 0);
    HALDX_CHECK(haldx_tick(ctx, 1.0 / 60.0) == HALDX_ERR_NO_CARTRIDGE);

    haldx_destroy(ctx);
    return 0;
}
