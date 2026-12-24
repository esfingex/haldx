// SPDX-License-Identifier: MIT
// clang-format off
// NOLINTBEGIN
#pragma once
// Opaque host-window handle shared by the runtime, the D3D9 bridge and the
// Linux player. DXVK Native's WSI casts the concrete window pointer to HWND.
struct ANativeWindow {
    void* handle;
};
// NOLINTEND
// clang-format on
