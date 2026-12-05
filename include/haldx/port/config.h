// SPDX-License-Identifier: MIT
#ifndef HALDX_PORT_CONFIG_H
#define HALDX_PORT_CONFIG_H

#include <cstddef>
#include <string>

namespace haldx::port {

// Maps a configuration key onto the environment variable already understood by
// the cartridge runtime. Real environment variables keep precedence.
struct ConfigKey {
    const char* name;
    const char* environment;
};

struct ConfigOptions {
    // Environment variable that forces an explicit configuration file.
    const char* explicit_environment = "HALD_X_CONFIG";
    // File name looked up in the current directory and next to the binary.
    const char* filename = "player.conf";
    // Directory under $XDG_CONFIG_HOME (or ~/.config) holding player.conf.
    const char* xdg_subdirectory = "haldx";
};

// Applies the first configuration file found to the process environment and
// returns its path, or an empty string when no file exists.
std::string applyConfig(const char* argv0, const ConfigKey* keys, std::size_t key_count,
                        const ConfigOptions& options = {});

} // namespace haldx::port
#endif /* HALDX_PORT_CONFIG_H */
