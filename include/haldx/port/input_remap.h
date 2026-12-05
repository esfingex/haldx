// SPDX-License-Identifier: MIT
#ifndef HALDX_PORT_INPUT_REMAP_H
#define HALDX_PORT_INPUT_REMAP_H
// Generic physical-key -> guest-key remapping.
//
// Cartridges keep their game-specific action table; this helper only parses
// the `keymap`/`padmap` syntax and resolves SDL scancode names:
//
//   keymap = e:1c,f:3b        physical key -> guest DIK (hex)
//   padmap = e:A,q:B          physical key -> virtual pad button
//
// It is part of the SDL3 port kit because it needs SDL_GetScancodeFromName.

#include <SDL3/SDL.h>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>

namespace haldx::port {

struct InputRemap {
    std::unordered_map<int, int> keys;       // SDL scancode -> guest DIK
    std::unordered_map<int, int> pad;        // SDL scancode -> pad button bit
    std::unordered_map<int, int> padButtons; // SDL gamepad button -> guest pad bit
    bool log = false;
};

namespace detail {

inline std::string trimCopy(std::string value) {
    size_t first = 0;
    while (first < value.size() && std::isspace(static_cast<unsigned char>(value[first])))
        ++first;
    size_t last = value.size();
    while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1])))
        --last;
    return value.substr(first, last - first);
}

inline int padButtonFromName(const std::string& name) {
    std::string upper = name;
    for (char& c : upper)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (upper == "A")
        return 0;
    if (upper == "B")
        return 1;
    if (upper == "X")
        return 2;
    if (upper == "Y")
        return 3;
    if (upper == "LB")
        return 4;
    if (upper == "RB")
        return 5;
    if (upper == "BACK")
        return 6;
    if (upper == "START")
        return 7;
    if (upper == "LS")
        return 8;
    if (upper == "RS")
        return 9;
    return -1;
}

inline void parseRemapList(const char* text, bool pad, InputRemap& remap) {
    if (text == nullptr)
        return;
    const std::string rest(text);
    size_t position = 0;
    while (position < rest.size()) {
        const size_t comma = rest.find(',', position);
        const std::string entry = rest.substr(
            position, comma == std::string::npos ? std::string::npos : comma - position);
        const size_t colon = entry.find(':');
        if (colon != std::string::npos) {
            const std::string name = trimCopy(entry.substr(0, colon));
            const std::string value = trimCopy(entry.substr(colon + 1));
            const SDL_Scancode scancode = SDL_GetScancodeFromName(name.c_str());
            if (scancode == SDL_SCANCODE_UNKNOWN) {
                std::fprintf(stderr, "haldx: unknown key name '%s' in %s\n", name.c_str(),
                             pad ? "padmap" : "keymap");
            } else if (pad) {
                const int button = padButtonFromName(value);
                if (button >= 0)
                    remap.pad[scancode] = button;
                else
                    std::fprintf(stderr, "haldx: unknown pad button '%s'\n", value.c_str());
            } else {
                char* end = nullptr;
                const unsigned long dik = std::strtoul(value.c_str(), &end, 16);
                if (end != value.c_str() && dik > 0 && dik < 256)
                    remap.keys[scancode] = static_cast<int>(dik);
                else
                    std::fprintf(stderr, "haldx: invalid DIK '%s' (use hex, e.g. 1c)\n",
                                 value.c_str());
            }
        }
        if (comma == std::string::npos)
            break;
        position = comma + 1;
    }
}

} // namespace detail

inline void parsePadButtonMap(const char* text, InputRemap& remap) {
    if (text == nullptr)
        return;
    const std::string rest(text);
    size_t position = 0;
    while (position < rest.size()) {
        const size_t comma = rest.find(',', position);
        const std::string entry = rest.substr(
            position, comma == std::string::npos ? std::string::npos : comma - position);
        const size_t colon = entry.find(':');
        if (colon != std::string::npos) {
            const std::string name = detail::trimCopy(entry.substr(0, colon));
            const std::string value = detail::trimCopy(entry.substr(colon + 1));
            const SDL_GamepadButton button = SDL_GetGamepadButtonFromString(name.c_str());
            char* end = nullptr;
            const unsigned long bit = std::strtoul(value.c_str(), &end, 10);
            if (button == SDL_GAMEPAD_BUTTON_INVALID) {
                std::fprintf(stderr, "haldx: unknown gamepad button '%s'\n", name.c_str());
            } else if (end != value.c_str() && bit < 16) {
                remap.padButtons[button] = static_cast<int>(bit);
            }
        }
        if (comma == std::string::npos)
            break;
        position = comma + 1;
    }
    if (!remap.padButtons.empty())
        std::fprintf(stderr, "haldx: %zu pad button remaps\n", remap.padButtons.size());
}

inline InputRemap parseInputRemap(const char* keymap, const char* padmap, const char* padbuttonmap,
                                  bool log) {
    InputRemap remap;
    detail::parseRemapList(keymap, false, remap);
    detail::parseRemapList(padmap, true, remap);
    parsePadButtonMap(padbuttonmap, remap);
    remap.log = log;
    if (!remap.keys.empty())
        std::fprintf(stderr, "haldx: %zu key remaps\n", remap.keys.size());
    if (!remap.pad.empty())
        std::fprintf(stderr, "haldx: %zu pad remaps\n", remap.pad.size());
    return remap;
}

} // namespace haldx::port
#endif /* HALDX_PORT_INPUT_REMAP_H */
