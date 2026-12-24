// SPDX-License-Identifier: MIT
#include "haldx/cartridge.h"
#include "haldx/hal.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

void stderr_logger(void* /*user*/, haldx_log_level level, const char* message) {
    const char* name = "?";
    switch (level) {
    case HALDX_LOG_TRACE:
        name = "trace";
        break;
    case HALDX_LOG_DEBUG:
        name = "debug";
        break;
    case HALDX_LOG_INFO:
        name = "info";
        break;
    case HALDX_LOG_WARN:
        name = "warn";
        break;
    case HALDX_LOG_ERROR:
        name = "error";
        break;
    }
    std::fprintf(stderr, "[haldx][%s] %s\n", name, message != nullptr ? message : "");
}

void usage(const char* argv0) {
    std::fprintf(stderr,
                 "usage: %s [<path>] [--cartridge <path> | --project <dir>] [--game-root <dir>] "
                 "[--ticks <n>]\n"
                 "\n"
                 "  <path>       game executable, cartridge project directory, haldx.cartridge,\n"
                 "               or shared cartridge library\n"
                 "  --cartridge  shared library, cartridge directory with haldx.cartridge,\n"
                 "               or the manifest file itself (entry: %s)\n"
                 "  --project    cartridge project directory containing haldx.cartridge\n"
                 "  --game-root  user-provided game data directory passed to the cartridge\n"
                 "  --ticks      frames to run (default: 3)\n",
                 argv0, HALDX_CARTRIDGE_ENTRY);
}

bool parse_ticks(const char* text, uint64_t& out) {
    if (text == nullptr || text[0] == '\0' || text[0] == '-') {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const unsigned long long value = std::strtoull(text, &end, 10);
    if (end == text || (end != nullptr && *end != '\0') || errno == ERANGE) {
        return false;
    }
    out = static_cast<uint64_t>(value);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string cartridge_path;
    std::string project_path;
    std::string positional_path;
    std::string game_root;
    uint64_t ticks = 3;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            usage(argv[0]);
            return 0;
        }
        if (arg == "--cartridge" && i + 1 < argc) {
            cartridge_path = argv[++i];
            continue;
        }
        if (arg == "--project" && i + 1 < argc) {
            project_path = argv[++i];
            continue;
        }
        if (arg == "--game-root" && i + 1 < argc) {
            game_root = argv[++i];
            continue;
        }
        if (arg == "--ticks" && i + 1 < argc) {
            if (!parse_ticks(argv[++i], ticks)) {
                std::fprintf(stderr, "haldx-console: invalid --ticks value\n");
                return 2;
            }
            continue;
        }
        if (!arg.empty() && arg[0] != '-' && positional_path.empty()) {
            positional_path = arg;
            continue;
        }
        std::fprintf(stderr, "haldx-console: unknown argument '%s'\n", arg.c_str());
        usage(argv[0]);
        return 2;
    }

    if (!positional_path.empty()) {
        if (!cartridge_path.empty() || !project_path.empty()) {
            std::fprintf(
                stderr,
                "haldx-console: use a positional path or --cartridge/--project, not both\n");
            usage(argv[0]);
            return 2;
        }
        cartridge_path = positional_path;
    }
    if (cartridge_path.empty() && project_path.empty()) {
        usage(argv[0]);
        return 2;
    }
    if (!cartridge_path.empty() && !project_path.empty()) {
        std::fprintf(stderr, "haldx-console: use either --cartridge or --project, not both\n");
        usage(argv[0]);
        return 2;
    }
    if (cartridge_path.empty()) {
        cartridge_path = project_path;
    }

    haldx_config config{};
    config.struct_size = sizeof(haldx_config);
    config.log = stderr_logger;
    config.flags = HALD_X_FLAG_HEADLESS;
    config.game_root = game_root.empty() ? nullptr : game_root.c_str();

    haldx_ctx* ctx = haldx_create(&config);
    if (ctx == nullptr) {
        std::fprintf(stderr, "haldx-console: could not create the console context\n");
        return 1;
    }

    std::printf("haldx %s (ABI %u)\n", haldx_version(), haldx_abi_version());

    haldx_status status = haldx_load_cartridge(ctx, cartridge_path.c_str());
    if (status != HALDX_OK) {
        std::fprintf(stderr, "haldx-console: load failed: %s\n", haldx_status_string(status));
        haldx_destroy(ctx);
        return 1;
    }

    std::printf("cartridge: %s %s (%s)\n", haldx_cartridge_id(ctx), haldx_cartridge_version(ctx),
                haldx_cartridge_name(ctx));
    if (haldx_game_root(ctx) != nullptr && haldx_game_root(ctx)[0] != '\0') {
        std::printf("game_root: %s\n", haldx_game_root(ctx));
    }

    const std::string program = argv[0] != nullptr ? argv[0] : "";
    const std::string program_name = program.substr(
        program.find_last_of("/\\") == std::string::npos ? 0 : program.find_last_of("/\\") + 1);
    const bool interactive = program_name == "haldx";
    if (interactive) {
        int exit_code = 0;
        const haldx_status interactive_status = haldx_run_interactive(ctx, &exit_code);
        if (interactive_status == HALDX_OK) {
            haldx_unload_cartridge(ctx);
            haldx_destroy(ctx);
            return exit_code;
        }
        if (interactive_status != HALDX_ERR_UNSUPPORTED) {
            std::fprintf(stderr, "haldx: interactive run failed: %s\n",
                         haldx_status_string(interactive_status));
            haldx_unload_cartridge(ctx);
            haldx_destroy(ctx);
            return 1;
        }
    }

    status = haldx_run(ctx, ticks);
    if (status != HALDX_OK) {
        std::fprintf(stderr, "haldx-console: run failed: %s\n", haldx_status_string(status));
        haldx_unload_cartridge(ctx);
        haldx_destroy(ctx);
        return 1;
    }

    std::printf("frames: %llu\n", static_cast<unsigned long long>(haldx_frame_count(ctx)));

    haldx_unload_cartridge(ctx);
    haldx_destroy(ctx);
    return 0;
}
