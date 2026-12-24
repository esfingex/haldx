// SPDX-License-Identifier: MIT
#include "core/cartridge_manifest.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <vector>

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
        } else if (key == "executable") {
            manifest.executable = value;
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
    const std::string filename = requested.filename().string();
    const bool shared_library =
        filename.size() > 3 &&
        (filename.ends_with(".so") || filename.ends_with(".dll") || filename.ends_with(".dylib"));
    if (fs::is_regular_file(requested, ec) && filename != "haldx.cartridge" && !shared_library) {
        std::string project;
        std::string discovered_root;
        const haldx_status found =
            find_cartridge_for_executable(input, project, discovered_root, error);
        if (found != HALDX_OK) {
            return found;
        }
        const haldx_status resolved = resolve_cartridge(project, library_path, manifest, error);
        if (resolved != HALDX_OK) {
            return resolved;
        }
        manifest.assets = discovered_root;
        return HALDX_OK;
    }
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

namespace {

std::string lowercase(std::string value) {
    for (char& c : value) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

void add_search_root(std::vector<fs::path>& roots, const std::string& text) {
    if (text.empty()) {
        return;
    }
#if defined(_WIN32)
    constexpr char separator = ';';
#else
    constexpr char separator = ':';
#endif
    size_t begin = 0;
    while (begin <= text.size()) {
        const size_t end = text.find(separator, begin);
        const std::string entry =
            text.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
        if (!entry.empty()) {
            roots.emplace_back(entry);
        }
        if (end == std::string::npos) {
            break;
        }
        begin = end + 1;
    }
}

haldx_status try_project(const fs::path& project, const std::string& executable_name,
                         std::string& cartridge_input, std::string& game_root, std::string& error,
                         bool& matched) {
    matched = false;
    const fs::path manifest_path = project / "haldx.cartridge";
    std::error_code ec;
    if (!fs::is_regular_file(manifest_path, ec)) {
        return HALDX_OK;
    }
    CartridgeManifest manifest;
    const haldx_status status = parse_manifest(manifest_path, manifest, error);
    if (status != HALDX_OK) {
        return status;
    }
    if (manifest.executable.empty() ||
        lowercase(fs::path(manifest.executable).filename().string()) !=
            lowercase(executable_name)) {
        return HALDX_OK;
    }
    matched = true;
    cartridge_input = project.string();
    game_root = fs::path(manifest_path).parent_path().string();
    (void)game_root;
    return HALDX_OK;
}

} // namespace

haldx_status find_cartridge_for_executable(std::string_view executable_path,
                                           std::string& cartridge_input, std::string& game_root,
                                           std::string& error) {
    cartridge_input.clear();
    game_root.clear();
    const fs::path exe_path{std::string(executable_path)};
    std::error_code ec;
    if (!fs::is_regular_file(exe_path, ec)) {
        error = "game executable not found: " + exe_path.string();
        return HALDX_ERR_CARTRIDGE_LOAD;
    }
    const std::string executable_name = exe_path.filename().string();
    std::vector<fs::path> roots;
    if (const char* single = std::getenv("HALDX_CARTRIDGE"); single != nullptr) {
        add_search_root(roots, single);
    }
    if (const char* path = std::getenv("HALDX_CARTRIDGE_PATH"); path != nullptr) {
        add_search_root(roots, path);
    }
    roots.push_back(fs::current_path(ec));

    for (const fs::path& root : roots) {
        bool matched = false;
        const haldx_status direct =
            try_project(root, executable_name, cartridge_input, game_root, error, matched);
        if (direct != HALDX_OK) {
            return direct;
        }
        if (matched) {
            game_root = exe_path.parent_path().string();
            return HALDX_OK;
        }
        if (fs::is_directory(root, ec)) {
            for (const fs::directory_entry& entry : fs::directory_iterator(root, ec)) {
                if (ec || !entry.is_directory(ec)) {
                    continue;
                }
                const haldx_status status = try_project(entry.path(), executable_name,
                                                        cartridge_input, game_root, error, matched);
                if (status != HALDX_OK) {
                    return status;
                }
                if (matched) {
                    game_root = exe_path.parent_path().string();
                    return HALDX_OK;
                }
            }
        }
    }
    error = "no cartridge project matches " + executable_name +
            " (set HALDX_CARTRIDGE_PATH or pass --project)";
    return HALDX_ERR_CARTRIDGE_LOAD;
}

} // namespace haldx
