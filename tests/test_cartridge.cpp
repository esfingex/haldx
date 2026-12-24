// SPDX-License-Identifier: MIT
#include "haldx/hal.h"
#include "test_util.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>

int main(int argc, char** argv) {
    HALDX_CHECK(argc == 2);
    const char* cartridge_path = argv[1];

    haldx_config config{};
    config.struct_size = static_cast<uint32_t>(sizeof(config));
    config.flags = HALD_X_FLAG_HEADLESS;

    haldx_ctx* ctx = haldx_create(&config);
    HALDX_CHECK(ctx != nullptr);

    HALDX_CHECK(haldx_load_cartridge(ctx, "this-path-must-not-exist.so") ==
                HALDX_ERR_CARTRIDGE_LOAD);

    haldx_status status = haldx_load_cartridge(ctx, cartridge_path);
    if (status != HALDX_OK) {
        std::fprintf(stderr, "load failed: %s\n", haldx_status_string(status));
        haldx_destroy(ctx);
        return 1;
    }

    HALDX_CHECK(std::strcmp(haldx_cartridge_id(ctx), "demo") == 0);
    HALDX_CHECK(std::strcmp(haldx_cartridge_version(ctx), "0.1.0") == 0);
    HALDX_CHECK(haldx_cartridge_name(ctx) != nullptr);
    HALDX_CHECK(haldx_load_cartridge(ctx, cartridge_path) == HALDX_ERR_ALREADY_LOADED);

    HALDX_CHECK(haldx_run(ctx, 3) == HALDX_OK);
    HALDX_CHECK(haldx_frame_count(ctx) == 3);
    int exit_code = -1;
    HALDX_CHECK(haldx_run_interactive(ctx, &exit_code) == HALDX_ERR_UNSUPPORTED);

    haldx_unload_cartridge(ctx);
    HALDX_CHECK(std::strcmp(haldx_cartridge_id(ctx), "") == 0);
    HALDX_CHECK(haldx_tick(ctx, 1.0 / 60.0) == HALDX_ERR_NO_CARTRIDGE);
    HALDX_CHECK(std::strcmp(haldx_game_root(ctx), "") == 0);

    haldx_destroy(ctx);

    // Manifest resolution: a cartridge project directory contains
    // haldx.cartridge and the library name may omit its platform suffix.
    namespace fs = std::filesystem;
    const fs::path demo_library = fs::absolute(cartridge_path);
    fs::path demo_library_base = demo_library;
    demo_library_base.replace_extension();
    const fs::path root =
        fs::temp_directory_path() /
        ("haldx-cartridge-test-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    fs::create_directories(root / "assets", ec);
    HALDX_CHECK(!ec);

    const fs::path manifest = root / "haldx.cartridge";
    {
        std::ofstream out(manifest);
        HALDX_CHECK(out.good());
        out << "# cartridge project manifest\n"
            << "id = demo\n"
            << "name = Demo Cartridge\n"
            << "version = 0.1.0\n"
            << "executable = DEMO.EXE\n"
            << "library = " << demo_library_base.generic_string() << "\n"
            << "assets = assets\n";
    }

    haldx_ctx* manifest_ctx = haldx_create(&config);
    HALDX_CHECK(manifest_ctx != nullptr);
    status = haldx_load_cartridge(manifest_ctx, root.string().c_str());
    if (status != HALDX_OK) {
        std::fprintf(stderr, "manifest load failed: %s\n", haldx_status_string(status));
        haldx_destroy(manifest_ctx);
        fs::remove_all(root, ec);
        return 1;
    }
    HALDX_CHECK(std::strcmp(haldx_cartridge_id(manifest_ctx), "demo") == 0);
    HALDX_CHECK(std::strcmp(haldx_cartridge_name(manifest_ctx), "haldx demo cartridge") == 0);
    HALDX_CHECK(fs::path(haldx_game_root(manifest_ctx)).lexically_normal() ==
                (root / "assets").lexically_normal());
    haldx_unload_cartridge(manifest_ctx);
    haldx_destroy(manifest_ctx);

    // Executable lookup: a game executable matching the manifest's
    // `executable` resolves the project through HALDX_CARTRIDGE_PATH and uses
    // the executable's directory as game_root.
    const fs::path game_root = root / "game";
    fs::create_directories(game_root, ec);
    HALDX_CHECK(!ec);
    const fs::path game_exe = game_root / "DEMO.EXE";
    {
        std::ofstream out(game_exe);
        HALDX_CHECK(out.good());
        out << "MZ";
    }
    setenv("HALDX_CARTRIDGE_PATH", root.string().c_str(), 1);
    haldx_ctx* exe_ctx = haldx_create(&config);
    HALDX_CHECK(exe_ctx != nullptr);
    status = haldx_load_cartridge(exe_ctx, game_exe.string().c_str());
    unsetenv("HALDX_CARTRIDGE_PATH");
    if (status != HALDX_OK) {
        std::fprintf(stderr, "executable lookup failed: %s\n", haldx_status_string(status));
        haldx_destroy(exe_ctx);
        fs::remove_all(root, ec);
        return 1;
    }
    HALDX_CHECK(std::strcmp(haldx_cartridge_id(exe_ctx), "demo") == 0);
    HALDX_CHECK(fs::path(haldx_game_root(exe_ctx)).lexically_normal() ==
                game_root.lexically_normal());
    haldx_unload_cartridge(exe_ctx);
    haldx_destroy(exe_ctx);

    // A manifest id that disagrees with the cartridge descriptor must fail
    // before init runs.
    const fs::path mismatch_root = root / "mismatch";
    fs::create_directories(mismatch_root, ec);
    HALDX_CHECK(!ec);
    {
        std::ofstream out(mismatch_root / "haldx.cartridge");
        HALDX_CHECK(out.good());
        out << "id = other\n"
            << "library = " << demo_library.generic_string() << "\n";
    }
    haldx_ctx* mismatch_ctx = haldx_create(&config);
    HALDX_CHECK(mismatch_ctx != nullptr);
    HALDX_CHECK(haldx_load_cartridge(mismatch_ctx, mismatch_root.string().c_str()) ==
                HALDX_ERR_CARTRIDGE_ABI);
    HALDX_CHECK(std::strcmp(haldx_cartridge_id(mismatch_ctx), "") == 0);
    haldx_destroy(mismatch_ctx);

    fs::remove_all(root, ec);
    return 0;
}
