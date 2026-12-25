// SPDX-License-Identifier: MIT
// applyConfig() must keep the documented search order, environment precedence
// and value syntax stable: it is the only settings entry point for cartridges.
#include "haldx/port/config.h"
#include "test_util.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

struct TempDirectory {
    std::filesystem::path path;
    ~TempDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

bool writeFile(const std::filesystem::path& path, const std::string& text) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error)
        return false;
    std::ofstream file(path, std::ios::trunc);
    if (!file)
        return false;
    file << text;
    return static_cast<bool>(file);
}

bool setEnvironment(const char* name, const std::string& value) {
#if defined(_WIN32)
    return _putenv_s(name, value.c_str()) == 0;
#else
    return ::setenv(name, value.c_str(), 1) == 0;
#endif
}

void clearEnvironment(const char* name) {
#if defined(_WIN32)
    _putenv_s(name, "");
#else
    ::unsetenv(name);
#endif
}

std::string environmentValue(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr ? value : "";
}

constexpr const char* kDefaultExplicitVariable = "HALD_X_CONFIG";
constexpr const char* kExplicitVariable = "HALD_X_TEST_CONFIG";
constexpr const char* kKeyAVariable = "HALD_X_TEST_KEY_A";
constexpr const char* kKeyBVariable = "HALD_X_TEST_KEY_B";

const haldx::port::ConfigKey kKeys[] = {
    {.name = "key_a", .environment = kKeyAVariable},
    {.name = "key_b", .environment = kKeyBVariable},
};

} // namespace

int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    TempDirectory temporary{std::filesystem::temp_directory_path() /
                            ("haldx-test-config-" + std::to_string(static_cast<long long>(stamp)))};

    clearEnvironment(kExplicitVariable);
    clearEnvironment(kDefaultExplicitVariable);
    clearEnvironment(kKeyAVariable);
    clearEnvironment(kKeyBVariable);

    // An explicit file wins over every search location, while real environment
    // variables still win over values from the file.
    const auto explicitPath = temporary.path / "explicit.conf";
    HALDX_CHECK(writeFile(explicitPath, "# comment\n"
                                        "key_a = from-file\n"
                                        "key_b = \"quoted value\" # trailing comment\n"
                                        "unknown_key = ignored\n"));
    HALDX_CHECK(setEnvironment(kKeyAVariable, "from-environment"));
    HALDX_CHECK(setEnvironment(kExplicitVariable, explicitPath.string()));

    haldx::port::ConfigOptions explicitOptions;
    explicitOptions.explicit_environment = kExplicitVariable;
    explicitOptions.filename = "missing.conf";
    explicitOptions.xdg_subdirectory = "haldx-test-missing";
    const std::string explicitResult =
        haldx::port::applyConfig(nullptr, kKeys, sizeof(kKeys) / sizeof(kKeys[0]), explicitOptions);
    HALDX_CHECK(explicitResult == explicitPath.string());
    HALDX_CHECK(environmentValue(kKeyAVariable) == "from-environment");
    HALDX_CHECK(environmentValue(kKeyBVariable) == "quoted value");

    clearEnvironment(kExplicitVariable);
    clearEnvironment(kKeyAVariable);
    clearEnvironment(kKeyBVariable);

    // Current directory is searched before the executable directory and XDG.
    const auto workingCopy = temporary.path / "cwd";
    HALDX_CHECK(writeFile(workingCopy / "player.conf", "key_a = from-cwd\n"));
    const std::filesystem::path originalDirectory = std::filesystem::current_path();
    std::filesystem::current_path(workingCopy);
    haldx::port::ConfigOptions defaultOptions;
    const std::string cwdResult =
        haldx::port::applyConfig(nullptr, kKeys, sizeof(kKeys) / sizeof(kKeys[0]), defaultOptions);
    std::filesystem::current_path(originalDirectory);
    HALDX_CHECK(cwdResult == "player.conf");
    HALDX_CHECK(environmentValue(kKeyAVariable) == "from-cwd");

    clearEnvironment(kKeyAVariable);

    // XDG config is the last location, and the default file name is player.conf.
    const auto xdgRoot = temporary.path / "xdg";
    const auto xdgConfig = xdgRoot / "haldx" / "player.conf";
    HALDX_CHECK(writeFile(xdgConfig, "key_a = from-xdg\n"));
    const auto emptyDirectory = temporary.path / "empty";
    std::error_code error;
    std::filesystem::create_directories(emptyDirectory, error);
    HALDX_CHECK(!error);
    std::filesystem::current_path(emptyDirectory);
    HALDX_CHECK(setEnvironment("XDG_CONFIG_HOME", xdgRoot.string()));
    HALDX_CHECK(setEnvironment("HOME", (temporary.path / "home").string()));
    HALDX_CHECK(setEnvironment("USERPROFILE", (temporary.path / "home").string()));
    const std::string xdgResult =
        haldx::port::applyConfig(nullptr, kKeys, sizeof(kKeys) / sizeof(kKeys[0]), defaultOptions);
    std::filesystem::current_path(originalDirectory);
    HALDX_CHECK(xdgResult == xdgConfig.string());
    HALDX_CHECK(environmentValue(kKeyAVariable) == "from-xdg");

    // A custom filename also uses that name under XDG, not a hardcoded player.conf.
    clearEnvironment(kKeyAVariable);
    const auto customXdg = xdgRoot / "haldx-custom" / "my-game.conf";
    HALDX_CHECK(writeFile(customXdg, "key_a = from-custom-xdg\n"));
    haldx::port::ConfigOptions customOptions;
    customOptions.filename = "my-game.conf";
    customOptions.xdg_subdirectory = "haldx-custom";
    std::filesystem::current_path(emptyDirectory);
    const std::string customResult =
        haldx::port::applyConfig(nullptr, kKeys, sizeof(kKeys) / sizeof(kKeys[0]), customOptions);
    std::filesystem::current_path(originalDirectory);
    HALDX_CHECK(customResult == customXdg.string());
    HALDX_CHECK(environmentValue(kKeyAVariable) == "from-custom-xdg");

    // No candidate returns an empty path and leaves the environment alone.
    clearEnvironment("XDG_CONFIG_HOME");
    clearEnvironment("HOME");
    clearEnvironment("USERPROFILE");
    clearEnvironment(kKeyAVariable);
    haldx::port::ConfigOptions missingOptions;
    missingOptions.filename = "haldx-test-missing.conf";
    missingOptions.xdg_subdirectory = "haldx-test-missing";
    const std::string missingResult =
        haldx::port::applyConfig(nullptr, kKeys, sizeof(kKeys) / sizeof(kKeys[0]), missingOptions);
    HALDX_CHECK(missingResult.empty());
    HALDX_CHECK(environmentValue(kKeyAVariable).empty());

    clearEnvironment(kExplicitVariable);
    clearEnvironment(kKeyAVariable);
    clearEnvironment(kKeyBVariable);
    return 0;
}
