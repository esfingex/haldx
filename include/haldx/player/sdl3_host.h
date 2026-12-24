// SPDX-License-Identifier: MIT
#ifndef HALDX_PLAYER_SDL3_HOST_H
#define HALDX_PLAYER_SDL3_HOST_H

// Generic SDL3 + DXVK Native host window/event kit.
//
// The host owns SDL video/events, the SDL window, the D3D9 host window
// binding, keyboard/gamepad translation (including the haldx port remap and
// AntiMicroX profile reader), screenshots, resize handling and scheduled
// scripted keys. Game-specific input policy and guest calls are injected
// through callbacks by the cartridge.

#include <SDL3/SDL.h>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <haldx/player/anative_window.h>
#include <haldx/port/antimicrox.h>
#include <haldx/port/input_remap.h>
#include <string>
#include <vector>

namespace haldx::player {

struct Sdl3HostConfig {
    const char* window_title = "haldx";
    int width = 1280;
    int height = 720;
    bool gamepad_enabled = true;
    bool antimicrox_live = false;
    bool pad_debug = false;
    bool screenshots_enabled = false;
    long long auto_screenshot_ms = 0;
    std::string antimicrox_profile_path;
    haldx::port::InputRemap remap;
};

struct Sdl3HostCallbacks {
    void* user = nullptr;
    void (*on_display_size)(void* user, unsigned width, unsigned height) = nullptr;
    void (*on_guest_key)(void* user, unsigned dik, bool down) = nullptr;
    void (*on_pad_button)(void* user, unsigned bit, bool down) = nullptr;
    void (*on_pad_state)(void* user, const float axes[6], uint32_t buttons, int hat_x,
                         int hat_y) = nullptr;
    void (*on_pad_connected)(void* user, bool connected) = nullptr;
    void (*on_text)(void* user, const std::vector<uint32_t>& characters) = nullptr;
    void (*on_pointer)(void* user, float x, float y, int phase) = nullptr;
    void (*on_pointer_middle)(void* user, float x, float y, int phase, float dx,
                              float dy) = nullptr;
    void (*on_focus_lost)(void* user) = nullptr;
    void (*on_focus_gained)(void* user) = nullptr;
    void (*on_quit)(void* user) = nullptr;
};

class Sdl3Host {
public:
    Sdl3Host() = default;
    ~Sdl3Host();
    Sdl3Host(const Sdl3Host&) = delete;
    Sdl3Host& operator=(const Sdl3Host&) = delete;

    bool init(const Sdl3HostConfig& config, const Sdl3HostCallbacks& callbacks, std::string& error);
    void shutdown();

    // Polls SDL events, periodic gamepad/profile state, scheduled keys and
    // automatic screenshots. elapsed_ms is milliseconds since the host started.
    void poll(long long elapsed_ms);

    // Schedules a scripted guest key (scan is a guest DIK; hold_ms is the time
    // until release). The callback on_guest_key receives both edges.
    void scheduleKey(long long at_ms, unsigned scan, long long hold_ms);
    void captureScreenshot();

    SDL_Window* window() const {
        return window_;
    }
    int width() const {
        return window_width_;
    }
    int height() const {
        return window_height_;
    }

private:
    struct ScriptedKey {
        long long at_ms = 0;
        unsigned scan = 0;
        long long hold_ms = 120;
        bool sent = false;
        long long release_ms = -1;
    };

    void openPad(SDL_JoystickID id);
    void closePad();
    void reloadProfile();
    void publishPad();
    void logFocus(const char* what);
    void logKeyEvent(const char* name, int dik, bool down);
    void logPadState(const char* what, int index, int value, bool down);
    void handleKeyEvent(const SDL_KeyboardEvent& event, bool down);
    void handleGamepadAxis(const SDL_GamepadAxisEvent& event);
    void handleGamepadButton(const SDL_GamepadButtonEvent& event);
    void handleResize(int width, int height);

    Sdl3HostCallbacks callbacks_{};
    std::string window_title_ = "haldx";
    haldx::port::InputRemap remap_{};
    std::string profile_path_;
    haldx::port::AntimicroxProfile profile_{};
    std::filesystem::file_time_type profile_time_{};
    std::chrono::steady_clock::time_point profile_checked_{};
    std::chrono::steady_clock::time_point gamepad_checked_{};
    SDL_Window* window_ = nullptr;
    ANativeWindow native_window_{nullptr};
    SDL_Gamepad* gamepad_ = nullptr;
    float pad_axes_[6] = {0, 0, 0, 0, 0, 0};
    uint32_t pad_buttons_ = 0;
    int pad_hat_x_ = 0;
    int pad_hat_y_ = 0;
    int window_width_ = 0;
    int window_height_ = 0;
    bool gamepad_enabled_ = false;
    bool antimicrox_live_ = false;
    bool pad_debug_ = false;
    bool screenshots_enabled_ = false;
    long long auto_screenshot_ms_ = 0;
    long long last_shot_ms_ = 0;
    bool surface_acknowledged_ = false;
    std::vector<ScriptedKey> scripted_keys_;
};

} // namespace haldx::player
#endif /* HALDX_PLAYER_SDL3_HOST_H */
