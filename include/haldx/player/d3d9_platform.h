// SPDX-License-Identifier: MIT
// clang-format off
// NOLINTBEGIN
#pragma once
#include <cstdint>
#include <d3d9.h>
void* resolveGraphicsCacheSymbol(const char* name);
struct ANativeWindow;

void haldxD3D9PlatformBeforeRendererInit();
void haldxD3D9PlatformConfigureBackend();
void haldxD3D9PlatformSetHostWindow(ANativeWindow* window, bool nativeGles, bool nativeVk);
D3DMULTISAMPLE_TYPE haldxD3D9PlatformMultiSampleType(uint32_t type);
DWORD haldxD3D9PlatformMultiSampleQuality(uint32_t quality);
BOOL haldxD3D9PlatformWindowed();
uint32_t haldxD3D9PlatformRefreshRate(uint32_t requested);
void haldxD3D9PlatformShutdown();
void haldxD3D9PlatformDeviceActive(IDirect3DDevice9* device);
void haldxD3D9PlatformContrastPreFrame(void* guestBase);
void haldxD3D9PlatformContrastPostFrame(void* guestBase);
// NOLINTEND
// clang-format on
