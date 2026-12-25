// SPDX-License-Identifier: MIT
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <haldx/port/config.h>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace haldx::port {

namespace {

std::string trim(std::string value) {
    size_t first = 0;
    while (first < value.size() && std::isspace(static_cast<unsigned char>(value[first]))) {
        ++first;
    }
    size_t last = value.size();
    while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1]))) {
        --last;
    }
    value = value.substr(first, last - first);
    if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') ||
                              (value.front() == '\'' && value.back() == '\''))) {
        value = value.substr(1, value.size() - 2);
    }
    return value;
}

std::string lowercase(std::string value) {
    for (char& character : value) {
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return value;
}

const ConfigKey* lookup(const ConfigKey* keys, std::size_t count, const std::string& name) {
    for (std::size_t i = 0; i < count; ++i) {
        if (name == keys[i].name) {
            return &keys[i];
        }
    }
    return nullptr;
}

std::string executableDirectory(const char* argv0) {
    std::string path;
#if defined(_WIN32)
    char buffer[MAX_PATH];
    const DWORD length = ::GetModuleFileNameA(nullptr, buffer, static_cast<DWORD>(sizeof(buffer)));
    if (length > 0 && length < sizeof(buffer)) {
        path.assign(buffer, static_cast<size_t>(length));
    }
#elif defined(__linux__)
    char buffer[4096];
    const ssize_t length = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length > 0) {
        path.assign(buffer, static_cast<size_t>(length));
    }
#endif
    if (path.empty() && argv0 != nullptr) {
        path = argv0;
    }
    const size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos) {
        return ".";
    }
    return path.substr(0, slash);
}

bool readable(const std::string& path) {
    std::ifstream file(path);
    return file.good();
}

std::string findConfig(const char* argv0, const ConfigOptions& options) {
    if (const char* explicitPath = std::getenv(options.explicit_environment)) {
        if (explicitPath[0] != '\0') {
            return explicitPath;
        }
    }
    const std::vector<std::string> candidates = {
        options.filename,
        executableDirectory(argv0) + "/" + options.filename,
    };
    for (const auto& candidate : candidates) {
        if (readable(candidate)) {
            return candidate;
        }
    }
    const char* home = std::getenv("HOME");
#if defined(_WIN32)
    if (home == nullptr || home[0] == '\0') {
        home = std::getenv("USERPROFILE");
    }
#endif
    if (home != nullptr && home[0] != '\0') {
        const char* xdg = std::getenv("XDG_CONFIG_HOME");
        const std::string base =
            (xdg && xdg[0] != '\0') ? std::string(xdg) : std::string(home) + "/.config";
        const std::string userConfig =
            base + "/" + options.xdg_subdirectory + "/" + options.filename;
        if (readable(userConfig)) {
            return userConfig;
        }
    }
    return {};
}

} // namespace

std::string applyConfig(const char* argv0, const ConfigKey* keys, std::size_t key_count,
                        const ConfigOptions& options) {
    if (keys == nullptr && key_count != 0) {
        return {};
    }
    std::string path = findConfig(argv0, options);
    if (path.empty()) {
        return {};
    }
    std::ifstream file(path);
    if (!file) {
        std::fprintf(stderr, "haldx: cannot read config %s\n", path.c_str());
        return {};
    }

    unsigned applied = 0;
    std::string line;
    unsigned lineNumber = 0;
    while (std::getline(file, line)) {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t comment = line.find_first_of("#;");
        if (comment != std::string::npos) {
            line.erase(comment);
        }
        line = trim(line);
        if (line.empty()) {
            continue;
        }
        const size_t equals = line.find('=');
        if (equals == std::string::npos) {
            std::fprintf(stderr, "haldx: %s:%u: expected key=value\n", path.c_str(), lineNumber);
            continue;
        }
        const std::string name = lowercase(trim(line.substr(0, equals)));
        const std::string value = trim(line.substr(equals + 1));
        const ConfigKey* key = lookup(keys, key_count, name);
        if (key == nullptr) {
            std::fprintf(stderr, "haldx: %s:%u: unknown key '%s'\n", path.c_str(), lineNumber,
                         name.c_str());
            continue;
        }
        if (std::getenv(key->environment) == nullptr) {
#if defined(_WIN32)
            if (_putenv_s(key->environment, value.c_str()) == 0) {
                ++applied;
            }
#else
            if (::setenv(key->environment, value.c_str(), 1) == 0) {
                ++applied;
            }
#endif
        }
    }
    std::fprintf(stderr, "haldx: config %s (%u keys)\n", path.c_str(), applied);
    return path;
}

} // namespace haldx::port
