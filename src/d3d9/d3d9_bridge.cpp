// SPDX-License-Identifier: MIT
// NOLINTBEGIN
#include "dxt_shadow.h"
#include "vertex_formats.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <d3d9.h>
#include <dlfcn.h>
#include <filesystem>
#include <haldx/player/d3d9_bridge.h>
#include <haldx/player/d3d9_platform.h>
#include <haldx/runtime/graphics_cache.h>
#include <haldx/runtime/runtime_log.h>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>

void* getGraphicsCacheHandle();

extern "C" IDirect3D9* Direct3DCreate9(UINT sdk);
extern "C" void dxvkAndroidSetWindow(ANativeWindow* window);
extern "C" HWND dxvkAndroidGetWindowHandle();
extern "C" void dxvkAndroidSetRenderSize(uint32_t width, uint32_t height);
static std::atomic<uint32_t> s_targetRenderWidth{0}, s_targetRenderHeight{0};
static std::atomic<uint32_t> s_windowWidth{0}, s_windowHeight{0};
static std::atomic<uint32_t> s_backBufferWidth{0}, s_backBufferHeight{0};
static bool honorGuestBackbuffer() {
    static const bool honor = [] {
        const char* value = std::getenv("HALDX_GUEST_BACKBUFFER");
        return !(value && std::strcmp(value, "0") == 0);
    }();
    return honor;
}
void setD3D9RenderSize(unsigned width, unsigned height) {
    // Desktop players: DXVK scales the game's own back buffer to the window.
    // Forcing the window size here leaves the 640x480 front end in a corner.
    if (honorGuestBackbuffer())
        return;
    s_targetRenderWidth = width;
    s_targetRenderHeight = height;
    dxvkAndroidSetRenderSize(width, height);
}
void setD3D9WindowSize(unsigned width, unsigned height) {
    s_windowWidth = width;
    s_windowHeight = height;
}
static void (*s_progressCallback)() = nullptr;
void setD3D9ProgressCallback(void (*callback)()) {
    s_progressCallback = callback;
}
namespace {
constexpr uint32_t methodBase = 0x7e000000;
enum class Kind : uint32_t {
    D3D9 = 1,
    Device = 2,
    Texture = 3,
    Cube = 4,
    Surface = 5,
    VertexBuffer = 6,
    IndexBuffer = 7,
    VertexShader = 8,
    PixelShader = 9,
    Declaration = 10,
    StateBlock = 11,
    Query = 12,
    SwapChain = 13,
    VolumeTexture = 14,
    Volume = 15
};
struct Object {
    IUnknown* native;
    Kind kind;
    uint32_t references = 1;
    CompressedView compressed;
    uint32_t parent = 0;
    uint32_t children = 0;
    bool losable = false;
    IDirect3DBaseTexture9* replacement = nullptr;
};
std::unordered_map<uint32_t, Object> objects;
void* s_textureOverrideUser = nullptr;
HaldxD3D9TextureOverrideFn s_textureOverride = nullptr;
IDirect3DDevice9* s_primaryDevice = nullptr;
std::atomic<uint64_t> s_textureReplacements{0};
// Multi-slot MRU cache to avoid hash table lookups when alternating between
// device, active textures, vertex buffers, and index buffers (~40k calls/frame).
struct FastObjCache {
    uint32_t addr;
    Object* obj;
};
static FastObjCache s_obj_cache[4]{};

static inline void clearObjectCache() {
    std::memset(s_obj_cache, 0, sizeof(s_obj_cache));
}

Object* findObject(uint32_t address) {
    if (__builtin_expect(s_obj_cache[0].addr == address && s_obj_cache[0].obj != nullptr, 1)) {
        return s_obj_cache[0].obj;
    }
    for (int i = 1; i < 4; ++i) {
        if (s_obj_cache[i].addr == address && s_obj_cache[i].obj) {
            auto hit = s_obj_cache[i];
            s_obj_cache[i] = s_obj_cache[0];
            s_obj_cache[0] = hit;
            return hit.obj;
        }
    }
    auto found = objects.find(address);
    if (found == objects.end())
        return nullptr;
    s_obj_cache[3] = s_obj_cache[2];
    s_obj_cache[2] = s_obj_cache[1];
    s_obj_cache[1] = s_obj_cache[0];
    s_obj_cache[0] = {address, &found->second};
    return &found->second;
}
std::unordered_map<IUnknown*, uint32_t> addresses;
const bool s_is_native_vk = []() {
    const char* rend = std::getenv("HALDX_RENDERER");
    return rend && (std::strcmp(rend, "vulkan_native") == 0);
}();
const bool s_is_native_gles = []() {
    const char* rend = std::getenv("HALDX_RENDERER");
    return rend && (std::strcmp(rend, "opengl") == 0 || std::strcmp(rend, "opengl_es") == 0);
}();
void* guestBase;
uint32_t (*allocateGuest)(uint32_t);
void (*freeGuest)(uint32_t);
std::atomic<ANativeWindow*> hostWindow{nullptr};
std::atomic<bool> surfaceRequested{false}, surfaceAvailable{false};
void* pointer(uint32_t address) {
    return address ? static_cast<uint8_t*>(guestBase) + address : nullptr;
}
void write(uint32_t address, uint32_t value) {
    if (!address)
        throw std::runtime_error("Null D3D9 output");
    std::memcpy(pointer(address), &value, 4);
}
uint32_t wrap(IUnknown* native, Kind kind) {
    if (!native)
        return 0;
    auto previous = addresses.find(native);
    if (previous != addresses.end()) {
        ++objects.at(previous->second).references;
        return previous->second;
    }
    static constexpr uint32_t sizes[] = {0, 17, 119, 22, 22, 17, 14, 14, 5, 5, 5, 6, 8, 10, 22, 11};
    uint32_t count = sizes[static_cast<uint32_t>(kind)];
    uint32_t table = allocateGuest(count * 4), object = allocateGuest(4);
    for (uint32_t i = 0; i < count; ++i)
        write(table + i * 4, methodBase + static_cast<uint32_t>(kind) * 4096 + i * 16);
    write(object, table);
    objects.emplace(object, Object{native, kind});
    addresses.emplace(native, object);
    return object;
}
// The guest handle's kind decides the interface: D3D9 interfaces form single
// inheritance chains from IUnknown, so once the kind matches, static_cast is
// exact. dynamic_cast on every SetTexture/SetStreamSource cost ~3% of a race.
template <class T> bool kindMatches(Kind kind) {
    if constexpr (std::is_same_v<T, IDirect3DSurface9>)
        return kind == Kind::Surface;
    else if constexpr (std::is_same_v<T, IDirect3DBaseTexture9>)
        return kind == Kind::Texture || kind == Kind::Cube || kind == Kind::VolumeTexture;
    else if constexpr (std::is_same_v<T, IDirect3DTexture9>)
        return kind == Kind::Texture;
    else if constexpr (std::is_same_v<T, IDirect3DCubeTexture9>)
        return kind == Kind::Cube;
    else if constexpr (std::is_same_v<T, IDirect3DVertexBuffer9>)
        return kind == Kind::VertexBuffer;
    else if constexpr (std::is_same_v<T, IDirect3DIndexBuffer9>)
        return kind == Kind::IndexBuffer;
    else if constexpr (std::is_same_v<T, IDirect3DVertexShader9>)
        return kind == Kind::VertexShader;
    else if constexpr (std::is_same_v<T, IDirect3DPixelShader9>)
        return kind == Kind::PixelShader;
    else if constexpr (std::is_same_v<T, IDirect3DVertexDeclaration9>)
        return kind == Kind::Declaration;
    else
        return false;
}
template <class T> T* nativeObject(uint32_t address) {
    if (!address)
        return nullptr;
    Object* entry = findObject(address);
    if (!entry)
        return nullptr;
    if (kindMatches<T>(entry->kind))
        return static_cast<T*>(entry->native);
    auto native = dynamic_cast<T*>(entry->native);
    return native;
}
uint32_t wrapTexture(IDirect3DBaseTexture9* texture) {
    if (!texture)
        return 0;
    switch (texture->GetType()) {
    case D3DRTYPE_TEXTURE:
        return wrap(texture, Kind::Texture);
    case D3DRTYPE_CUBETEXTURE:
        return wrap(texture, Kind::Cube);
    case D3DRTYPE_VOLUMETEXTURE:
        return wrap(texture, Kind::VolumeTexture);
    default:
        throw std::runtime_error("Unknown D3D9 base texture type");
    }
}
static bool samplerWrapClampEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("HALDX_SAMPLER_CLAMP");
        return value && *value && std::strcmp(value, "0") != 0;
    }();
    return enabled;
}
static uint32_t effectiveSamplerValue(uint32_t sampler, uint32_t type, uint32_t value) {
    if (samplerWrapClampEnabled() && sampler < 4 && (type == 1 || type == 2) &&
        value == D3DTADDRESS_WRAP)
        return D3DTADDRESS_CLAMP;
    return value;
}
struct FastD3D9Filter {
    uint32_t rs[256];
    uint8_t rs_valid[256];
    uint32_t ss[16][16];
    uint8_t ss_valid[16][16];
    uint32_t tss[8][33];
    uint8_t tss_valid[8][33];
    uint32_t tex[16];
    uint64_t tex_epoch[16];
    uint8_t tex_valid[16];
    uint32_t decl;
    uint64_t decl_epoch;
    uint8_t decl_valid;
    uint32_t fvf;
    uint8_t fvf_valid;
    uint32_t vs;
    uint64_t vs_epoch;
    uint8_t vs_valid;
    uint32_t ps;
    uint64_t ps_epoch;
    uint8_t ps_valid;
    uint32_t stream_buf[4];
    uint32_t stream_offset[4];
    uint32_t stream_stride[4];
    uint64_t stream_epoch[4];
    uint8_t stream_valid[4];
    uint32_t stream_freq[4];
    uint8_t stream_freq_valid[4];
    uint32_t ib;
    uint64_t ib_epoch;
    uint8_t ib_valid;
    uint32_t light_enabled[8];
    uint8_t light_valid[8];
    uint32_t sw_enabled;
    uint8_t sw_valid;
    uint64_t epoch;

    void forget() {
        std::memset(rs_valid, 0, sizeof(rs_valid));
        std::memset(ss_valid, 0, sizeof(ss_valid));
        std::memset(tss_valid, 0, sizeof(tss_valid));
        std::memset(tex_valid, 0, sizeof(tex_valid));
        std::memset(stream_valid, 0, sizeof(stream_valid));
        std::memset(stream_freq_valid, 0, sizeof(stream_freq_valid));
        std::memset(light_valid, 0, sizeof(light_valid));
        decl_valid = 0;
        fvf_valid = 0;
        vs_valid = 0;
        ps_valid = 0;
        ib_valid = 0;
        sw_valid = 0;
    }
    void notifyRetire() {
        ++epoch;
    }
    void notifyRtChange() {
        std::memset(tex_valid, 0, sizeof(tex_valid));
        ++epoch;
    }
    inline bool filter(uint32_t method, const uint32_t* args, uint32_t* count) {
        switch (method) {
        case 57: { // SetRenderState(State, Value)
            *count = 3;
            uint32_t st = args[1];
            if (st < 256) {
                uint32_t val = args[2];
                if (rs_valid[st] && rs[st] == val)
                    return true;
                rs[st] = val;
                rs_valid[st] = 1;
            }
            return false;
        }
        case 65: { // SetTexture(Stage, pTexture)
            *count = 3;
            uint32_t st = args[1];
            if (st < 16) {
                uint32_t tex_h = args[2];
                if (tex_valid[st] && tex[st] == tex_h && tex_epoch[st] == epoch)
                    return true;
                tex[st] = tex_h;
                tex_epoch[st] = epoch;
                tex_valid[st] = 1;
            }
            return false;
        }
        case 67: { // SetTextureStageState(Stage, Type, Value)
            *count = 4;
            uint32_t st = args[1], type = args[2];
            if (st < 8 && type < 33) {
                uint32_t val = args[3];
                if (tss_valid[st][type] && tss[st][type] == val)
                    return true;
                tss[st][type] = val;
                tss_valid[st][type] = 1;
            }
            return false;
        }
        case 69: { // SetSamplerState(Sampler, Type, Value)
            *count = 4;
            uint32_t smp = args[1], type = args[2];
            if (smp < 16 && type < 16) {
                uint32_t val = effectiveSamplerValue(smp, type, args[3]);
                if (ss_valid[smp][type] && ss[smp][type] == val)
                    return true;
                ss[smp][type] = val;
                ss_valid[smp][type] = 1;
            }
            return false;
        }
        case 87: { // SetVertexDeclaration(pDecl)
            *count = 2;
            uint32_t decl_h = args[1];
            if (decl_valid && decl == decl_h && decl_epoch == epoch)
                return true;
            decl = decl_h;
            decl_epoch = epoch;
            decl_valid = 1;
            fvf_valid = 0;
            return false;
        }
        case 89: { // SetFVF(FVF)
            *count = 2;
            uint32_t fvf_val = args[1];
            if (fvf_valid && fvf == fvf_val)
                return true;
            fvf = fvf_val;
            fvf_valid = 1;
            decl_valid = 0;
            return false;
        }
        case 92: { // SetVertexShader(pShader)
            *count = 2;
            uint32_t sh = args[1];
            if (vs_valid && vs == sh && vs_epoch == epoch)
                return true;
            vs = sh;
            vs_epoch = epoch;
            vs_valid = 1;
            return false;
        }
        case 100: { // SetStreamSource(Stream, pData, Offset, Stride)
            *count = 5;
            uint32_t stream = args[1];
            if (stream < 4) {
                uint32_t buf = args[2], offset = args[3], stride = args[4];
                if (stream_valid[stream] && stream_buf[stream] == buf &&
                    stream_offset[stream] == offset && stream_stride[stream] == stride &&
                    stream_epoch[stream] == epoch)
                    return true;
                stream_buf[stream] = buf;
                stream_offset[stream] = offset;
                stream_stride[stream] = stride;
                stream_epoch[stream] = epoch;
                stream_valid[stream] = 1;
            }
            return false;
        }
        case 102: { // SetStreamSourceFreq(Stream, Setting)
            *count = 3;
            uint32_t stream = args[1];
            if (stream < 4) {
                uint32_t setting = args[2];
                if (stream_freq_valid[stream] && stream_freq[stream] == setting)
                    return true;
                stream_freq[stream] = setting;
                stream_freq_valid[stream] = 1;
            }
            return false;
        }
        case 104: { // SetIndices(pIndexData)
            *count = 2;
            uint32_t ib_h = args[1];
            if (ib_valid && ib == ib_h && ib_epoch == epoch)
                return true;
            ib = ib_h;
            ib_epoch = epoch;
            ib_valid = 1;
            return false;
        }
        case 107: { // SetPixelShader(pShader)
            *count = 2;
            uint32_t sh = args[1];
            if (ps_valid && ps == sh && ps_epoch == epoch)
                return true;
            ps = sh;
            ps_epoch = epoch;
            ps_valid = 1;
            return false;
        }
        case 53: { // LightEnable(Index, Enable)
            *count = 3;
            uint32_t idx = args[1];
            if (idx < 8) {
                uint32_t enable = args[2] ? 1 : 0;
                if (light_valid[idx] && light_enabled[idx] == enable)
                    return true;
                light_enabled[idx] = enable;
                light_valid[idx] = 1;
            }
            return false;
        }
        case 77: { // SetSoftwareVertexProcessing(bSoftware)
            *count = 2;
            uint32_t sw = args[1] ? 1 : 0;
            if (sw_valid && sw_enabled == sw)
                return true;
            sw_enabled = sw;
            sw_valid = 1;
            return false;
        }
        default:
            return false;
        }
    }
};
static FastD3D9Filter s_fast_d3d9_filter{};
// D3D9 records SetRenderState/SetTexture/... inside BeginStateBlock..EndStateBlock
// instead of applying them. The dedup caches must stay out of the way while a
// block is being recorded, otherwise they cache values DXVK never applied and
// later swallow the real updates.
static std::atomic<int> s_stateBlockRecording{0};
static float s_fast_tf_cache[264][16];
static uint8_t s_fast_tf_valid[264] = {0};
static void forgetTransformCache() {
    std::memset(s_fast_tf_valid, 0, sizeof(s_fast_tf_valid));
}

void retireGuestObject(uint32_t address) {
    clearObjectCache();
    auto found = objects.find(address);
    if (found == objects.end())
        return;
    s_fast_d3d9_filter.notifyRetire();
    static auto s_filter_retire =
        reinterpret_cast<void (*)()>(dlsym(RTLD_DEFAULT, "nfs_d3d9_filter_notify_retired"));
    if (s_filter_retire)
        s_filter_retire();
    uint32_t table;
    std::memcpy(&table, pointer(address), 4);
    if (found->second.replacement) {
        found->second.replacement->Release();
        found->second.replacement = nullptr;
        s_textureReplacements.fetch_sub(1, std::memory_order_relaxed);
    }
    freeGuest(table);
    freeGuest(address);
    addresses.erase(found->second.native);
    objects.erase(found);
}
// A native D3D9 Release returned zero: DXVK destroyed that object. Cube/front
// faces and texture levels are embedded in their parent or delegate their
// public AddRef/Release to it, so any guest wrappers that still point at that
// native storage are dead too. Drop them from the tables without touching the
// freed native pointers again.
void retireDeadNativeFamily(uint32_t address) {
    auto found = objects.find(address);
    if (found == objects.end())
        return;
    uint32_t root = address;
    const uint32_t parent = found->second.parent;
    if (parent && objects.find(parent) != objects.end())
        root = parent;
    std::vector<uint32_t> family;
    family.push_back(root);
    for (const auto& item : objects)
        if (item.second.parent == root)
            family.push_back(item.first);
    for (uint32_t member : family)
        if (objects.find(member) != objects.end())
            retireGuestObject(member);
}
void attachTextureSurface(uint32_t texture, uint32_t surface) {
    if (!surface)
        return;
    auto& child = objects.at(surface);
    if (!child.parent) {
        child.parent = texture;
        ++objects.at(texture).children;
    } else if (child.parent != texture)
        throw std::runtime_error("D3D9 subresource changed parent");
}
// Some games copy an initial depth surface into an owned descriptor and
// release both on device Reset without calling AddRef. A cartridge can opt in
// by naming the guest output address of GetDepthStencilSurface that owns the
// extra reference; the bridge accounts for it and releases it before Reset.
uint32_t g_retainedDepthOutputAddress = 0;
uint32_t g_retainedDepthAddress = 0;
void retainInitialDepthDescriptor(uint32_t outputAddress, uint32_t surfaceAddress) {
    if (!g_retainedDepthOutputAddress || outputAddress != g_retainedDepthOutputAddress ||
        !surfaceAddress)
        return;
    auto& surface = objects.at(surfaceAddress);
    surface.native->AddRef();
    ++surface.references;
    g_retainedDepthAddress = surfaceAddress;
}
float floatValue(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, 4);
    return value;
}
uint32_t floatBits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    return bits;
}
CompressedView compressionView(uint32_t address) {
    auto found = objects.find(address);
    return found == objects.end() ? CompressedView{} : found->second.compressed;
}
// DXVK lets the CPU run at most BackBufferCount+1 frames ahead of the GPU.
// Fewer back buffers (the game's request is logged) serialise a CPU-heavy frame
// with its GPU work (Present waited 7-10 ms with the GPU 67% busy). Two
// back buffers allow DXVK's default latency of 3; the game only ever reads
// back buffer 0, so the extra buffers are invisible to it.
// Launcher "CPU/GPU Sync": 2 (default) or 1 for the lowest input latency.
std::atomic<uint32_t> configuredBackBuffers{2};
static uint32_t desktopBackBufferOverride() {
    static const uint32_t value = [] {
        const char* text = std::getenv("HALDX_BACKBUFFERS");
        if (!text || !*text)
            return 0u;
        unsigned long parsed = std::strtoul(text, nullptr, 10);
        return parsed > 3 ? 3u : parsed == 0 ? 0u : static_cast<uint32_t>(parsed);
    }();
    return value;
}
// Launcher "Compressed textures: convert on CPU": DXT decoded to RGBA8 even when the
// driver reports BC support, for drivers whose BC sampling is broken.
std::atomic<bool> forceCpuTextures{false};
uint32_t hostBackBufferCount(uint32_t requested) {
    uint32_t count = std::max(requested, configuredBackBuffers.load());
    uint32_t overrideCount = desktopBackBufferOverride();
    if (overrideCount)
        count = std::max(requested, overrideCount);
    static bool logged = false;
    if (!logged) {
        logged = true;
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx", "D3D9 game back buffers %u -> host %u",
                        requested, count);
    }
    return count;
}
static D3DMULTISAMPLE_TYPE effectiveMultiSampleType(uint32_t type) {
    return haldxD3D9PlatformMultiSampleType(type);
}
static DWORD effectiveMultiSampleQuality(uint32_t quality) {
    return haldxD3D9PlatformMultiSampleQuality(quality);
}
D3DPRESENT_PARAMETERS presentation(uint32_t address) {
    auto p = static_cast<const uint32_t*>(pointer(address));
    if (!p)
        throw std::runtime_error("Null D3D9 presentation parameters");
    D3DPRESENT_PARAMETERS result{};
    uint32_t targetW = s_targetRenderWidth.load(), targetH = s_targetRenderHeight.load();
    result.BackBufferWidth = (targetW > 0) ? targetW : p[0];
    result.BackBufferHeight = (targetH > 0) ? targetH : p[1];
    result.BackBufferFormat = static_cast<D3DFORMAT>(p[2]);
    result.BackBufferCount = hostBackBufferCount(p[3]);
    result.MultiSampleType = effectiveMultiSampleType(p[4]);
    result.MultiSampleQuality = effectiveMultiSampleQuality(p[5]);
    result.SwapEffect = static_cast<D3DSWAPEFFECT>(p[6]);
    result.hDeviceWindow = dxvkAndroidGetWindowHandle();
    result.Windowed = haldxD3D9PlatformWindowed();
    result.FullScreen_RefreshRateInHz = haldxD3D9PlatformRefreshRate(p[12]);
    result.EnableAutoDepthStencil = p[9];
    result.AutoDepthStencilFormat = static_cast<D3DFORMAT>(p[10]);
    result.Flags = p[11];
    result.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    return result;
}
#include "d3d9_locks.inc"
bool compressedFormat(D3DFORMAT format) {
    return format >= D3DFMT_DXT1 && format <= D3DFMT_DXT5;
}
D3DFORMAT nativeTextureFormat(IDirect3DDevice9* device, D3DFORMAT format, DWORD usage,
                              D3DRESOURCETYPE type) {
    if (!compressedFormat(format) || (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)))
        return format;
    if (forceCpuTextures.load())
        return D3DFMT_A8B8G8R8;
    IDirect3D9* d3d = nullptr;
    D3DDEVICE_CREATION_PARAMETERS parameters{};
    D3DDISPLAYMODE mode{};
    if (FAILED(device->GetDirect3D(&d3d)))
        return format;
    device->GetCreationParameters(&parameters);
    d3d->GetAdapterDisplayMode(parameters.AdapterOrdinal, &mode);
    HRESULT supported = d3d->CheckDeviceFormat(parameters.AdapterOrdinal, parameters.DeviceType,
                                               mode.Format, usage, type, format);
    d3d->Release();
    return SUCCEEDED(supported) ? format : D3DFMT_A8B8G8R8;
}
void describeOriginal(uint32_t address, D3DSURFACE_DESC* desc) {
    auto view = compressionView(address);
    if (view.texture && desc)
        desc->Format = static_cast<D3DFORMAT>(view.texture->format);
}
} // namespace

#include "postfx_lut_shader.inc"
#include "postfx_shader.inc"

namespace {
struct PostFxRuntime {
    bool enabled = false;
    float contrast = 1.0f;
    float saturation = 1.0f;
    float sharpen = 0.0f;
    float brightness = 0.0f;
    IDirect3DDevice9* device = nullptr;
    IDirect3DPixelShader9* shader = nullptr;
    IDirect3DPixelShader9* lutShader = nullptr;
    IDirect3DTexture9* sceneTexture = nullptr;
    IDirect3DSurface9* sceneSurface = nullptr;
    IDirect3DTexture9* lutTexture = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    D3DFORMAT format = D3DFMT_UNKNOWN;
    bool hasLut = false;
    uint32_t lutWidth = 0;
    uint32_t lutHeight = 0;
    uint32_t lutSize = 0;
    float lutStrength = 0.0f;
    std::vector<uint8_t> lutPixels;
};
PostFxRuntime s_postfx;

void releasePostFxScene() {
    if (s_postfx.sceneSurface) {
        s_postfx.sceneSurface->Release();
        s_postfx.sceneSurface = nullptr;
    }
    if (s_postfx.sceneTexture) {
        s_postfx.sceneTexture->Release();
        s_postfx.sceneTexture = nullptr;
    }
    s_postfx.width = 0;
    s_postfx.height = 0;
    s_postfx.format = D3DFMT_UNKNOWN;
}

void resetPostFxResources() {
    releasePostFxScene();
    if (s_postfx.lutTexture) {
        s_postfx.lutTexture->Release();
        s_postfx.lutTexture = nullptr;
    }
    if (s_postfx.shader) {
        s_postfx.shader->Release();
        s_postfx.shader = nullptr;
    }
    if (s_postfx.lutShader) {
        s_postfx.lutShader->Release();
        s_postfx.lutShader = nullptr;
    }
    s_postfx.device = nullptr;
}

void configurePostFx(const HaldxD3D9PostFxSettings* settings) {
    if (!settings) {
        s_postfx.enabled = false;
        s_postfx.hasLut = false;
        s_postfx.lutPixels.clear();
        resetPostFxResources();
        return;
    }
    auto clamp = [](float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); };
    s_postfx.contrast = clamp(settings->contrast, 0.25f, 2.5f);
    s_postfx.saturation = clamp(settings->saturation, 0.0f, 2.5f);
    s_postfx.sharpen = clamp(settings->sharpen, 0.0f, 2.5f);
    s_postfx.brightness = clamp(settings->brightness, -0.5f, 0.5f);
    s_postfx.hasLut = false;
    s_postfx.lutWidth = settings->lut_width;
    s_postfx.lutHeight = settings->lut_height;
    s_postfx.lutSize = settings->lut_size;
    s_postfx.lutStrength = clamp(settings->lut_strength, 0.0f, 1.0f);
    s_postfx.lutPixels.clear();
    if (settings->lut_pixels && settings->lut_width && settings->lut_height &&
        settings->lut_size >= 2 && settings->lut_size <= 64 &&
        settings->lut_width == settings->lut_size * settings->lut_size &&
        settings->lut_height == settings->lut_size && s_postfx.lutStrength > 0.0f) {
        const size_t bytes = size_t(settings->lut_width) * settings->lut_height * 4u;
        s_postfx.lutPixels.assign(settings->lut_pixels, settings->lut_pixels + bytes);
        s_postfx.hasLut = true;
    }
    s_postfx.enabled = true;
    resetPostFxResources();
}

void runD3D9PostProcess(IDirect3DDevice9* device) {
    if (!s_postfx.enabled || !device)
        return;
    IDirect3DSurface9* backbuffer = nullptr;
    if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backbuffer)) || !backbuffer)
        return;
    D3DSURFACE_DESC desc{};
    if (FAILED(backbuffer->GetDesc(&desc)) || !desc.Width || !desc.Height) {
        backbuffer->Release();
        return;
    }
    if (s_postfx.device != device || !s_postfx.shader) {
        resetPostFxResources();
        s_postfx.device = device;
        if (FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(kPostFxPixelShader),
                                             &s_postfx.shader)) ||
            !s_postfx.shader) {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "haldx", "D3D9 postfx shader creation failed");
            backbuffer->Release();
            return;
        }
        if (s_postfx.hasLut) {
            if (FAILED(device->CreatePixelShader(
                    reinterpret_cast<const DWORD*>(kPostFxLutPixelShader), &s_postfx.lutShader)) ||
                !s_postfx.lutShader) {
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "haldx",
                                "D3D9 postfx LUT shader creation failed; using scalar postfx");
                s_postfx.hasLut = false;
            } else if (FAILED(device->CreateTexture(s_postfx.lutWidth, s_postfx.lutHeight, 1, 0,
                                                    D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                                                    &s_postfx.lutTexture, nullptr)) ||
                       !s_postfx.lutTexture) {
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "haldx", "D3D9 postfx LUT texture failed (%ux%u)",
                                s_postfx.lutWidth, s_postfx.lutHeight);
                s_postfx.hasLut = false;
            } else {
                D3DLOCKED_RECT locked{};
                if (FAILED(s_postfx.lutTexture->LockRect(0, &locked, nullptr, 0)) ||
                    !locked.pBits) {
                    s_postfx.hasLut = false;
                } else {
                    for (uint32_t y = 0; y < s_postfx.lutHeight; ++y) {
                        std::memcpy(static_cast<uint8_t*>(locked.pBits) +
                                        size_t(y) * size_t(locked.Pitch),
                                    s_postfx.lutPixels.data() + size_t(y) * s_postfx.lutWidth * 4u,
                                    size_t(s_postfx.lutWidth) * 4u);
                    }
                    s_postfx.lutTexture->UnlockRect(0);
                }
            }
        }
    }
    if (!s_postfx.sceneTexture || s_postfx.width != desc.Width || s_postfx.height != desc.Height ||
        s_postfx.format != desc.Format) {
        releasePostFxScene();
        if (FAILED(device->CreateTexture(desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET,
                                         desc.Format, D3DPOOL_DEFAULT, &s_postfx.sceneTexture,
                                         nullptr)) ||
            !s_postfx.sceneTexture ||
            FAILED(s_postfx.sceneTexture->GetSurfaceLevel(0, &s_postfx.sceneSurface)) ||
            !s_postfx.sceneSurface) {
            releasePostFxScene();
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "haldx",
                            "D3D9 postfx scene texture failed (%ux%u format=%u)", desc.Width,
                            desc.Height, unsigned(desc.Format));
            backbuffer->Release();
            return;
        }
        s_postfx.width = desc.Width;
        s_postfx.height = desc.Height;
        s_postfx.format = desc.Format;
    }
    if (FAILED(device->StretchRect(backbuffer, nullptr, s_postfx.sceneSurface, nullptr,
                                   D3DTEXF_NONE))) {
        backbuffer->Release();
        return;
    }

    IDirect3DStateBlock9* stateBlock = nullptr;
    if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &stateBlock)) || !stateBlock ||
        FAILED(stateBlock->Capture())) {
        if (stateBlock)
            stateBlock->Release();
        backbuffer->Release();
        return;
    }
    IDirect3DSurface9* oldRenderTarget = nullptr;
    IDirect3DSurface9* oldDepthStencil = nullptr;
    device->GetRenderTarget(0, &oldRenderTarget);
    device->GetDepthStencilSurface(&oldDepthStencil);

    D3DVIEWPORT9 viewport{0, 0, desc.Width, desc.Height, 0.0f, 1.0f};
    device->SetRenderTarget(0, backbuffer);
    device->SetDepthStencilSurface(nullptr);
    device->SetViewport(&viewport);
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_LIGHTING, FALSE);
    device->SetRenderState(D3DRS_FOGENABLE, FALSE);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0000000Fu);
    device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, FALSE);
    device->SetTexture(0, s_postfx.sceneTexture);
    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    const bool useLut = s_postfx.hasLut && s_postfx.lutShader && s_postfx.lutTexture;
    if (useLut) {
        device->SetTexture(1, s_postfx.lutTexture);
        device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        device->SetTextureStageState(1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        device->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        device->SetTextureStageState(1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        device->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        device->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        device->SetSamplerState(1, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        device->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        device->SetSamplerState(1, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    }
    device->SetVertexShader(nullptr);
    device->SetPixelShader(useLut ? s_postfx.lutShader : s_postfx.shader);
    device->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    device->SetStreamSource(0, nullptr, 0, 0);
    device->SetIndices(nullptr);
    float texel[4] = {1.0f / static_cast<float>(desc.Width), 1.0f / static_cast<float>(desc.Height),
                      0.0f, 0.0f};
    float params[4] = {s_postfx.contrast, s_postfx.saturation, s_postfx.sharpen,
                       s_postfx.brightness};
    device->SetPixelShaderConstantF(0, texel, 1);
    device->SetPixelShaderConstantF(1, params, 1);
    if (useLut) {
        const float n = static_cast<float>(s_postfx.lutSize);
        float lutParams[4] = {n, n - 1.0f, 1.0f / (n * n), 1.0f / n};
        float lutParams2[4] = {0.5f, 1.0f, s_postfx.lutStrength, 0.5f / n};
        device->SetPixelShaderConstantF(6, lutParams, 1);
        device->SetPixelShaderConstantF(7, lutParams2, 1);
    }
    struct PostFxVertex {
        float x, y, z, rhw, u, v;
    };
    const float w = static_cast<float>(desc.Width);
    const float h = static_cast<float>(desc.Height);
    const PostFxVertex quad[4] = {{0.0f, 0.0f, 0.5f, 1.0f, 0.0f, 0.0f},
                                  {w, 0.0f, 0.5f, 1.0f, 1.0f, 0.0f},
                                  {0.0f, h, 0.5f, 1.0f, 0.0f, 1.0f},
                                  {w, h, 0.5f, 1.0f, 1.0f, 1.0f}};
    if (SUCCEEDED(device->BeginScene())) {
        device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(PostFxVertex));
        device->EndScene();
    }
    if (stateBlock) {
        stateBlock->Apply();
        stateBlock->Release();
    }
    device->SetRenderTarget(0, oldRenderTarget);
    device->SetDepthStencilSurface(oldDepthStencil);
    if (oldRenderTarget)
        oldRenderTarget->Release();
    if (oldDepthStencil)
        oldDepthStencil->Release();
    backbuffer->Release();
}
} // namespace

void setD3D9RetainedDepthDescriptor(uint32_t outputAddress) {
    g_retainedDepthOutputAddress = outputAddress;
}
void* resolveGraphicsCacheSymbol(const char* name);
void setD3D9TextureOverride(void* user, HaldxD3D9TextureOverrideFn callback) {
    s_textureOverrideUser = user;
    s_textureOverride = callback;
}
void setD3D9PostFx(const HaldxD3D9PostFxSettings* settings) {
    configurePostFx(settings);
}
void setD3D9Compatibility(bool cpuTextures, unsigned backBuffers) {
    forceCpuTextures = cpuTextures;
    configuredBackBuffers = backBuffers < 1 ? 1u : backBuffers > 3 ? 3u : backBuffers;
}
void configureD3D9Bridge(void* base, uint32_t (*allocator)(uint32_t),
                         void (*deallocator)(uint32_t)) {
    guestBase = base;
    allocateGuest = allocator;
    freeGuest = deallocator;
    if (const char* cpu = std::getenv("HALDX_CPU_TEXTURES");
        cpu && *cpu && std::strcmp(cpu, "0") != 0)
        forceCpuTextures = true;
    getGraphicsCacheHandle();
    haldxD3D9PlatformBeforeRendererInit();
    if (s_is_native_gles) {
        static auto s_gles_init =
            reinterpret_cast<int (*)()>(resolveGraphicsCacheSymbol("nfs_native_gles_init"));
        if (s_gles_init) {
            int ret = s_gles_init();
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx-GLES",
                            "Native Pure Rust GLES initialized (result=%d)", ret);
        }
    } else if (s_is_native_vk) {
        static auto s_vk_init =
            reinterpret_cast<int (*)()>(resolveGraphicsCacheSymbol("nfs_native_vk_init"));
        if (s_vk_init) {
            int ret = s_vk_init();
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx-VK",
                            "Native Pure Rust Vulkan initialized (result=%d)", ret);
        }
    }
    haldxD3D9PlatformConfigureBackend();
}
void shutdownD3D9Bridge() {
    resetPostFxResources();
    for (auto& lock : resourceLocks)
        freeGuest(lock.second.guest);
    resourceLocks.clear();
    // Shut down in dependency order (surfaces before their parents). A cube
    // face or texture level delegates Release to its parent, so a parent can
    // reach zero while its guest wrappers are still listed: retireDeadNativeFamily
    // removes them immediately so we never Release freed native storage again.
    std::vector<uint32_t> order;
    order.reserve(objects.size());
    for (uint32_t kind = 15; kind; --kind)
        for (const auto& item : objects)
            if (static_cast<uint32_t>(item.second.kind) == kind)
                order.push_back(item.first);
    for (uint32_t address : order) {
        auto found = objects.find(address);
        if (found == objects.end())
            continue;
        const uint32_t references = found->second.references;
        for (uint32_t n = 0; n < references; ++n) {
            auto current = objects.find(address);
            if (current == objects.end())
                break;
            if (!current->second.native->Release()) {
                retireDeadNativeFamily(address);
                break;
            }
        }
        auto remaining = objects.find(address);
        if (remaining != objects.end()) {
            const uint32_t parent = remaining->second.parent;
            retireGuestObject(address);
            if (parent) {
                auto owner = objects.find(parent);
                if (owner != objects.end() && owner->second.children)
                    --owner->second.children;
            }
        }
    }
    clearObjectCache();
    for (auto it = objects.begin(); it != objects.end();) {
        if (it->second.replacement) {
            it->second.replacement->Release();
            it->second.replacement = nullptr;
        }
        uint32_t table;
        std::memcpy(&table, pointer(it->first), 4);
        freeGuest(table);
        freeGuest(it->first);
        addresses.erase(it->second.native);
        it = objects.erase(it);
    }
    s_textureReplacements.store(0, std::memory_order_relaxed);
    s_primaryDevice = nullptr;
    addresses.clear();
    surfaceRequested = false;
    surfaceAvailable = false;
    haldxD3D9PlatformShutdown();
}
void setD3D9HostWindow(ANativeWindow* window) {
    ANativeWindow* prev = hostWindow.load();
    if (prev == window && window != nullptr) {
        return;
    }
    hostWindow = window;
    haldxD3D9PlatformSetHostWindow(window, s_is_native_gles, s_is_native_vk);
    dxvkAndroidSetWindow(window);
}
bool d3d9RequestsSurface() {
    return surfaceRequested;
}
void acknowledgeD3D9Surface(bool available) {
    surfaceAvailable = available;
}
uint32_t createGuestD3D9(uint32_t sdk) {
    try {
        auto native = Direct3DCreate9(sdk);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx", "Native Direct3DCreate9 sdk=%u", sdk);
        return wrap(native, Kind::D3D9);
    } catch (const std::exception& error) {
        NFS_RUNTIME_LOG(ANDROID_LOG_ERROR, "haldx", "Direct3DCreate9 failed: %s", error.what());
        throw;
    } catch (...) {
        NFS_RUNTIME_LOG(ANDROID_LOG_ERROR, "haldx", "Direct3DCreate9 failed: unknown exception");
        throw;
    }
}
// Logs each vertex declaration type the first time the game uses it, flagging the
// ones this GPU cannot fetch (see vertex_formats.h): the evidence for stretched geometry.
void noteVertexDeclaration(const D3DVERTEXELEMENT9* elements) {
    if (!elements)
        return;
    static auto s_hash_decl = reinterpret_cast<uint64_t (*)(const D3DVertexElement9Raw*)>(
        dlsym(RTLD_DEFAULT, "nfs_d3d9_hash_vertex_declaration"));
    static auto s_stride = reinterpret_cast<uint32_t (*)(const D3DVertexElement9Raw*, uint32_t)>(
        dlsym(RTLD_DEFAULT, "nfs_d3d9_get_stream_stride"));
    if (s_hash_decl) {
        uint64_t hash = s_hash_decl(reinterpret_cast<const D3DVertexElement9Raw*>(elements));
        uint32_t stride0 =
            s_stride ? s_stride(reinterpret_cast<const D3DVertexElement9Raw*>(elements), 0) : 0;
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx",
                        "D3D9 vertex decl parsed: hash=%016llx stream0_stride=%u",
                        (unsigned long long)hash, stride0);
    }
    static bool seen[32]{};
    for (unsigned i = 0; elements && i < 64 && elements[i].Stream != 0xff; ++i) {
        unsigned type = elements[i].Type;
        if (type >= 32 || seen[type])
            continue;
        seen[type] = true;
        const char* name = "?";
        for (auto& entry : kD3DVertexFormats)
            if (entry.type == type)
                name = entry.name;
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx", "D3D9 game vertex type %s (usage %u)", name,
                        unsigned(elements[i].Usage));
    }
}
// Set when DXVK could not rebuild the swap chain in Reset. DXVK's TestCooperativeLevel
// always reports D3D_OK, so the game would keep drawing on the half-reset device and
// crash (null dereference, Mali reports); until a Reset succeeds the device reads as
// lost and needing a reset, which the game handles as on Windows.
bool deviceResetPending = false;
void* getGameCoreHandle() {
    static void* s_core_handle = nullptr;
    if (!s_core_handle) {
        s_core_handle = dlopen("libgame_core.so", RTLD_NOLOAD);
        if (!s_core_handle)
            s_core_handle = dlopen("libgame_core.so", RTLD_NOW | RTLD_GLOBAL);
        if (s_core_handle) {
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx",
                            "Loaded libgame_core.so successfully with RTLD_GLOBAL");
        }
    }
    return s_core_handle;
}
void* getGraphicsCacheHandle() {
    static void* s_handle = nullptr;
    static bool s_attempted = false;
    if (!s_attempted) {
        s_attempted = true;
        s_handle = dlopen("libgraphics_cache.so", RTLD_NOLOAD);
        if (!s_handle)
            s_handle = dlopen("libgraphics_cache.so", RTLD_NOW | RTLD_GLOBAL);
        if (s_handle) {
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx",
                            "Loaded libgraphics_cache.so successfully with RTLD_GLOBAL");
        } else {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "haldx",
                            "dlopen libgraphics_cache.so: %s (cached failure)", dlerror());
        }
    }
    return s_handle;
}
void* resolveGraphicsCacheSymbol(const char* name) {
    void* h_core = getGameCoreHandle();
    void* sym = h_core ? dlsym(h_core, name) : nullptr;
    if (!sym) {
        void* h_gfx = getGraphicsCacheHandle();
        sym = h_gfx ? dlsym(h_gfx, name) : nullptr;
    }
    if (!sym)
        sym = dlsym(RTLD_DEFAULT, name);
    return sym;
}

uint32_t dispatchGuestD3D9(uint32_t token, const uint32_t* args, uint32_t* argumentCount) {
    uint32_t kind = (token - methodBase) / 4096, method = ((token - methodBase) % 4096) / 16;
    if (kind == 2) {
        if (s_stateBlockRecording.load(std::memory_order_relaxed) == 0 &&
            s_fast_d3d9_filter.filter(method, args, argumentCount)) {
            return D3D_OK;
        }
    }
    Object* entry = findObject(args[0]);
    if (!entry || static_cast<uint32_t>(entry->kind) != kind) {
        NFS_RUNTIME_LOG(
            ANDROID_LOG_ERROR, "haldx",
            "Invalid D3D9 COM call object=%08x token=%08x kind=%u method=%u actualKind=%u", args[0],
            token, kind, method, entry ? static_cast<uint32_t>(entry->kind) : 0);
        // D3D9 refcounts can outlive our guest wrapper (state blocks are
        // invalidated by Reset, surfaces are kept by parents). A stale
        // Release/AddRef must not stop the whole guest.
        if (method == 1 || method == 2)
            return 0;
        throw std::runtime_error("Invalid guest D3D9 COM object");
    }
    auto object = entry->native;
    // Android may replace ANativeWindow after backgrounding, even at the same
    // pointer address. Override the destination with this surface generation so
    // DXVK recreates its presenter while keeping the game's device/resources.
    if ((kind == 2 && method == 17) || (kind == 13 && method == 3)) {
        *argumentCount = kind == 2 ? 5 : 6;
        auto window = dxvkAndroidGetWindowHandle();
        if (!window || deviceResetPending)
            return D3DERR_DEVICELOST;
        static void (*s_cam_restore)(void*) = nullptr;
        if (!s_cam_restore)
            s_cam_restore = reinterpret_cast<void (*)(void*)>(
                resolveGraphicsCacheSymbol("nfs_camera_stick_restore_frame"));
        if (s_cam_restore)
            s_cam_restore(guestBase);
        static void (*s_telemetry_present)(uint64_t) = nullptr;
        if (!s_telemetry_present)
            s_telemetry_present = reinterpret_cast<void (*)(uint64_t)>(
                resolveGraphicsCacheSymbol("nfs_telemetry_record_present"));
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        uint64_t now_ns = (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
        if (s_telemetry_present) {
            s_telemetry_present(now_ns);
        }
        static uint64_t s_last_present_ns = 0;
        if (s_last_present_ns > 0 && now_ns > s_last_present_ns) {
            uint64_t frame_dur_ns = now_ns - s_last_present_ns;
            static void (*s_metrics_record)(uint64_t) = nullptr;
            if (!s_metrics_record)
                s_metrics_record = reinterpret_cast<void (*)(uint64_t)>(
                    resolveGraphicsCacheSymbol("nfs_metrics_record_frame"));
            if (s_metrics_record)
                s_metrics_record(frame_dur_ns);
        }
        s_last_present_ns = now_ns;
        haldxD3D9PlatformContrastPostFrame(guestBase);

        auto source = static_cast<const RECT*>(pointer(args[1])),
             destination = static_cast<const RECT*>(pointer(args[2]));
        auto dirty = static_cast<const RGNDATA*>(pointer(args[4]));
        // Keep the game's back buffer at its own aspect and letterbox it into
        // a window of another aspect (DXVK clears the bars with black). A
        // window matching the back buffer keeps the direct full-window blit.
        RECT letterbox{};
        if (!source && !destination) {
            const uint32_t winW = s_windowWidth.load(), winH = s_windowHeight.load();
            const uint32_t bbW = s_backBufferWidth.load(), bbH = s_backBufferHeight.load();
            if (winW && winH && bbW && bbH && uint64_t(winW) * bbH != uint64_t(winH) * bbW) {
                if (uint64_t(winW) * bbH > uint64_t(winH) * bbW) {
                    uint32_t dstW = uint32_t((uint64_t(winH) * bbW + bbH / 2u) / bbH);
                    if (!dstW || dstW > winW)
                        dstW = winW;
                    letterbox.left = int32_t((winW - dstW) / 2u);
                    letterbox.right = letterbox.left + int32_t(dstW);
                    letterbox.top = 0;
                    letterbox.bottom = int32_t(winH);
                } else {
                    uint32_t dstH = uint32_t((uint64_t(winW) * bbH + bbW / 2u) / bbW);
                    if (!dstH || dstH > winH)
                        dstH = winH;
                    letterbox.top = int32_t((winH - dstH) / 2u);
                    letterbox.bottom = letterbox.top + int32_t(dstH);
                    letterbox.left = 0;
                    letterbox.right = int32_t(winW);
                }
                destination = &letterbox;
            }
        }
        const char* rend = std::getenv("HALDX_RENDERER");
        bool isGl =
            rend && (std::strcmp(rend, "opengl") == 0 || std::strcmp(rend, "opengl_es") == 0);
        if (isGl) {
            static auto s_native_present =
                reinterpret_cast<int (*)()>(resolveGraphicsCacheSymbol("nfs_native_gles_present"));
            if (s_native_present && s_native_present() == 0) {
                return D3D_OK;
            }
        } else {
            static auto s_native_vk_present =
                reinterpret_cast<int (*)()>(resolveGraphicsCacheSymbol("nfs_native_vk_present"));
            if (s_native_vk_present && s_native_vk_present() == 0) {
                return D3D_OK;
            }
            static auto s_native_present =
                reinterpret_cast<int (*)()>(resolveGraphicsCacheSymbol("nfs_native_gles_present"));
            if (s_native_present && s_native_present() == 0) {
                return D3D_OK;
            }
        }
        runD3D9PostProcess(kind == 2 ? static_cast<IDirect3DDevice9*>(object) : s_primaryDevice);
        return kind == 2 ? static_cast<IDirect3DDevice9*>(object)->Present(source, destination,
                                                                           window, dirty)
                         : static_cast<IDirect3DSwapChain9*>(object)->Present(
                               source, destination, window, dirty, args[5]);
    }
    // Log the first calls of each method; tokens span 0x7e000000..0x7e00ffff.
    static uint8_t methodCalls[4096];
    auto& calls = methodCalls[((token - methodBase) / 16) & 4095];
    if (calls < 3 && ++calls)
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx", "D3D9 COM kind=%u method=%u", kind, method);
    // Counts belong to the guest COM wrapper. DXVK texture subresources
    // delegate AddRef/Release to their parent texture, so native counts can
    // include ownership through a different guest object. Returning them made
    // the game's release-until-zero loop call an already freed surface wrapper.
    if (method == 1) {
        *argumentCount = 1;
        object->AddRef();
        return ++entry->references;
    }
    if (method == 2) {
        *argumentCount = 1;
        // Some games' detail rebuild releases the cube parent after every
        // GetCubeMapSurface call, although only the first Release owns the
        // parent handle. DXVK cube faces delegate AddRef/Release to the base
        // cube, so each extra Release consumes a native reference taken by a
        // face. Forward those Releases while the acquired faces keep the
        // parent alive, but as soon as any native Release returns zero the DXVK
        // object (and every embedded/delegating child) is gone: retire the
        // whole family immediately instead of releasing freed storage later.
        if (!entry->references && !entry->children)
            throw std::runtime_error("D3D9 COM Release without owned reference");
        auto nativeReferences = object->Release();
        uint32_t references = entry->references ? --entry->references : 0u;
        if (!nativeReferences) {
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx",
                            "D3D9 native retired object=%08x kind=%u guestRefs=%u children=%u",
                            args[0], kind, references, entry->children);
            retireDeadNativeFamily(args[0]);
            return 0;
        }
        if (kind == 5)
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx",
                            "Surface Release object=%08x guestRefs=%u nativeRefs=%u", args[0],
                            references, uint32_t(nativeReferences));
        if (!references) {
            if (entry->children)
                return uint32_t(nativeReferences);
            auto parent = entry->parent;
            retireGuestObject(args[0]);
            if (parent) {
                auto owner = objects.find(parent);
                if (owner != objects.end() && !--owner->second.children &&
                    !owner->second.references)
                    retireGuestObject(parent);
            }
        }
        return references;
    }
    if (method == 0) {
        *argumentCount = 3;
        IUnknown* result = nullptr;
        HRESULT status = object->QueryInterface(*static_cast<const GUID*>(pointer(args[1])),
                                                reinterpret_cast<void**>(&result));
        if (SUCCEEDED(status))
            write(args[2], wrap(result, entry->kind));
        else
            write(args[2], 0);
        return status;
    }
    if (kind == 1) {
        auto d3d = static_cast<IDirect3D9*>(object);
        switch (method) {
        case 3:
            *argumentCount = 2;
            return D3DERR_NOTAVAILABLE;
        case 4:
            *argumentCount = 1;
            return d3d->GetAdapterCount();
        case 5:
            *argumentCount = 4;
            return d3d->GetAdapterIdentifier(
                args[1], args[2], static_cast<D3DADAPTER_IDENTIFIER9*>(pointer(args[3])));
        case 6:
            *argumentCount = 3;
            return d3d->GetAdapterModeCount(args[1], static_cast<D3DFORMAT>(args[2]));
        case 7:
            *argumentCount = 5;
            return d3d->EnumAdapterModes(args[1], static_cast<D3DFORMAT>(args[2]), args[3],
                                         static_cast<D3DDISPLAYMODE*>(pointer(args[4])));
        case 8:
            *argumentCount = 3;
            return d3d->GetAdapterDisplayMode(args[1],
                                              static_cast<D3DDISPLAYMODE*>(pointer(args[2])));
        case 9:
            *argumentCount = 6;
            return d3d->CheckDeviceType(args[1], static_cast<D3DDEVTYPE>(args[2]),
                                        static_cast<D3DFORMAT>(args[3]),
                                        static_cast<D3DFORMAT>(args[4]), args[5]);
        case 10: {
            *argumentCount = 7;
            auto format = static_cast<D3DFORMAT>(args[6]);
            auto type = static_cast<D3DRESOURCETYPE>(args[5]);
            HRESULT status =
                d3d->CheckDeviceFormat(args[1], static_cast<D3DDEVTYPE>(args[2]),
                                       static_cast<D3DFORMAT>(args[3]), args[4], type, format);
            if (FAILED(status) && compressedFormat(format) &&
                !(args[4] & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) &&
                (type == D3DRTYPE_TEXTURE || type == D3DRTYPE_CUBETEXTURE ||
                 type == D3DRTYPE_SURFACE))
                status = d3d->CheckDeviceFormat(args[1], static_cast<D3DDEVTYPE>(args[2]),
                                                static_cast<D3DFORMAT>(args[3]), args[4], type,
                                                D3DFMT_A8B8G8R8);
            {
                static std::set<uint64_t> seen;
                uint64_t key =
                    (uint64_t(args[4]) << 32) ^ (uint64_t(args[5]) << 16) ^ uint64_t(args[6]);
                if (seen.insert(key).second)
                    NFS_RUNTIME_LOG(
                        ANDROID_LOG_INFO, "haldx",
                        "D3D9 CheckDeviceFormat format=%u type=%u usage=%08x status=%08x", args[6],
                        args[5], args[4], uint32_t(status));
            }
            return status;
        }
        case 11:
            *argumentCount = 7;
            if (pointer(args[6]))
                *static_cast<DWORD*>(pointer(args[6])) = 0;
            return D3DERR_NOTAVAILABLE;
        case 12:
            *argumentCount = 6;
            return d3d->CheckDepthStencilMatch(
                args[1], static_cast<D3DDEVTYPE>(args[2]), static_cast<D3DFORMAT>(args[3]),
                static_cast<D3DFORMAT>(args[4]), static_cast<D3DFORMAT>(args[5]));
        case 13:
            *argumentCount = 5;
            return d3d->CheckDeviceFormatConversion(args[1], static_cast<D3DDEVTYPE>(args[2]),
                                                    static_cast<D3DFORMAT>(args[3]),
                                                    static_cast<D3DFORMAT>(args[4]));
        case 14:
            *argumentCount = 4;
            return d3d->GetDeviceCaps(args[1], static_cast<D3DDEVTYPE>(args[2]),
                                      static_cast<D3DCAPS9*>(pointer(args[3])));
        case 15:
            *argumentCount = 2;
            return d3d->GetAdapterMonitor(args[1]) ? 0xf0000300 : 0;
        case 16: {
            *argumentCount = 7;
            auto p = static_cast<const uint32_t*>(pointer(args[5]));
            if (!p || !args[6])
                return D3DERR_INVALIDCALL;
            if (!hostWindow.load())
                throw std::runtime_error("D3D9 CreateDevice requires a host surface");
            surfaceRequested = true;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!surfaceAvailable) {
                if (std::chrono::steady_clock::now() > deadline)
                    throw std::runtime_error("Host surface handover timed out");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            auto window = dxvkAndroidGetWindowHandle();
            if (!window)
                return D3DERR_DEVICELOST;
            uint32_t targetW = s_targetRenderWidth.load(), targetH = s_targetRenderHeight.load();
            D3DPRESENT_PARAMETERS parameters{};
            parameters.BackBufferWidth = (targetW > 0) ? targetW : p[0];
            parameters.BackBufferHeight = (targetH > 0) ? targetH : p[1];
            parameters.BackBufferFormat = static_cast<D3DFORMAT>(p[2]);
            parameters.BackBufferCount = hostBackBufferCount(p[3]);
            parameters.MultiSampleType = effectiveMultiSampleType(p[4]);
            parameters.MultiSampleQuality = effectiveMultiSampleQuality(p[5]);
            parameters.SwapEffect = static_cast<D3DSWAPEFFECT>(p[6]);
            parameters.hDeviceWindow = window;
            parameters.Windowed = haldxD3D9PlatformWindowed();
            parameters.FullScreen_RefreshRateInHz = haldxD3D9PlatformRefreshRate(p[12]);
            parameters.EnableAutoDepthStencil = p[9];
            parameters.AutoDepthStencilFormat = static_cast<D3DFORMAT>(p[10]);
            parameters.Flags = p[11];
            parameters.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
            IDirect3DDevice9* device = nullptr;
            HRESULT status = d3d->CreateDevice(args[1], static_cast<D3DDEVTYPE>(args[2]), window,
                                               args[4], &parameters, &device);
            if (FAILED(status)) {
                // Device creation fallback for PowerVR GE8322 / low-end mobile Vulkan
                // implementations: Fall back to 16-bit depth buffer (D3DFMT_D16) and disable
                // multisampling
                D3DPRESENT_PARAMETERS fallback = parameters;
                fallback.AutoDepthStencilFormat = D3DFMT_D16;
                fallback.MultiSampleType = D3DMULTISAMPLE_NONE;
                fallback.MultiSampleQuality = 0;
                HRESULT fbStatus = d3d->CreateDevice(args[1], static_cast<D3DDEVTYPE>(args[2]),
                                                     window, args[4], &fallback, &device);
                if (SUCCEEDED(fbStatus)) {
                    status = fbStatus;
                    parameters = fallback;
                    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx",
                                    "D3D9 CreateDevice succeeded with D16 depth fallback");
                }
            }
            NFS_RUNTIME_LOG(
                ANDROID_LOG_INFO, "haldx",
                "D3D9 backbuffer %ux%u (guest requested %ux%u) CreateDevice result=%08x",
                parameters.BackBufferWidth, parameters.BackBufferHeight, p[0], p[1],
                uint32_t(status));
            // Without a device the game carries on and faults later in its own
            // code (PowerVR GE8322 reports): after its retry also fails, stop
            // here with the reason instead.
            static unsigned failures = 0;
            failures = FAILED(status) ? failures + 1 : 0;
            if (FAILED(status) && failures < 2)
                return status;
            if (FAILED(status))
                throw std::runtime_error(
                    "The GPU could not create the graphics device (" +
                    std::string(s_is_native_gles ? "OpenGL ES" : "Vulkan") + ", CreateDevice " +
                    std::to_string(uint32_t(status)) +
                    "). Use \"Check driver\" in the launcher to see what is missing.");
            s_backBufferWidth = parameters.BackBufferWidth;
            s_backBufferHeight = parameters.BackBufferHeight;
            s_primaryDevice = device;
            write(args[6], wrap(device, Kind::Device));
            return status;
        }
        }
    }
    if (kind == 2) {
        auto device = static_cast<IDirect3DDevice9*>(object);
        haldxD3D9PlatformDeviceActive(device);
        switch (method) {
        case 9: {
            *argumentCount = 2;
            D3DDEVICE_CREATION_PARAMETERS p{};
            HRESULT status = device->GetCreationParameters(&p);
            if (SUCCEEDED(status)) {
                write(args[1], p.AdapterOrdinal);
                write(args[1] + 4, p.DeviceType);
                write(args[1] + 8, 0xf0000301);
                write(args[1] + 12, p.BehaviorFlags);
            }
            return status;
        }
        case 13: {
            *argumentCount = 3;
            auto p = presentation(args[1]);
            IDirect3DSwapChain9* result = nullptr;
            HRESULT status = device->CreateAdditionalSwapChain(&p, &result);
            write(args[2], SUCCEEDED(status) ? wrap(result, Kind::SwapChain) : 0);
            return status;
        }
        case 16: {
            *argumentCount = 2;
            auto p = presentation(args[1]);
            HRESULT status = D3DERR_DEVICELOST;
            s_fast_d3d9_filter.forget();
            forgetTransformCache();
            static auto s_filter_forget =
                reinterpret_cast<void (*)()>(dlsym(RTLD_DEFAULT, "nfs_d3d9_filter_forget_shadow"));
            if (s_filter_forget)
                s_filter_forget();
            static auto s_rs_reset =
                reinterpret_cast<void (*)()>(dlsym(RTLD_DEFAULT, "nfs_rain_splatter_reset"));
            if (s_rs_reset)
                s_rs_reset();
            resetPostFxResources();
            status = device->Reset(&p);
            bool resetApplied = SUCCEEDED(status);
            if (status == D3DERR_INVALIDCALL) {
                unsigned textures = 0, cubes = 0, surfaces = 0, others = 0, losables = 0,
                         logged = 0;
                for (const auto& item : objects) {
                    switch (item.second.kind) {
                    case Kind::Texture:
                        ++textures;
                        break;
                    case Kind::Cube:
                        ++cubes;
                        break;
                    case Kind::Surface:
                        ++surfaces;
                        break;
                    default:
                        ++others;
                        break;
                    }
                    if (item.second.losable) {
                        ++losables;
                        if (logged++ < 8)
                            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "haldx",
                                            "D3D9 alive losable kind=%u address=%08x guestRefs=%u",
                                            uint32_t(item.second.kind), item.first,
                                            item.second.references);
                    }
                }
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "haldx",
                                "D3D9 Reset failed: alive textures=%u cubes=%u surfaces=%u "
                                "others=%u losables=%u",
                                textures, cubes, surfaces, others, losables);
                // The initial depth descriptor is AddRef'd manually; release
                // that extra reference and retry once so the device can reset.
                if (g_retainedDepthAddress) {
                    auto depth = objects.find(g_retainedDepthAddress);
                    if (depth != objects.end() && depth->second.references > 1) {
                        depth->second.native->Release();
                        --depth->second.references;
                        NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "haldx",
                                        "D3D9 released retained depth %08x before Reset",
                                        g_retainedDepthAddress);
                        status = device->Reset(&p);
                        resetApplied = SUCCEEDED(status);
                    }
                    g_retainedDepthAddress = 0;
                }
                if (status == D3DERR_INVALIDCALL) {
                    // Still a game-owned losable resource: keep the current
                    // swapchain instead of letting the game retry forever.
                    status = D3D_OK;
                }
            }
            if (resetApplied) {
                s_backBufferWidth = p.BackBufferWidth;
                s_backBufferHeight = p.BackBufferHeight;
            }
            deviceResetPending = (status == D3DERR_DEVICELOST);
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx", "D3D9 Reset backbuffer %ux%u result=%08x",
                            p.BackBufferWidth, p.BackBufferHeight, uint32_t(status));
            return status;
        }
        case 23: {
            *argumentCount = 9;
            if (args[8])
                throw std::runtime_error("Shared texture handle pending");
            if (!args[7])
                return D3DERR_INVALIDCALL;
            auto original = static_cast<D3DFORMAT>(args[5]),
                 format = nativeTextureFormat(device, original, args[4], D3DRTYPE_TEXTURE);
            IDirect3DTexture9* texture = nullptr;
            HRESULT status =
                device->CreateTexture(args[1], args[2], args[3], args[4], format,
                                      static_cast<D3DPOOL>(args[6]), &texture, nullptr);
            uint32_t address = SUCCEEDED(status) ? wrap(texture, Kind::Texture) : 0;
            {
                static std::set<uint64_t> seen;
                uint64_t key =
                    (uint64_t(args[5]) << 32) ^ (uint64_t(args[1]) << 16) ^ uint64_t(args[2]);
                if (seen.insert(key).second) {
                    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx",
                                    "D3D9 CreateTexture %ux%u levels=%u usage=%08x format=%u "
                                    "pool=%u status=%08x address=%08x",
                                    args[1], args[2], args[3], args[4], args[5], args[6],
                                    uint32_t(status), address);
                }
            }
            if (address) {
                objects.at(address).losable =
                    (args[6] == 0) || (args[4] & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL));
            }
            if (address && format != original) {
                objects.at(address).compressed.texture = std::make_shared<CompressedTexture>(
                    original, args[1], args[2], texture->GetLevelCount(), 1);
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx",
                                "CPU DXT fallback texture %ux%u format=%u", args[1], args[2],
                                original);
            }
            write(args[7], address);
            return status;
        }
        case 25: {
            *argumentCount = 8;
            if (args[7])
                throw std::runtime_error("Shared cube handle pending");
            if (!args[6])
                return D3DERR_INVALIDCALL;
            auto original = static_cast<D3DFORMAT>(args[4]),
                 format = nativeTextureFormat(device, original, args[3], D3DRTYPE_CUBETEXTURE);
            IDirect3DCubeTexture9* texture = nullptr;
            HRESULT status =
                device->CreateCubeTexture(args[1], args[2], args[3], format,
                                          static_cast<D3DPOOL>(args[5]), &texture, nullptr);
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "haldx",
                            "D3D9 CreateCubeTexture edge=%u levels=%u usage=%08x format=%u "
                            "nativeFormat=%u pool=%u status=%08x output=%08x",
                            args[1], args[2], args[3], unsigned(original), unsigned(format),
                            args[5], uint32_t(status), args[6]);
            uint32_t address = SUCCEEDED(status) ? wrap(texture, Kind::Cube) : 0;
            if (address) {
                objects.at(address).losable =
                    (args[5] == 0) || (args[3] & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL));
            }
            if (address && format != original)
                objects.at(address).compressed.texture = std::make_shared<CompressedTexture>(
                    original, args[1], args[1], texture->GetLevelCount(), 6);
            write(args[6], address);
            return status;
        }
#include "d3d9_device_methods.inc"
        }
    }
    if (kind == 3) {
        auto texture = static_cast<IDirect3DTexture9*>(object);
        if (method == 17) {
            *argumentCount = 3;
            auto desc = static_cast<D3DSURFACE_DESC*>(pointer(args[2]));
            HRESULT status = texture->GetLevelDesc(args[1], desc);
            if (SUCCEEDED(status))
                describeOriginal(args[0], desc);
            return status;
        }
        if (method == 18) {
            *argumentCount = 3;
            IDirect3DSurface9* surface = nullptr;
            HRESULT status = texture->GetSurfaceLevel(args[1], &surface);
            uint32_t address = SUCCEEDED(status) ? wrap(surface, Kind::Surface) : 0;
            if (address) {
                attachTextureSurface(args[0], address);
                auto view = compressionView(args[0]);
                view.level = args[1];
                objects.at(address).compressed = view;
            }
            write(args[2], address);
            return status;
        }
        if (method == 19) {
            *argumentCount = 5;
            return lockTexture(args[0], args[1], args[2],
                               static_cast<const RECT*>(pointer(args[3])), args[4]);
        }
        if (method == 20) {
            *argumentCount = 2;
            copyLockBack(args[0], args[1]);
            HRESULT status = texture->UnlockRect(args[1]);
            releaseLock(args[0], args[1]);
            return status;
        }
    }
    if (kind == 4) {
        auto texture = static_cast<IDirect3DCubeTexture9*>(object);
        if (method == 17) {
            *argumentCount = 3;
            auto desc = static_cast<D3DSURFACE_DESC*>(pointer(args[2]));
            HRESULT status = texture->GetLevelDesc(args[1], desc);
            if (SUCCEEDED(status))
                describeOriginal(args[0], desc);
            return status;
        }
        if (method == 18) {
            *argumentCount = 4;
            IDirect3DSurface9* surface = nullptr;
            HRESULT status = texture->GetCubeMapSurface(static_cast<D3DCUBEMAP_FACES>(args[1]),
                                                        args[2], &surface);
            uint32_t address = SUCCEEDED(status) ? wrap(surface, Kind::Surface) : 0;
            if (address) {
                attachTextureSurface(args[0], address);
                auto view = compressionView(args[0]);
                view.face = args[1];
                view.level = args[2];
                objects.at(address).compressed = view;
            }
            write(args[3], address);
            return status;
        }
        if (method == 19) {
            *argumentCount = 6;
            return lockCube(args[0], args[1], args[2], args[3],
                            static_cast<const RECT*>(pointer(args[4])), args[5]);
        }
        if (method == 20) {
            *argumentCount = 3;
            uint32_t subresource = args[1] * 32 + args[2];
            copyLockBack(args[0], subresource);
            HRESULT status = texture->UnlockRect(static_cast<D3DCUBEMAP_FACES>(args[1]), args[2]);
            releaseLock(args[0], subresource);
            return status;
        }
    }
    if (kind == 5) {
        auto surface = static_cast<IDirect3DSurface9*>(object);
        if (method == 12) {
            *argumentCount = 2;
            auto desc = static_cast<D3DSURFACE_DESC*>(pointer(args[1]));
            HRESULT status = surface->GetDesc(desc);
            if (SUCCEEDED(status))
                describeOriginal(args[0], desc);
            return status;
        }
        if (method == 13) {
            *argumentCount = 4;
            return lockSurface(args[0], args[1], static_cast<const RECT*>(pointer(args[2])),
                               args[3]);
        }
        if (method == 14) {
            *argumentCount = 1;
            copyLockBack(args[0], 0);
            HRESULT status = surface->UnlockRect();
            releaseLock(args[0], 0);
            return status;
        }
    }
    if (kind == 6 || kind == 7) {
        if (method == 11) {
            *argumentCount = 5;
            return kind == 6 ? lockBuffer<IDirect3DVertexBuffer9, D3DVERTEXBUFFER_DESC>(
                                   args[0], args[1], args[2], args[3], args[4])
                             : lockBuffer<IDirect3DIndexBuffer9, D3DINDEXBUFFER_DESC>(
                                   args[0], args[1], args[2], args[3], args[4]);
        }
        if (method == 12) {
            *argumentCount = 1;
            copyLockBack(args[0], 0);
            HRESULT status = kind == 6 ? static_cast<IDirect3DVertexBuffer9*>(object)->Unlock()
                                       : static_cast<IDirect3DIndexBuffer9*>(object)->Unlock();
            releaseLock(args[0], 0);
            return status;
        }
    }
#include "d3d9_resource_methods.inc"
    throw std::runtime_error("D3D9 guest method pending: kind=" + std::to_string(kind) +
                             " slot=" + std::to_string(method));
}
// NOLINTEND
