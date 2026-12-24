// SPDX-License-Identifier: MIT
// clang-format off
// NOLINTBEGIN
#pragma once
#include <cstdint>
struct ANativeWindow;
void configureD3D9Bridge(void* guestBase,uint32_t (*allocator)(uint32_t),void (*deallocator)(uint32_t));
// Optional cooperative guest-progress callback invoked during long lock/decode work.
void setD3D9ProgressCallback(void (*callback)());
// Optional game profile hook: guest address of the GetDepthStencilSurface output
// slot that owns an extra depth reference across Reset (0 disables it).
void setD3D9RetainedDepthDescriptor(uint32_t outputAddress);
void shutdownD3D9Bridge();
void setD3D9HostWindow(ANativeWindow* window);
void setD3D9RenderSize(unsigned width,unsigned height);
// Host window client size in pixels, used to letterbox the game back buffer
// when the window aspect differs from the back buffer aspect.
void setD3D9WindowSize(unsigned width,unsigned height);
// Launcher compatibility options; call before the game creates its device.
void setD3D9Compatibility(bool cpuTextures,unsigned backBuffers);
bool d3d9RequestsSurface();
void acknowledgeD3D9Surface(bool available);
uint32_t createGuestD3D9(uint32_t sdk);
uint32_t dispatchGuestD3D9(uint32_t token,const uint32_t* args,uint32_t* argumentCount);
// NOLINTEND
// clang-format on
