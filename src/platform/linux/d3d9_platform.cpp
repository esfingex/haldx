// SPDX-License-Identifier: MIT
// clang-format off
// NOLINTBEGIN
// Linux D3D9 platform hooks: desktop visual parity (MSAA pass-through, no
// camera culling by default, DXVK log in user cache) and the X11 test display.
#include <haldx/player/d3d9_platform.h>
#include <haldx/player/d3d9_bridge.h>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>

extern "C" ANativeWindow* dxvkCreateTestWindow();
extern "C" void dxvkDestroyTestWindow(ANativeWindow* window);

namespace {
ANativeWindow* g_testWindow = nullptr;
}

void haldxD3D9PlatformBeforeRendererInit() {
    const char* cull = std::getenv("HALDX_CULL");
    const bool enableCull = cull && *cull && std::strcmp(cull, "0") != 0;
    if (!enableCull) {
        static auto s_cull_enable = reinterpret_cast<void(*)(int)>(
            resolveGraphicsCacheSymbol("nfs_camera_cull_set_enabled"));
        if (s_cull_enable) s_cull_enable(0);
    }
}

void haldxD3D9PlatformConfigureBackend() {
    // Keep the DXVK log in the user's cache unless the caller already chose a
    // directory. Empty values are treated as unset.
    const char* dxvkLogPath = std::getenv("DXVK_LOG_PATH");
    if (!dxvkLogPath || !*dxvkLogPath) {
        std::string directory;
        if (const char* cache = std::getenv("XDG_CACHE_HOME"); cache && *cache)
            directory = std::string(cache) + "/haldx";
        else if (const char* home = std::getenv("HOME"); home && *home)
            directory = std::string(home) + "/.cache/haldx";
        else
            directory = "/tmp/haldx";
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        setenv("DXVK_LOG_PATH", error ? "none" : directory.c_str(), 1);
    }
    if (std::getenv("NFS_D3D9_TEST_DISPLAY")) {
        auto window = dxvkCreateTestWindow();
        if (!window) throw std::runtime_error("Xlib test display unavailable");
        g_testWindow = window;
        setD3D9HostWindow(window);
        acknowledgeD3D9Surface(true);
    }
}

void haldxD3D9PlatformSetHostWindow(ANativeWindow* /*window*/, bool /*nativeGles*/, bool /*nativeVk*/) {}

D3DMULTISAMPLE_TYPE haldxD3D9PlatformMultiSampleType(uint32_t type) {
    return static_cast<D3DMULTISAMPLE_TYPE>(type);
}
DWORD haldxD3D9PlatformMultiSampleQuality(uint32_t quality) {
    return static_cast<DWORD>(quality);
}
BOOL haldxD3D9PlatformWindowed() { return TRUE; }
uint32_t haldxD3D9PlatformRefreshRate(uint32_t /*requested*/) { return 0; }

void haldxD3D9PlatformShutdown() {
    if (g_testWindow) {
        setD3D9HostWindow(nullptr);
        dxvkDestroyTestWindow(g_testWindow);
        g_testWindow = nullptr;
    }
}

void haldxD3D9PlatformDeviceActive(IDirect3DDevice9* /*device*/) {}
void haldxD3D9PlatformContrastPreFrame(void* /*guestBase*/) {}
void haldxD3D9PlatformContrastPostFrame(void* /*guestBase*/) {}
// NOLINTEND
// clang-format on
