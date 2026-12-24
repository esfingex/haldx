// SPDX-License-Identifier: MIT
// clang-format off
// NOLINTBEGIN
// Host-window bridge for DXVK Native. The concrete window pointer (GLFWwindow*
// in the player) is stored as an opaque handle and returned as the fake HWND
// that DXVK Native's WSI casts back to its native window type.
#include <cstdint>

#include <d3d9.h>

#include <haldx/player/d3d9_bridge.h>
#include <haldx/player/anative_window.h>

namespace {
ANativeWindow* g_window = nullptr;
}

extern "C" void dxvkAndroidSetWindow(ANativeWindow* window) { g_window = window; }

extern "C" HWND dxvkAndroidGetWindowHandle() {
    return (g_window != nullptr && g_window->handle != nullptr)
               ? reinterpret_cast<HWND>(g_window->handle)
               : nullptr;
}

extern "C" void dxvkAndroidSetRenderSize(uint32_t /*width*/, uint32_t /*height*/) {}

extern "C" ANativeWindow* dxvkCreateTestWindow() { return nullptr; }

extern "C" void dxvkDestroyTestWindow(ANativeWindow* /*window*/) {}

extern "C" void dxvkAndroidSetInstanceProcAddr(void* /*entry*/) {}

extern "C" void* dxvkAndroidGetInstanceProcAddr() { return nullptr; }
// NOLINTEND
// clang-format on
