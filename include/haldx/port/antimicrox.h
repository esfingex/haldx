// SPDX-License-Identifier: MIT
#ifndef HALDX_PORT_ANTIMICROX_H
#define HALDX_PORT_ANTIMICROX_H
// Minimal AntiMicroX (.amgp) profile reader.
//
// AntiMicroX is used only as the graphical editor: the player reads the same
// XML at runtime and injects the mapped guest keys itself, so AntiMicroX does
// not need to stay running.
//
// Supported today: <button> and <dpadbutton> entries whose first slot uses
// <mode>keyboard</mode>. Sticks/triggers/mouse/scripts are ignored.

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>

namespace haldx::port {

struct AntimicroxProfile {
    // AntiMicroX button index (1=A, 2=B, 3=X, 4=Y, 5=LB, 6=RB, 7=Back,
    // 8=Start, 9=LS, 10=RS) -> Qt key code.
    std::map<int, int> buttons;
    // D-pad index (1=up, 2=right, 3=down, 4=left) -> Qt key code.
    std::map<int, int> dpad;
    bool valid = false;
};

inline int qtKeyToDik(int code) {
    // AntiMicroX stores keypad/extended variants with its own prefixes
    // (src/qtkeymapperbase.h): customQtKeyPrefix = Qt key | 0x10000000 and
    // customKeyPrefix = X11 keysym | 0x20000000. Without these, bindings
    // like keypad arrows are dropped and the pad falls back to its native
    // button instead of injecting the key.
    switch (code) {
    case 0x11000020:
        return 0x36; // Shift_R
    case 0x11000021:
        return 0x9D; // Control_R
    case 0x11000022:
        return 0xDC; // Meta_R (right Windows key)
    case 0x11000023:
        return 0xB8; // Alt_R
    case 0x1100000B:
        return 0x4C; // KP_Begin (KP5)
    case 0x1100002E:
        return 0x53; // KP_Decimal (KP.)
    case 0x11000006:
        return 0x52; // KP_Insert (KP0)
    case 0x1100002A:
        return 0x37; // KP_Multiply
    case 0x1100002B:
        return 0x4E; // KP_Add
    case 0x1100002D:
        return 0x4A; // KP_Subtract
    case 0x1100002F:
        return 0xB5; // KP_Divide
    case 0x11000010:
        return 0x47; // KP_Home (KP7)
    case 0x11000011:
        return 0x4F; // KP_End (KP1)
    case 0x11000012:
        return 0x4B; // KP_Left (KP4)
    case 0x11000013:
        return 0x48; // KP_Up (KP8)
    case 0x11000014:
        return 0x4D; // KP_Right (KP6)
    case 0x11000015:
        return 0x50; // KP_Down (KP2)
    case 0x11000016:
        return 0x49; // KP_Prior (KP9)
    case 0x11000017:
        return 0x51; // KP_Next (KP3)
    case 0x2FF8D:
        return 0x9C; // KP_Enter (X11 keysym + customKeyPrefix)
    case 0x2FF9F:
        return 0x53; // KP_Delete (X11 keysym + customKeyPrefix)
    case 0x2FFB0:
        return 0x52; // KP_0
    case 0x2FFB1:
        return 0x4F; // KP_1
    case 0x2FFB2:
        return 0x50; // KP_2
    case 0x2FFB3:
        return 0x51; // KP_3
    case 0x2FFB4:
        return 0x4B; // KP_4
    case 0x2FFB5:
        return 0x4C; // KP_5
    case 0x2FFB6:
        return 0x4D; // KP_6
    case 0x2FFB7:
        return 0x47; // KP_7
    case 0x2FFB8:
        return 0x48; // KP_8
    case 0x2FFB9:
        return 0x49; // KP_9
    default:
        break;
    }
    switch (code) {
    case 0x01000000:
        return 0x01; // Escape
    case 0x01000001:
        return 0x0F; // Tab
    case 0x01000003:
        return 0x0E; // Backspace
    case 0x01000004:
    case 0x01000005:
        return 0x1C; // Return / Enter
    case 0x01000006:
        return 0xD2; // Insert
    case 0x01000007:
        return 0xD3; // Delete
    case 0x01000010:
        return 0xC7; // Home
    case 0x01000011:
        return 0xCF; // End
    case 0x01000012:
        return 0xCB; // Left
    case 0x01000013:
        return 0xC8; // Up
    case 0x01000014:
        return 0xCD; // Right
    case 0x01000015:
        return 0xD0; // Down
    case 0x01000016:
        return 0xC9; // PageUp
    case 0x01000017:
        return 0xD1; // PageDown
    case 0x01000020:
        return 0x2A; // Shift
    case 0x01000021:
        return 0x1D; // Control
    case 0x01000023:
        return 0x38; // Alt
    default:
        break;
    }
    if (code >= 0x01000030 && code <= 0x0100003B) {
        static const int fkeys[12] = {0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40,
                                      0x41, 0x42, 0x43, 0x44, 0x57, 0x58};
        return fkeys[code - 0x01000030];
    }
    if (code == 0x20)
        return 0x39; // Space
    if (code >= 0x30 && code <= 0x39) {
        return code == 0x30 ? 0x0B : (code - 0x31) + 0x02;
    }
    if (code >= 0x41 && code <= 0x5A) {
        static const int letters[26] = {0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17,
                                        0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13,
                                        0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C};
        return letters[code - 0x41];
    }
    return 0;
}

namespace detail {

inline int firstKeyboardCode(const std::string& block) {
    size_t position = 0;
    while (true) {
        const size_t mode = block.find("<mode>keyboard</mode>", position);
        if (mode == std::string::npos)
            return 0;
        const size_t code = block.rfind("<code>", mode);
        if (code == std::string::npos)
            return 0;
        const size_t end = block.find("</code>", code);
        if (end == std::string::npos)
            return 0;
        const std::string text = block.substr(code + 6, end - (code + 6));
        char* parseEnd = nullptr;
        errno = 0;
        const unsigned long value = std::strtoul(text.c_str(), &parseEnd, 0);
        if (parseEnd != text.c_str() && *parseEnd == '\0' && errno != ERANGE &&
            value <= static_cast<unsigned long>(INT_MAX))
            return static_cast<int>(value);
        position = mode + 20;
    }
}

inline void parseBlocks(const std::string& xml, const char* tag, std::map<int, int>& out) {
    const std::string open = std::string("<") + tag + " index=\"";
    size_t position = 0;
    while ((position = xml.find(open, position)) != std::string::npos) {
        const size_t indexStart = position + open.size();
        const size_t indexEnd = xml.find('"', indexStart);
        if (indexEnd == std::string::npos)
            break;
        const std::string close = std::string("</") + tag + ">";
        const size_t blockEnd = xml.find(close, indexEnd);
        if (blockEnd == std::string::npos)
            break;
        const std::string indexText = xml.substr(indexStart, indexEnd - indexStart);
        char* parseEnd = nullptr;
        errno = 0;
        const long parsedIndex = std::strtol(indexText.c_str(), &parseEnd, 10);
        const bool validIndex = parseEnd != indexText.c_str() && *parseEnd == '\0' &&
                                errno != ERANGE && parsedIndex > 0 && parsedIndex <= INT_MAX;
        if (validIndex) {
            const std::string block = xml.substr(indexEnd, blockEnd - indexEnd);
            const int code = firstKeyboardCode(block);
            if (code != 0)
                out[static_cast<int>(parsedIndex)] = code;
        }
        position = blockEnd + close.size();
    }
}

} // namespace detail

inline AntimicroxProfile loadAntimicroxProfile(const std::string& path) {
    AntimicroxProfile profile;
    std::ifstream file(path);
    if (!file)
        return profile;
    const std::string xml((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    detail::parseBlocks(xml, "button", profile.buttons);
    detail::parseBlocks(xml, "dpadbutton", profile.dpad);
    profile.valid = !profile.buttons.empty() || !profile.dpad.empty();
    return profile;
}

} // namespace haldx::port
#endif /* HALDX_PORT_ANTIMICROX_H */
