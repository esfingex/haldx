// SPDX-License-Identifier: MIT
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <haldx/player/d3d9_bridge.h>
#include <haldx/player/sdl3_host.h>
#include <haldx/port/dik.h>
#include <string>
#include <utility>
#include <vector>

namespace haldx::player {
namespace {

bool antimicroxRunning() {
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator("/proc", error)) {
        const std::string name = entry.path().filename().string();
        if (name.empty() || std::isdigit(static_cast<unsigned char>(name[0])) == 0) {
            continue;
        }
        std::ifstream comm(entry.path() / "comm");
        std::string line;
        if (std::getline(comm, line)) {
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
                line.pop_back();
            }
            if (line == "antimicrox") {
                return true;
            }
        }
    }
    return false;
}

std::string workPath(const char* name) {
    std::error_code error;
    const std::string directory = std::filesystem::is_directory("work", error) ? "work/" : "";
    return directory + name;
}

void appendLine(const std::string& path, const std::string& line) {
    std::ofstream file(path, std::ios::app);
    if (file) {
        file << line << "\n";
        file.flush();
    }
}

std::string shellQuote(const std::string& value) {
    std::string out = "'";
    for (char c : value) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out += c;
        }
    }
    out += '\'';
    return out;
}

void setPadBit(uint32_t& buttons, unsigned bit, bool down) {
    if (down) {
        buttons |= 1u << bit;
    } else {
        buttons &= ~(1u << bit);
    }
}

} // namespace

Sdl3Host::~Sdl3Host() {
    shutdown();
}

bool Sdl3Host::init(const Sdl3HostConfig& config, const Sdl3HostCallbacks& callbacks,
                    std::string& error) {
    if (window_ != nullptr) {
        error = "SDL3 host already initialized";
        return false;
    }
    callbacks_ = callbacks;
    window_title_ = config.window_title != nullptr ? config.window_title : "haldx";
    remap_ = config.remap;
    profile_path_ = config.antimicrox_profile_path;
    gamepad_enabled_ = config.gamepad_enabled;
    antimicrox_live_ = config.antimicrox_live;
    pad_debug_ = config.pad_debug;
    screenshots_enabled_ = config.screenshots_enabled;
    auto_screenshot_ms_ = config.auto_screenshot_ms;

    // The shipped DXVK Native build contains the SDL3 WSI.
    setenv("DXVK_WSI_DRIVER", "SDL3", 1);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        error = std::string("SDL_Init failed: ") + SDL_GetError();
        return false;
    }
    if (antimicrox_live_) {
        std::fprintf(stderr, "haldx: live AntiMicroX mode (profile reader off)\n");
    } else if (antimicroxRunning()) {
        std::fprintf(stderr, "haldx: WARNING AntiMicroX is running; close it or set "
                             "antimicrox_live=1 to avoid double input\n");
    }
    if (gamepad_enabled_ && !SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "haldx: gamepad subsystem unavailable: %s\n", SDL_GetError());
        gamepad_enabled_ = false;
    } else if (!gamepad_enabled_) {
        std::fprintf(stderr, "haldx: SDL gamepad bridge disabled%s\n",
                     antimicrox_live_ ? " (live AntiMicroX)" : "");
    }

    window_ = SDL_CreateWindow(window_title_.c_str(), config.width, config.height,
                               SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (window_ == nullptr) {
        error = std::string("SDL_CreateWindow failed: ") + SDL_GetError();
        shutdown();
        return false;
    }
    window_width_ = config.width;
    window_height_ = config.height;
    SDL_RaiseWindow(window_);
    SDL_StartTextInput(window_);
    native_window_.handle = window_;
    setD3D9HostWindow(&native_window_);
    setD3D9RenderSize(static_cast<unsigned>(config.width), static_cast<unsigned>(config.height));
    int pixel_w = config.width;
    int pixel_h = config.height;
    SDL_GetWindowSizeInPixels(window_, &pixel_w, &pixel_h);
    setD3D9WindowSize(static_cast<unsigned>(pixel_w), static_cast<unsigned>(pixel_h));
    if (callbacks_.on_display_size != nullptr) {
        callbacks_.on_display_size(callbacks_.user, static_cast<unsigned>(window_width_),
                                   static_cast<unsigned>(window_height_));
    }

    if (!antimicrox_live_ && !profile_path_.empty()) {
        reloadProfile();
    }
    const auto now = std::chrono::steady_clock::now();
    profile_checked_ = now;
    gamepad_checked_ = now;
    if (gamepad_enabled_) {
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        if (ids != nullptr) {
            if (count > 0) {
                openPad(ids[0]);
            }
            SDL_free(ids);
        }
    }
    return true;
}

void Sdl3Host::shutdown() {
    if (gamepad_ != nullptr) {
        SDL_CloseGamepad(gamepad_);
        gamepad_ = nullptr;
    }
    if (window_ != nullptr) {
        setD3D9HostWindow(nullptr);
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    if (SDL_WasInit(SDL_INIT_VIDEO) != 0) {
        SDL_Quit();
    }
    surface_acknowledged_ = false;
    scripted_keys_.clear();
}

void Sdl3Host::openPad(SDL_JoystickID id) {
    if (gamepad_ != nullptr) {
        return;
    }
    gamepad_ = SDL_OpenGamepad(id);
    if (gamepad_ != nullptr) {
        std::fprintf(stderr, "haldx: gamepad %s\n", SDL_GetGamepadName(gamepad_));
        if (callbacks_.on_pad_connected != nullptr) {
            callbacks_.on_pad_connected(callbacks_.user, true);
        }
    }
}

void Sdl3Host::closePad() {
    if (gamepad_ == nullptr) {
        return;
    }
    SDL_CloseGamepad(gamepad_);
    gamepad_ = nullptr;
    if (callbacks_.on_pad_connected != nullptr) {
        callbacks_.on_pad_connected(callbacks_.user, false);
    }
}

void Sdl3Host::reloadProfile() {
    if (profile_path_.empty()) {
        return;
    }
    std::error_code error;
    const auto stamp = std::filesystem::last_write_time(profile_path_, error);
    if (error) {
        return;
    }
    profile_time_ = stamp;
    auto next = haldx::port::loadAntimicroxProfile(profile_path_);
    if (next.valid) {
        profile_ = std::move(next);
        std::fprintf(stderr, "haldx: AntiMicroX profile %s (%zu buttons, %zu dpad)\n",
                     profile_path_.c_str(), profile_.buttons.size(), profile_.dpad.size());
    } else {
        std::fprintf(stderr, "haldx: ignoring invalid/partial profile %s\n", profile_path_.c_str());
    }
}

void Sdl3Host::publishPad() {
    if (callbacks_.on_pad_state != nullptr) {
        callbacks_.on_pad_state(callbacks_.user, pad_axes_, pad_buttons_, pad_hat_x_, pad_hat_y_);
    }
}

void Sdl3Host::logFocus(const char* what) {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
    appendLine(workPath("input.log"), std::to_string(now) + " " + what);
}

void Sdl3Host::logKeyEvent(const char* name, int dik, bool down) {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
    char hex[16];
    std::snprintf(hex, sizeof(hex), "%x", dik);
    appendLine(workPath("input.log"),
               std::to_string(now) + " " + (down ? "down " : "up   ") + name + " DIK " + hex);
}

void Sdl3Host::logPadState(const char* what, int index, int value, bool down) {
    appendLine(workPath("pad.log"), std::string(what) + " index=" + std::to_string(index) +
                                        " value=" + std::to_string(value) +
                                        (down ? " down" : " up"));
}

void Sdl3Host::handleKeyEvent(const SDL_KeyboardEvent& event, bool down) {
    if (screenshots_enabled_ && !event.repeat && down &&
        (event.scancode == SDL_SCANCODE_F11 || event.scancode == SDL_SCANCODE_F12 ||
         event.scancode == SDL_SCANCODE_PRINTSCREEN)) {
        captureScreenshot();
    }
    if (event.repeat) {
        return;
    }
    int dik = haldx::port::dikFromScancode(event.scancode);
    if (auto mapped = remap_.keys.find(event.scancode); mapped != remap_.keys.end()) {
        dik = mapped->second;
    }
    if (remap_.log) {
        const char* name = SDL_GetScancodeName(event.scancode);
        if (name == nullptr) {
            name = "?";
        }
        std::fprintf(stderr, "haldx: key %s -> DIK %02x (%s)\n", name, dik, down ? "down" : "up");
        logKeyEvent(name, dik, down);
    }
    if (dik != 0 && callbacks_.on_guest_key != nullptr) {
        callbacks_.on_guest_key(callbacks_.user, static_cast<unsigned>(dik), down);
    }
    if (auto mapped = remap_.pad.find(event.scancode); mapped != remap_.pad.end()) {
        if (callbacks_.on_pad_button != nullptr) {
            callbacks_.on_pad_button(callbacks_.user, static_cast<unsigned>(mapped->second), down);
        }
    }
}

void Sdl3Host::handleGamepadAxis(const SDL_GamepadAxisEvent& event) {
    if (!gamepad_enabled_) {
        return;
    }
    float value = static_cast<float>(event.value) / 32767.0f;
    if (std::fabs(value) < 0.10f) {
        value = 0.0f;
    }
    switch (event.axis) {
    case SDL_GAMEPAD_AXIS_LEFTX:
        pad_axes_[0] = value;
        break;
    case SDL_GAMEPAD_AXIS_LEFTY:
        pad_axes_[1] = value;
        break;
    case SDL_GAMEPAD_AXIS_RIGHTX:
        pad_axes_[3] = value;
        break;
    case SDL_GAMEPAD_AXIS_RIGHTY:
        pad_axes_[4] = value;
        break;
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
        pad_axes_[2] = -value;
        setPadBit(pad_buttons_, 10, value > 0.5f);
        break;
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
        pad_axes_[2] = value;
        setPadBit(pad_buttons_, 11, value > 0.5f);
        break;
    default:
        break;
    }
    if (pad_debug_) {
        logPadState("axis", event.axis, event.value, true);
    }
    publishPad();
}

void Sdl3Host::handleGamepadButton(const SDL_GamepadButtonEvent& event) {
    if (!gamepad_enabled_) {
        return;
    }
    const bool down = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    int anti_button = 0;
    switch (event.button) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
        anti_button = 1;
        break;
    case SDL_GAMEPAD_BUTTON_EAST:
        anti_button = 2;
        break;
    case SDL_GAMEPAD_BUTTON_WEST:
        anti_button = 3;
        break;
    case SDL_GAMEPAD_BUTTON_NORTH:
        anti_button = 4;
        break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        anti_button = 5;
        break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        anti_button = 6;
        break;
    case SDL_GAMEPAD_BUTTON_BACK:
        anti_button = 7;
        break;
    case SDL_GAMEPAD_BUTTON_START:
        anti_button = 8;
        break;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK:
        anti_button = 9;
        break;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
        anti_button = 10;
        break;
    default:
        break;
    }
    int dpad_index = 0;
    switch (event.button) {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        dpad_index = 1;
        break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        dpad_index = 2;
        break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        dpad_index = 3;
        break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        dpad_index = 4;
        break;
    default:
        break;
    }
    bool mapped = false;
    if (anti_button != 0) {
        auto entry = profile_.buttons.find(anti_button);
        if (entry != profile_.buttons.end()) {
            const int dik = haldx::port::qtKeyToDik(entry->second);
            if (dik != 0 && callbacks_.on_guest_key != nullptr) {
                callbacks_.on_guest_key(callbacks_.user, static_cast<unsigned>(dik), down);
                mapped = true;
            }
        }
    } else if (dpad_index != 0) {
        auto entry = profile_.dpad.find(dpad_index);
        if (entry != profile_.dpad.end()) {
            const int dik = haldx::port::qtKeyToDik(entry->second);
            if (dik != 0 && callbacks_.on_guest_key != nullptr) {
                callbacks_.on_guest_key(callbacks_.user, static_cast<unsigned>(dik), down);
                mapped = true;
            }
        }
    }
    if (!mapped) {
        int bit = -1;
        switch (event.button) {
        case SDL_GAMEPAD_BUTTON_SOUTH:
            bit = 0;
            break;
        case SDL_GAMEPAD_BUTTON_EAST:
            bit = 1;
            break;
        case SDL_GAMEPAD_BUTTON_WEST:
            bit = 2;
            break;
        case SDL_GAMEPAD_BUTTON_NORTH:
            bit = 3;
            break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
            bit = 4;
            break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
            bit = 5;
            break;
        case SDL_GAMEPAD_BUTTON_BACK:
            bit = 6;
            break;
        case SDL_GAMEPAD_BUTTON_START:
            bit = 7;
            break;
        case SDL_GAMEPAD_BUTTON_LEFT_STICK:
            bit = 8;
            break;
        case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
            bit = 9;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            bit = 12;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            bit = 13;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            bit = 14;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            bit = 15;
            break;
        default:
            break;
        }
        if (auto override_bit = remap_.padButtons.find(event.button);
            override_bit != remap_.padButtons.end()) {
            bit = override_bit->second;
        }
        if (bit >= 0) {
            setPadBit(pad_buttons_, static_cast<unsigned>(bit), down);
        }
        switch (event.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            pad_hat_y_ = down ? -1 : 0;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            pad_hat_y_ = down ? 1 : 0;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            pad_hat_x_ = down ? -1 : 0;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            pad_hat_x_ = down ? 1 : 0;
            break;
        default:
            break;
        }
    }
    if (pad_debug_ && mapped) {
        logPadState("profile", event.button, anti_button, down);
    }
    if (pad_debug_) {
        logPadState("button", event.button, mapped ? -1 : anti_button, down);
    }
    publishPad();
}

void Sdl3Host::handleResize(int width, int height) {
    window_width_ = width;
    window_height_ = height;
    if (callbacks_.on_display_size != nullptr) {
        callbacks_.on_display_size(callbacks_.user, static_cast<unsigned>(width),
                                   static_cast<unsigned>(height));
    }
    setD3D9RenderSize(static_cast<unsigned>(width), static_cast<unsigned>(height));
    int pixel_w = 0;
    int pixel_h = 0;
    if (SDL_GetWindowSizeInPixels(window_, &pixel_w, &pixel_h)) {
        setD3D9WindowSize(static_cast<unsigned>(pixel_w), static_cast<unsigned>(pixel_h));
    }
}

void Sdl3Host::poll(long long elapsed_ms) {
    if (window_ == nullptr) {
        return;
    }
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_EVENT_QUIT:
            if (callbacks_.on_quit != nullptr) {
                callbacks_.on_quit(callbacks_.user);
            }
            break;
        case SDL_EVENT_KEY_DOWN:
            handleKeyEvent(event.key, true);
            break;
        case SDL_EVENT_KEY_UP:
            handleKeyEvent(event.key, false);
            break;
        case SDL_EVENT_TEXT_INPUT: {
            std::vector<uint32_t> characters;
            const auto* p = reinterpret_cast<const unsigned char*>(event.text.text);
            while (p != nullptr && *p != 0) {
                uint32_t code = *p++;
                if (code >= 0xC0) {
                    const int extra = (code >= 0xF0) ? 3 : (code >= 0xE0) ? 2 : 1;
                    code &= (extra == 3) ? 0x07 : (extra == 2) ? 0x0F : 0x1F;
                    for (int i = 0; i < extra && *p != 0; ++i) {
                        code = (code << 6) | (*p++ & 0x3F);
                    }
                }
                characters.push_back(code);
            }
            if (!characters.empty() && callbacks_.on_text != nullptr) {
                callbacks_.on_text(callbacks_.user, characters);
            }
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            if (window_width_ > 0 && window_height_ > 0 && callbacks_.on_pointer != nullptr) {
                callbacks_.on_pointer(callbacks_.user,
                                      event.motion.x / static_cast<float>(window_width_),
                                      event.motion.y / static_cast<float>(window_height_), 1);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            const float x =
                window_width_ > 0 ? event.button.x / static_cast<float>(window_width_) : 0.0f;
            const float y =
                window_height_ > 0 ? event.button.y / static_cast<float>(window_height_) : 0.0f;
            if (event.button.button == SDL_BUTTON_LEFT && callbacks_.on_pointer != nullptr) {
                callbacks_.on_pointer(callbacks_.user, x, y, down ? 0 : 2);
            } else if (event.button.button == SDL_BUTTON_MIDDLE &&
                       callbacks_.on_pointer_middle != nullptr) {
                callbacks_.on_pointer_middle(callbacks_.user, x, y, down ? 0 : 2, 0, 0);
            }
            break;
        }
        case SDL_EVENT_GAMEPAD_ADDED:
            if (gamepad_enabled_) {
                openPad(event.gdevice.which);
            }
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (gamepad_enabled_) {
                closePad();
            }
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            handleGamepadAxis(event.gaxis);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            handleGamepadButton(event.gbutton);
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            logFocus("focus lost");
            if (callbacks_.on_focus_lost != nullptr) {
                callbacks_.on_focus_lost(callbacks_.user);
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            logFocus("focus gained");
            if (callbacks_.on_focus_gained != nullptr) {
                callbacks_.on_focus_gained(callbacks_.user);
            }
            break;
        case SDL_EVENT_WINDOW_RESIZED:
            handleResize(event.window.data1, event.window.data2);
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
            int pixel_w = event.window.data1;
            int pixel_h = event.window.data2;
            if (pixel_w <= 0 || pixel_h <= 0) {
                SDL_GetWindowSizeInPixels(window_, &pixel_w, &pixel_h);
            }
            setD3D9WindowSize(static_cast<unsigned>(pixel_w), static_cast<unsigned>(pixel_h));
            break;
        }
        default:
            break;
        }
    }

    const auto now = std::chrono::steady_clock::now();
    if (now - gamepad_checked_ >= std::chrono::milliseconds(1500)) {
        gamepad_checked_ = now;
        if (gamepad_enabled_ && gamepad_ == nullptr) {
            int count = 0;
            SDL_JoystickID* ids = SDL_GetGamepads(&count);
            if (ids != nullptr) {
                if (count > 0) {
                    openPad(ids[0]);
                }
                SDL_free(ids);
            }
        }
    }
    if (!antimicrox_live_ && !profile_path_.empty() &&
        now - profile_checked_ >= std::chrono::milliseconds(1000)) {
        profile_checked_ = now;
        std::error_code error;
        const auto stamp = std::filesystem::last_write_time(profile_path_, error);
        if (!error && stamp != profile_time_) {
            reloadProfile();
        }
    }
    if (!surface_acknowledged_ && d3d9RequestsSurface()) {
        acknowledgeD3D9Surface(true);
        surface_acknowledged_ = true;
    }
    for (auto& key : scripted_keys_) {
        if (!key.sent && elapsed_ms >= key.at_ms) {
            if (screenshots_enabled_ && key.scan == 0x58) {
                captureScreenshot();
            }
            if (callbacks_.on_guest_key != nullptr) {
                callbacks_.on_guest_key(callbacks_.user, key.scan, true);
            }
            key.release_ms = elapsed_ms + key.hold_ms;
            key.sent = true;
            std::fprintf(stderr, "haldx: scripted key down scan=%02x at=%lldms hold=%lldms\n",
                         key.scan, key.at_ms, key.hold_ms);
        } else if (key.sent && key.release_ms >= 0 && elapsed_ms >= key.release_ms) {
            if (callbacks_.on_guest_key != nullptr) {
                callbacks_.on_guest_key(callbacks_.user, key.scan, false);
            }
            key.release_ms = -1;
            std::fprintf(stderr, "haldx: scripted key up scan=%02x\n", key.scan);
        }
    }
    if (auto_screenshot_ms_ > 0 && elapsed_ms - last_shot_ms_ >= auto_screenshot_ms_) {
        captureScreenshot();
        last_shot_ms_ = elapsed_ms;
    }
}

void Sdl3Host::scheduleKey(long long at_ms, unsigned scan, long long hold_ms) {
    scripted_keys_.push_back({.at_ms = at_ms, .scan = scan, .hold_ms = hold_ms});
}

void Sdl3Host::captureScreenshot() {
    if (window_ == nullptr) {
        return;
    }
    const char* display = std::getenv("DISPLAY");
    if (display == nullptr || display[0] == '\0') {
        display = ":0";
    }
    const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
    const std::string path = workPath(("screenshot-" + std::to_string(stamp) + ".png").c_str());
    const std::string title = shellQuote(window_title_);
    const std::string display_arg = shellQuote(display);
    const std::string path_arg = shellQuote(path);
    const std::string command = "wid=$(xdotool search --name " + title +
                                " 2>/dev/null | tail -1); if [ -n \"$wid\" ]; then timeout 3 "
                                "import -display " +
                                display_arg + " -window \"$wid\" " + path_arg +
                                " >/dev/null 2>&1; fi";
    std::fprintf(stderr, "haldx: screenshot %s\n", path.c_str());
    // NOLINTNEXTLINE(bugprone-command-processor)
    if (std::system(command.c_str()) != 0) {
        std::fprintf(stderr, "haldx: screenshot command failed: %s\n", command.c_str());
    }
}

} // namespace haldx::player
