// SPDX-License-Identifier: MIT
#ifndef HALDX_CORE_CARTRIDGE_MANIFEST_H
#define HALDX_CORE_CARTRIDGE_MANIFEST_H

#include "haldx/hal.h"

#include <string>
#include <string_view>

namespace haldx {

struct CartridgeManifest {
    bool present = false;
    std::string id;
    std::string name;
    std::string version;
    std::string library;
    std::string assets;
    std::string executable;
};

/* Resolves a cartridge specification to a shared-library path.
 *
 * Accepted forms:
 *   - path to a shared library;
 *   - path to a directory containing haldx.cartridge;
 *   - path to a haldx.cartridge manifest file.
 *
 * For a manifest, `library` is resolved relative to the manifest directory,
 * `assets` is resolved relative to the manifest directory when present, and
 * `id` is returned for post-load descriptor validation. */
haldx_status resolve_cartridge(std::string_view input, std::string& library_path,
                               CartridgeManifest& manifest, std::string& error);

/* Finds a cartridge project for a game executable using HALDX_CARTRIDGE_PATH
 * (platform-separated directories) and HALDX_CARTRIDGE (one project path).
 * A project matches when its manifest `executable` matches the executable
 * filename. Sets cartridge_input to the project directory and game_root to
 * the executable's parent directory. */
haldx_status find_cartridge_for_executable(std::string_view executable_path,
                                           std::string& cartridge_input, std::string& game_root,
                                           std::string& error);

} // namespace haldx

#endif // HALDX_CORE_CARTRIDGE_MANIFEST_H
