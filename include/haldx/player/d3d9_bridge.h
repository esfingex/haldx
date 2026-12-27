// SPDX-License-Identifier: MIT
// clang-format off
// NOLINTBEGIN
#pragma once
#include <cstddef>
#include <cstdint>
struct ANativeWindow;
// Optional generic texture-mod hook. The cartridge receives the raw level-0
// surface when it is unlocked and may return a BGRA8 replacement (D3D9
// A8R8G8B8). The bridge creates/caches the replacement texture and substitutes
// it on SetTexture; the game's own texture object and descriptors stay intact.
struct HaldxD3D9TextureUpload {
    uint32_t width;
    uint32_t height;
    uint32_t levels;
    uint32_t format;
    const uint8_t* pixels;
    uint32_t pitch;
    size_t size;
};
struct HaldxD3D9TextureLevel {
    const uint8_t* pixels;
    uint32_t pitch;
    uint32_t size;
};
struct HaldxD3D9TextureReplacement {
    uint32_t width;
    uint32_t height;
    uint32_t format; // 0/21 = A8R8G8B8 BGRA8, or D3DFMT_DXT1/3/5
    uint32_t level_count;
    const HaldxD3D9TextureLevel* levels;
};
typedef int (*HaldxD3D9TextureOverrideFn)(void* user, const HaldxD3D9TextureUpload* upload,
                                          HaldxD3D9TextureReplacement* replacement);
void setD3D9TextureOverride(void* user, HaldxD3D9TextureOverrideFn callback);
// Generic fullscreen post-process pass applied before Present. nullptr disables it.
struct HaldxD3D9PostFxSettings {
    uint32_t struct_size;
    float contrast;    // 1.0 = unchanged
    float saturation;  // 1.0 = unchanged
    float sharpen;     // 0.0 = unchanged
    float brightness;  // 0.0 = unchanged
    // Optional 2D-strip colour LUT: BGRA8, width = lut_size * lut_size,
    // height = lut_size (slices along U, red inside a slice, green along V).
    uint32_t lut_width;
    uint32_t lut_height;
    uint32_t lut_size;
    float lut_strength;       // 0..1, 0 = no LUT
    const uint8_t* lut_pixels; // lut_width * lut_height * 4 bytes, or null
};
void setD3D9PostFx(const HaldxD3D9PostFxSettings* settings);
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
