// SPDX-License-Identifier: MIT
#include "haldx/diag.h"
#include "haldx/hal.h"
#include "test_util.h"

#include <stdint.h>
#include <string.h>

int main(void) {
    HALDX_CHECK(haldx_version() != NULL);
    HALDX_CHECK(strlen(haldx_version()) > 0);
    HALDX_CHECK(haldx_abi_version() == HALDX_ABI_VERSION);
    HALDX_CHECK(strcmp(haldx_status_string(HALDX_OK), "ok") == 0);
    HALDX_CHECK(haldx_status_string(HALDX_ERR_INVALID_ARGUMENT) != NULL);
    HALDX_CHECK(haldx_status_string((haldx_status)9999) != NULL);

    haldx_ctx* defaults = haldx_create(NULL);
    HALDX_CHECK(defaults != NULL);
    haldx_destroy(defaults);

    haldx_config bad = {0};
    bad.struct_size = 0;
    HALDX_CHECK(haldx_create(&bad) == NULL);

    haldx_config config = {0};
    config.struct_size = (uint32_t)sizeof(config);
    config.flags = HALD_X_FLAG_HEADLESS;

    haldx_ctx* ctx = haldx_create(&config);
    HALDX_CHECK(ctx != NULL);
    HALDX_CHECK(strcmp(haldx_cartridge_id(ctx), "") == 0);
    HALDX_CHECK(strcmp(haldx_game_root(ctx), "") == 0);
    HALDX_CHECK(haldx_tick(ctx, 1.0 / 60.0) == HALDX_ERR_NO_CARTRIDGE);
    HALDX_CHECK(haldx_tick(ctx, -1.0) == HALDX_ERR_INVALID_ARGUMENT);
    HALDX_CHECK(haldx_present(ctx) == HALDX_OK);
    HALDX_CHECK(haldx_frame_count(ctx) == 1);
    HALDX_CHECK(haldx_load_cartridge(ctx, NULL) == HALDX_ERR_INVALID_ARGUMENT);
    HALDX_CHECK(haldx_load_cartridge(ctx, "") == HALDX_ERR_INVALID_ARGUMENT);

    haldx_destroy(ctx);

    HALDX_CHECK(haldx_diag_event_count() == 0);
    HALDX_CHECK(haldx_diag_snapshot(NULL, 0) == 0);
    HALDX_CHECK(haldx_diag_set_guest(NULL) == HALDX_ERR_INVALID_ARGUMENT);
    HALDX_CHECK(haldx_diag_set_guest_func(NULL) == HALDX_ERR_UNSUPPORTED);
    return 0;
}
