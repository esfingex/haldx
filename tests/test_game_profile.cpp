// SPDX-License-Identifier: MIT
#include "test_util.h"

#include <cstring>
#include <haldx/runtime/game_profile.h>
#include <string>

int main() {
    auto& profile = haldx::runtime::gameProfile();
    HALDX_CHECK(profile.executable_name_lower == "game.exe");
    HALDX_CHECK(profile.guest_root == "C:\\game");
    HALDX_CHECK(profile.modules.empty());

    profile.guest_root = "C:\\test";
    profile.modules.push_back(
        {.name = "sample.dll", .base = 0x1000u, .preferred_base = 0x2000u, .image_size = 0x300u});
    haldx::runtime::resetGameProfile();
    HALDX_CHECK(profile.guest_root == "C:\\game");
    HALDX_CHECK(profile.modules.empty());
    return 0;
}
