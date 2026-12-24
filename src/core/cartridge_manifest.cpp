// SPDX-License-Identifier: MIT
#include "core/cartridge_manifest.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace haldx {
namespace {

namespace fs = std::filesystem;

std::string trim(std::string_view value) {
    size_t begin = 0;
    while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin])) != 0) {
        ++begin;
    }
    size_t end = value.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1])) != 0) {
        --end;
    }
    return std::string(value.substr(begin, end - begin));
}

std::string unquote(std::string value) {
    if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') ||
                              (value.front() == '\'' && value.back() == '\''))) {
        return value.substr(1, value.size() - 2);
    }
    return value;
}

haldx_status parse_manifest(const fs::path& path, CartridgeManifest& manifest, std::string& error) {
    std::ifstream input(path);
    if (!input) {
        error = "could not open cartridge manifest " + path.string();
        return HALDX_ERR_CARTRIDGE_LOAD;
    }
    manifest = CartridgeManifest{};
    manifest.present = true;
    std::string line;
    size_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        const std::string text = trim(line);
        if (text.empty() || text[0] == '#' || text[0] == ';') {
            continue;
        }
        const size_t equals = text.find('=');
        if (equals == std::string::npos) {
            error =
                "malformed cartridge manifest " + path.string() + ":" + std::to_string(line_number);
            return HALDX_ERR_CARTRIDGE_LOAD;
        }
        const std::string key = trim(std::string_view(text).substr(0, equals));
        const std::string value = unquote(trim(std::string_view(text).substr(equals + 1)));
        if (key == "id") {
            manifest.id = value;
        } else if (key == "name") {
            manifest.name = value;
        } else if (key == "version") {
            manifest.version = value;
        } else if (key == "library") {
            manifest.library = value;
        } else if (key == "assets") {
            manifest.assets = value;
        }
    }
    if (manifest.library.empty()) {
        error = "cartridge manifest " + path.string() + " is missing 'library'";
        return HALDX_ERR_CARTRIDGE_LOAD;
    }
    return HALDX_OK;
}

fs::path platform_library_extension() {
#if defined(_WIN32)
    return ".dll";
#elif defined(__APPLE__)
    return ".dylib";
#else
    return ".so";
#endif
}

bool find_library(const fs::path& requested, fs::path& resolved) {
    std::error_code ec;
    if (fs::is_regular_file(requested, ec)) {
        resolved = requested;
        return true;
    }
    if (requested.has_extension()) {
        return false;
    }
    const fs::path directory = requested.parent_path();
    const std::string base = requested.filename().string();
    const fs::path extension = platform_library_extension();
    for (const fs::path& candidate : {directory / (base + extension.string()),
                                      directory / ("lib" + base + extension.string())}) {
        if (fs::is_regular_file(candidate, ec)) {
            resolved = candidate;
            return true;
        }
    }
    return false;
}

} // namespace

haldx_status resolve_cartridge(std::string_view input, std::string& library_path,
                               CartridgeManifest& manifest, std::string& error) {
    manifest = CartridgeManifest{};
    library_path.clear();
    if (input.empty()) {
        error = "empty cartridge path";
        return HALDX_ERR_INVALID_ARGUMENT;
    }

    const fs::path requested{std::string(input)};
    std::error_code ec;
    fs::path manifest_path;
    if (fs::is_directory(requested, ec)) {
        manifest_path = requested / "haldx.cartridge";
        if (!fs::is_regular_file(manifest_path, ec)) {
            error = "cartridge manifest not found at " + manifest_path.string();
            return HALDX_ERR_CARTRIDGE_LOAD;
        }
    } else if (fs::is_regular_file(requested, ec) && requested.filename() == "haldx.cartridge") {
        manifest_path = requested;
    } else {
        library_path = requested.string();
        return HALDX_OK;
    }

    const haldx_status parsed = parse_manifest(manifest_path, manifest, error);
    if (parsed != HALDX_OK) {
        return parsed;
    }

    const fs::path manifest_dir = manifest_path.parent_path();
    fs::path requested_library(manifest.library);
    if (requested_library.is_relative()) {
        requested_library = manifest_dir / requested_library;
    }
    fs::path resolved_library;
    if (!find_library(requested_library, resolved_library)) {
        error = "cartridge library not found: " + requested_library.string();
        return HALDX_ERR_CARTRIDGE_LOAD;
    }
    library_path = resolved_library.lexically_normal().string();

    if (!manifest.assets.empty()) {
        fs::path assets(manifest.assets);
        if (assets.is_relative()) {
            assets = manifest_dir / assets;
        }
        manifest.assets = assets.lexically_normal().string();
    }
    return HALDX_OK;
}

} // namespace haldx
