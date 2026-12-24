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

} // namespace haldx

#endif // HALDX_CORE_CARTRIDGE_MANIFEST_H
