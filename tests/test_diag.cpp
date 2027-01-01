// SPDX-License-Identifier: MIT
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "haldx/diag.h"
#include "test_util.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#if defined(_WIN32)
#include <process.h>
#else
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

long currentProcessId() {
#if defined(_WIN32)
    return static_cast<long>(::_getpid());
#else
    return static_cast<long>(::getpid());
#endif
}

std::string makeTempDir(const char* suffix) {
    const std::filesystem::path base =
        std::filesystem::temp_directory_path() /
        ("haldx-diag-" + std::to_string(currentProcessId()) + suffix);
    std::error_code error;
    std::filesystem::remove_all(base, error);
    std::filesystem::create_directories(base, error);
    return base.string();
}

bool readFile(const std::string& path, std::string& output) {
    std::ifstream input(path);
    if (!input.is_open()) {
        return false;
    }
    output.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    return true;
}

} // namespace

int main() {
    haldx_diag_config bad{};
    bad.struct_size = 0;
    HALDX_CHECK(haldx_diag_init(&bad) == HALDX_ERR_INVALID_ARGUMENT);
    uint32_t guest_func_slot = 0x004a5678U;
    HALDX_CHECK(haldx_diag_set_guest_func(&guest_func_slot) == HALDX_ERR_UNSUPPORTED);

    const std::string root = makeTempDir("basic");
    const std::string log_path = root + "/action.log";
    const std::string crash_dir = root + "/crashes";

    haldx_diag_config config{};
    config.struct_size = static_cast<uint32_t>(sizeof(config));
    config.log_path = log_path.c_str();
    config.crash_dir = crash_dir.c_str();
    config.ring_events = 3;
    HALDX_CHECK(haldx_diag_init(&config) == HALDX_OK);

    haldx_diag_emit(HALDX_LOG_INFO, "pause", "overlay show pause menu=0079070c");
    haldx_diag_emit(HALDX_LOG_WARN, "input", "overlay pause submenu=1");
    haldx_diag_emit(HALDX_LOG_ERROR, "runtime", "message with a long payload 0123456789");
    haldx_diag_emit(HALDX_LOG_DEBUG, nullptr, "fourth event wraps the ring");
    HALDX_CHECK(haldx_diag_event_count() == 4);

    haldx_diag_guest guest{};
    guest.struct_size = static_cast<uint32_t>(sizeof(guest));
    guest.name = "guest-ram";
    guest.host_base = 0x10000000U;
    guest.host_size = 0x1000U;
    guest.guest_base = 0x400000U;
    HALDX_CHECK(haldx_diag_set_guest(&guest) == HALDX_OK);
    HALDX_CHECK(haldx_diag_set_guest_func(&guest_func_slot) == HALDX_OK);
    HALDX_CHECK(haldx_diag_set_guest_func(nullptr) == HALDX_OK);

    char snapshot[2048];
    const uint32_t needed = haldx_diag_snapshot(snapshot, sizeof(snapshot));
    HALDX_CHECK(needed > 0 && needed < sizeof(snapshot));
    HALDX_CHECK(std::strstr(snapshot, "overlay pause submenu=1") != nullptr);
    HALDX_CHECK(std::strstr(snapshot, "fourth event wraps the ring") != nullptr);
    HALDX_CHECK(std::strstr(snapshot, "overlay show pause") == nullptr);

    char tiny[16];
    const uint32_t full = haldx_diag_snapshot(tiny, sizeof(tiny));
    HALDX_CHECK(full == needed);
    HALDX_CHECK(tiny[sizeof(tiny) - 1] == '\0');

    std::string log;
    HALDX_CHECK(readFile(log_path, log));
    HALDX_CHECK(log.find("overlay show pause") != std::string::npos);
    HALDX_CHECK(log.find("[WARN] input:") != std::string::npos);
    HALDX_CHECK(log.find("[DEBUG] general:") != std::string::npos);

    haldx_diag_shutdown();
    HALDX_CHECK(haldx_diag_event_count() == 0);
    HALDX_CHECK(haldx_diag_set_guest(&guest) == HALDX_ERR_UNSUPPORTED);
    HALDX_CHECK(haldx_diag_set_guest_func(&guest_func_slot) == HALDX_ERR_UNSUPPORTED);
    HALDX_CHECK(haldx_diag_snapshot(snapshot, sizeof(snapshot)) == 0);

    std::error_code error;
    std::filesystem::remove_all(root, error);

#if !defined(_WIN32)
    const std::string crash_root = makeTempDir("crash");
    const std::string crash_log = crash_root + "/action.log";
    const std::string crash_log_dir = crash_root + "/crashes";
    const pid_t child = ::fork();
    HALDX_CHECK(child >= 0);
    if (child == 0) {
        struct rlimit limit{};
        limit.rlim_cur = 0;
        limit.rlim_max = 0;
        ::setrlimit(RLIMIT_CORE, &limit);

        haldx_diag_config child_config{};
        child_config.struct_size = static_cast<uint32_t>(sizeof(child_config));
        child_config.log_path = crash_log.c_str();
        child_config.crash_dir = crash_log_dir.c_str();
        child_config.ring_events = 8;
        child_config.flags = HALDX_DIAG_FLAG_INSTALL_SIGNALS;
        if (haldx_diag_init(&child_config) != HALDX_OK) {
            ::_exit(2);
        }
        haldx_diag_guest child_guest{};
        child_guest.struct_size = static_cast<uint32_t>(sizeof(child_guest));
        child_guest.name = "gfake";
        child_guest.host_base = 0x1000U;
        child_guest.host_size = 0x1000U;
        child_guest.guest_base = 0x400000U;
        if (haldx_diag_set_guest(&child_guest) != HALDX_OK) {
            ::_exit(3);
        }
        uint32_t child_guest_func = 0x004a1234U;
        if (haldx_diag_set_guest_func(&child_guest_func) != HALDX_OK) {
            ::_exit(5);
        }
        haldx_diag_emit(HALDX_LOG_INFO, "pause", "before crash");
        volatile int* invalid = reinterpret_cast<volatile int*>(0x1234U);
        *invalid = 1;
        ::_exit(4);
    }

    int status = 0;
    HALDX_CHECK(::waitpid(child, &status, 0) == child);
    HALDX_CHECK(WIFSIGNALED(status));
    const std::string crash_file = crash_log_dir + "/crash-" + std::to_string(child) + ".txt";
    std::string crash;
    HALDX_CHECK(readFile(crash_file, crash));
    HALDX_CHECK(crash.find("signal=") != std::string::npos);
    HALDX_CHECK(crash.find("SIGSEGV") != std::string::npos);
    HALDX_CHECK(crash.find("fault_addr=0x1234") != std::string::npos);
    HALDX_CHECK(crash.find("guest_fault=") != std::string::npos);
    HALDX_CHECK(crash.find("guest=gfake") != std::string::npos);
    HALDX_CHECK(crash.find("guest_func=0x4a1234") != std::string::npos);
    HALDX_CHECK(crash.find("host_pc=0x") != std::string::npos);
    HALDX_CHECK(crash.find("host_backtrace=") != std::string::npos);
    HALDX_CHECK(crash.find("host_backtrace=unavailable") == std::string::npos);
    HALDX_CHECK(crash.find("host_maps:") != std::string::npos);
    HALDX_CHECK(crash.find("map=0x") != std::string::npos);
    HALDX_CHECK(crash.find("test_diag") != std::string::npos);
    HALDX_CHECK(crash.find("[INFO] pause: before crash") != std::string::npos);
    std::filesystem::remove_all(crash_root, error);
#endif

    return 0;
}
