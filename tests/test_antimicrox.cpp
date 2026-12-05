// SPDX-License-Identifier: MIT
// AntiMicroX profile keypad codes must resolve to DIK numpad codes.
// Regression for customQtKeyPrefix (0x10000000 | Qt key)
// and customKeyPrefix (0x20000000 | X11 keysym) bindings were dropped
// silently because qtKeyToDik only matched plain Qt codes.
#include "haldx/port/antimicrox.h"
#include "test_util.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace {

const char* kProfileXml =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<root>\n"
    "  <button index=\"1\">\n"
    "    <actionname>Atras</actionname>\n"
    "    <slots>\n"
    "      <slot>\n"
    "        <code>0x11000015</code>\n"
    "        <mode>keyboard</mode>\n"
    "      </slot>\n"
    "    </slots>\n"
    "  </button>\n"
    "  <button index=\"3\">\n"
    "    <slots>\n"
    "      <slot>\n"
    "        <code>0x4d</code>\n"
    "        <mode>keyboard</mode>\n"
    "      </slot>\n"
    "    </slots>\n"
    "  </button>\n"
    "  <dpadbutton index=\"2\">\n"
    "    <slots>\n"
    "      <slot>\n"
    "        <code>0x11000014</code>\n"
    "        <mode>keyboard</mode>\n"
    "      </slot>\n"
    "    </slots>\n"
    "  </dpadbutton>\n"
    "  <button index=\"not-a-number\">\n"
    "    <slots><slot><code>0x4d</code><mode>keyboard</mode></slot></slots>\n"
    "  </button>\n"
    "  <dpadbutton index=\"999999999999999999999\">\n"
    "    <slots><slot><code>0x11000015</code><mode>keyboard</mode></slot></slots>\n"
    "  </dpadbutton>\n"
    "  <button index=\"4\">\n"
    "    <slots><slot><code>0x4dzzz</code><mode>keyboard</mode></slot></slots>\n"
    "  </button>\n"
    "</root>\n";

} // namespace

int main() {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "haldx-test-antimicrox.amgp";
    {
        std::ofstream file(path, std::ios::trunc);
        HALDX_CHECK(static_cast<bool>(file));
        file << kProfileXml;
    }

    // customQtKeyPrefix keypad variants map to DIK numpad codes.
    HALDX_CHECK(haldx::port::qtKeyToDik(0x11000013) == 0x48); // KP_Up    (KP8)
    HALDX_CHECK(haldx::port::qtKeyToDik(0x11000012) == 0x4B); // KP_Left  (KP4)
    HALDX_CHECK(haldx::port::qtKeyToDik(0x11000014) == 0x4D); // KP_Right (KP6)
    HALDX_CHECK(haldx::port::qtKeyToDik(0x11000015) == 0x50); // KP_Down  (KP2)
    HALDX_CHECK(haldx::port::qtKeyToDik(0x2FF8D) == 0x9C);    // KP_Enter
    HALDX_CHECK(haldx::port::qtKeyToDik(0x2FFB2) == 0x50);    // KP_2

    // Plain Qt mappings are unchanged.
    HALDX_CHECK(haldx::port::qtKeyToDik(0x01000000) == 0x01); // Escape
    HALDX_CHECK(haldx::port::qtKeyToDik(0x4d) == 0x32);       // M
    HALDX_CHECK(haldx::port::qtKeyToDik(0x01000013) == 0xC8); // Up
    HALDX_CHECK(haldx::port::qtKeyToDik(0x20) == 0x39);       // Space

    // Unsupported codes still return 0 (native pad bit fallback).
    HALDX_CHECK(haldx::port::qtKeyToDik(0x11000099) == 0);
    HALDX_CHECK(haldx::port::qtKeyToDik(0x2FFFE) == 0);

    // The real profile shape parses and resolves through qtKeyToDik.
    const haldx::port::AntimicroxProfile profile =
        haldx::port::loadAntimicroxProfile(path.string());
    HALDX_CHECK(profile.valid);
    HALDX_CHECK(profile.buttons.size() == 2);
    HALDX_CHECK(profile.dpad.size() == 1);
    HALDX_CHECK(profile.buttons.find(1) != profile.buttons.end());
    HALDX_CHECK(profile.buttons.at(1) == 0x11000015);
    HALDX_CHECK(haldx::port::qtKeyToDik(profile.buttons.at(1)) == 0x50);
    HALDX_CHECK(profile.buttons.find(3) != profile.buttons.end());
    HALDX_CHECK(profile.buttons.at(3) == 0x4d);
    HALDX_CHECK(haldx::port::qtKeyToDik(profile.buttons.at(3)) == 0x32);
    HALDX_CHECK(profile.buttons.find(4) == profile.buttons.end());
    HALDX_CHECK(profile.dpad.find(2) != profile.dpad.end());
    HALDX_CHECK(profile.dpad.at(2) == 0x11000014);
    HALDX_CHECK(haldx::port::qtKeyToDik(profile.dpad.at(2)) == 0x4D);

    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    return 0;
}
