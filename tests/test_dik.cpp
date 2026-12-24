// SPDX-License-Identifier: MIT
// Every keyboard scan the guest binds in its DirectInput action maps must be
// produced by dik_from_scancode (the bound set was extracted from the
// action-map installations).
#include <cstdio>
#include <haldx/port/dik.h>
#include <unordered_map>

namespace {

int failures = 0;

void check_pair(const char* sdl_name, SDL_Scancode scancode, int expected) {
    const int dik = haldx::port::dikFromScancode(scancode);
    if (dik != expected) {
        std::fprintf(stderr, "FAIL %s: got 0x%02x, expected 0x%02x\n", sdl_name, dik, expected);
        ++failures;
    }
}

} // namespace

int main() {
    // The keyboard scans the game binds (60 from the action-map installs).
    // e5/ea are gamepad objects and are not keyboard-bound.
    static const std::unordered_map<SDL_Scancode, int> bound = {
        {SDL_SCANCODE_ESCAPE, 0x01},      {SDL_SCANCODE_5, 0x06},
        {SDL_SCANCODE_6, 0x07},           {SDL_SCANCODE_EQUALS, 0x0D},
        {SDL_SCANCODE_TAB, 0x0F},         {SDL_SCANCODE_Q, 0x10},
        {SDL_SCANCODE_W, 0x11},           {SDL_SCANCODE_R, 0x13},
        {SDL_SCANCODE_T, 0x14},           {SDL_SCANCODE_Y, 0x15},
        {SDL_SCANCODE_U, 0x16},           {SDL_SCANCODE_I, 0x17},
        {SDL_SCANCODE_O, 0x18},           {SDL_SCANCODE_P, 0x19},
        {SDL_SCANCODE_LEFTBRACKET, 0x1A}, {SDL_SCANCODE_RIGHTBRACKET, 0x1B},
        {SDL_SCANCODE_RETURN, 0x1C},      {SDL_SCANCODE_LCTRL, 0x1D},
        {SDL_SCANCODE_A, 0x1E},           {SDL_SCANCODE_S, 0x1F},
        {SDL_SCANCODE_D, 0x20},           {SDL_SCANCODE_G, 0x22},
        {SDL_SCANCODE_H, 0x23},           {SDL_SCANCODE_J, 0x24},
        {SDL_SCANCODE_K, 0x25},           {SDL_SCANCODE_L, 0x26},
        {SDL_SCANCODE_SEMICOLON, 0x27},   {SDL_SCANCODE_APOSTROPHE, 0x28},
        {SDL_SCANCODE_LSHIFT, 0x2A},      {SDL_SCANCODE_Z, 0x2C},
        {SDL_SCANCODE_C, 0x2E},           {SDL_SCANCODE_B, 0x30},
        {SDL_SCANCODE_M, 0x32},           {SDL_SCANCODE_COMMA, 0x33},
        {SDL_SCANCODE_PERIOD, 0x34},      {SDL_SCANCODE_LALT, 0x38},
        {SDL_SCANCODE_SPACE, 0x39},       {SDL_SCANCODE_F1, 0x3B},
        {SDL_SCANCODE_F2, 0x3C},          {SDL_SCANCODE_F3, 0x3D},
        {SDL_SCANCODE_F4, 0x3E},          {SDL_SCANCODE_HOME, 0xC7},
        {SDL_SCANCODE_KP_8, 0x48},        {SDL_SCANCODE_KP_9, 0x49},
        {SDL_SCANCODE_KP_4, 0x4B},        {SDL_SCANCODE_KP_6, 0x4D},
        {SDL_SCANCODE_KP_1, 0x4F},        {SDL_SCANCODE_KP_2, 0x50},
        {SDL_SCANCODE_KP_3, 0x51},        {SDL_SCANCODE_KP_ENTER, 0x9C},
        {SDL_SCANCODE_RALT, 0xB8},        {SDL_SCANCODE_UP, 0xC8},
        {SDL_SCANCODE_LEFT, 0xCB},        {SDL_SCANCODE_RIGHT, 0xCD},
        {SDL_SCANCODE_END, 0xCF},         {SDL_SCANCODE_DOWN, 0xD0},
        {SDL_SCANCODE_INSERT, 0xD2},
    };
    for (const auto& [scancode, expected] : bound) {
        check_pair("bound", scancode, expected);
    }

    // Standard set-1 block beyond the bound set (regression coverage).
    check_pair("3", SDL_SCANCODE_3, 0x04);
    check_pair("4", SDL_SCANCODE_4, 0x05);
    check_pair("7", SDL_SCANCODE_7, 0x08);
    check_pair("8", SDL_SCANCODE_8, 0x09);
    check_pair("9", SDL_SCANCODE_9, 0x0A);
    check_pair("0", SDL_SCANCODE_0, 0x0B);
    check_pair("minus", SDL_SCANCODE_MINUS, 0x0C);
    check_pair("backspace", SDL_SCANCODE_BACKSPACE, 0x0E);
    check_pair("E", SDL_SCANCODE_E, 0x12);
    check_pair("F", SDL_SCANCODE_F, 0x21);
    check_pair("grave", SDL_SCANCODE_GRAVE, 0x29);
    check_pair("backslash", SDL_SCANCODE_BACKSLASH, 0x2B);
    check_pair("X", SDL_SCANCODE_X, 0x2D);
    check_pair("V", SDL_SCANCODE_V, 0x2F);
    check_pair("N", SDL_SCANCODE_N, 0x31);
    check_pair("slash", SDL_SCANCODE_SLASH, 0x35);
    check_pair("rshift", SDL_SCANCODE_RSHIFT, 0x36);
    check_pair("kp_multiply", SDL_SCANCODE_KP_MULTIPLY, 0x37);
    check_pair("capslock", SDL_SCANCODE_CAPSLOCK, 0x3A);
    check_pair("f5", SDL_SCANCODE_F5, 0x3F);
    check_pair("f12", SDL_SCANCODE_F12, 0x58);
    check_pair("numlock", SDL_SCANCODE_NUMLOCKCLEAR, 0x45);
    check_pair("scrolllock", SDL_SCANCODE_SCROLLLOCK, 0x46);
    check_pair("kp_7", SDL_SCANCODE_KP_7, 0x47);
    check_pair("kp_minus", SDL_SCANCODE_KP_MINUS, 0x4A);
    check_pair("kp_5", SDL_SCANCODE_KP_5, 0x4C);
    check_pair("kp_plus", SDL_SCANCODE_KP_PLUS, 0x4E);
    check_pair("kp_0", SDL_SCANCODE_KP_0, 0x52);
    check_pair("kp_period", SDL_SCANCODE_KP_PERIOD, 0x53);
    check_pair("rctrl", SDL_SCANCODE_RCTRL, 0x9D);
    check_pair("kp_divide", SDL_SCANCODE_KP_DIVIDE, 0xB5);
    check_pair("printscreen", SDL_SCANCODE_PRINTSCREEN, 0xB7);
    check_pair("pageup", SDL_SCANCODE_PAGEUP, 0xC9);
    check_pair("pagedown", SDL_SCANCODE_PAGEDOWN, 0xD1);
    check_pair("delete", SDL_SCANCODE_DELETE, 0xD3);
    check_pair("lgui", SDL_SCANCODE_LGUI, 0xDB);
    check_pair("rgui", SDL_SCANCODE_RGUI, 0xDC);
    check_pair("application", SDL_SCANCODE_APPLICATION, 0xDD);

    // Unknown scancodes stay 0 so the host skips them.
    check_pair("unknown", SDL_SCANCODE_UNKNOWN, 0);

    if (failures != 0) {
        std::fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    return 0;
}
