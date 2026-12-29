// SPDX-License-Identifier: MIT
#ifndef HALDX_RUNTIME_GAME_PROFILE_H
#define HALDX_RUNTIME_GAME_PROFILE_H

// Standard GameProfile seam between the generic haldx runtime/HLE and a
// concrete cartridge. The cartridge fills this once before booting the guest;
// generic HLE modules read facts and policy hooks from here instead of
// hardcoding game paths, executable names, registry quirks or module lists.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace haldx::runtime {

struct GameModuleSpec {
    std::string name;
    uint32_t base = 0;
    uint32_t preferred_base = 0;
    uint32_t image_size = 0;
};

struct GameProfile {
    // Guest-visible Windows paths and names.
    std::string guest_root = "C:\\game";
    std::string guest_root_lower = "c:/game";
    std::string guest_executable = "C:\\game\\game.exe";
    std::string executable_name = "GAME.EXE";
    std::string executable_name_lower = "game.exe";
    std::string command_line = R"("C:\game\game.exe")";
    std::string guest_environment_path = "C:\\game";
    std::string persisted_registry_file = "registry.dat";

    // Host-side game data root (set by the cartridge/runtime).
    std::string host_game_root;

    // PE image facts used by generic HLE and PE loaders.
    uint32_t image_base = 0;
    uint32_t image_size = 0;
    uint32_t entry_rva = 0;
    uint32_t pointer_xor = 0;

    // Extra lifted modules next to the main executable (e.g. a LAN server DLL).
    std::vector<GameModuleSpec> modules;

    void* user = nullptr;

    // Optional policy hooks. nullptr means the generic default applies.
    bool (*map_guest_path)(void* user, const std::string& normalized_guest,
                           std::string& mapped) = nullptr;
    bool (*resolve_host_path)(void* user, const std::string& relative_lower,
                              std::string& host_path) = nullptr;
    bool (*is_disc_check_switch)(void* user, const std::string& host_path) = nullptr;
    bool (*is_expected_missing_path)(void* user, const std::string& relative_lower) = nullptr;
    bool (*skip_file)(void* user, const std::string& requested_lower) = nullptr;
    void (*observe_file_read)(void* user, uint32_t handle, const std::string& probe_path,
                              uint64_t offset, size_t count) = nullptr;
    // Optional timing hook for HLE file operations: op 0=open/resolve, 1=read,
    // 2=write; bytes is the transferred count for read/write and ns the host
    // time spent in the operation.
    void (*observe_file_io)(void* user, int op, const std::string& path, uint64_t bytes,
                            uint64_t ns) = nullptr;
    void (*clamp_registry_write)(void* user, const std::string& lower_name,
                                 std::vector<uint8_t>& bytes) = nullptr;
    bool (*persist_registry)(void* user, const std::string& lower_name) = nullptr;
    void (*apply_extra_options)(void* user, const std::string& host_game_root) = nullptr;
    void (*tune_worker_thread)(void* user, bool timer) = nullptr;
};

inline GameProfile& gameProfile() {
    static GameProfile profile;
    return profile;
}

inline void resetGameProfile() {
    gameProfile() = GameProfile{};
}

} // namespace haldx::runtime
#endif /* HALDX_RUNTIME_GAME_PROFILE_H */
