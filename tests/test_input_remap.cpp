// SPDX-License-Identifier: MIT
// The SDL3 remap parser is the seam between physical keys/pads and guest DIK
// codes. Cover valid entries, both pad maps and the invalid-entry fallbacks.
#include "haldx/port/input_remap.h"
#include "test_util.h"

#include <SDL3/SDL.h>

namespace {

bool hasScancode(const haldx::port::InputRemap& remap, const char* name) {
    const SDL_Scancode scancode = SDL_GetScancodeFromName(name);
    return scancode != SDL_SCANCODE_UNKNOWN &&
           remap.keys.find(static_cast<int>(scancode)) != remap.keys.end();
}

} // namespace

int main() {
    HALDX_CHECK(SDL_Init(0));

    const haldx::port::InputRemap remap =
        haldx::port::parseInputRemap("e:1c, space:39", "q:A,e:B", "a:0,b:1,dpup:4", false);

    HALDX_CHECK(remap.keys.size() == 2);
    HALDX_CHECK(remap.keys.at(static_cast<int>(SDL_GetScancodeFromName("e"))) == 0x1C);
    HALDX_CHECK(remap.keys.at(static_cast<int>(SDL_GetScancodeFromName("space"))) == 0x39);
    HALDX_CHECK(remap.pad.size() == 2);
    HALDX_CHECK(remap.pad.at(static_cast<int>(SDL_GetScancodeFromName("q"))) == 0);
    HALDX_CHECK(remap.pad.at(static_cast<int>(SDL_GetScancodeFromName("e"))) == 1);
    HALDX_CHECK(remap.padButtons.size() == 3);
    HALDX_CHECK(remap.padButtons.at(SDL_GAMEPAD_BUTTON_SOUTH) == 0);
    HALDX_CHECK(remap.padButtons.at(SDL_GAMEPAD_BUTTON_EAST) == 1);
    HALDX_CHECK(remap.padButtons.at(SDL_GAMEPAD_BUTTON_DPAD_UP) == 4);
    HALDX_CHECK(!remap.log);

    // Unknown names, invalid DIK values and out-of-range pad bits are dropped.
    const haldx::port::InputRemap invalid = haldx::port::parseInputRemap(
        "not-a-key:1c,e:zz", "not-a-key:A,q:Z", "not-a-button:0,a:99", false);
    HALDX_CHECK(invalid.keys.empty());
    HALDX_CHECK(invalid.pad.empty());
    HALDX_CHECK(invalid.padButtons.empty());

    // Empty input is valid and keeps the logging flag.
    const haldx::port::InputRemap empty =
        haldx::port::parseInputRemap(nullptr, nullptr, nullptr, true);
    HALDX_CHECK(empty.keys.empty());
    HALDX_CHECK(empty.pad.empty());
    HALDX_CHECK(empty.padButtons.empty());
    HALDX_CHECK(empty.log);

    HALDX_CHECK(hasScancode(remap, "e"));
    SDL_Quit();
    return 0;
}
