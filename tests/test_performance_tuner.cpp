// SPDX-License-Identifier: MIT
#include "haldx/port/performance_tuner.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

namespace {

int fail(const char* message) {
    std::fprintf(stderr, "performance_tuner: %s\n", message);
    return 1;
}

} // namespace

int main() {
    char path[128];
    std::snprintf(path, sizeof(path), "/tmp/haldx-autotune-test-%ld.conf",
                  static_cast<long>(getpid()));
    std::remove(path);
    setenv("HALDX_AUTOTUNE_FILE", path, 1);
    setenv("HALDX_AUTOTUNE", "0", 1);
    // Allow autotuneStep to calibrate after the explicit start below.
    unsetenv("HALDX_AUTOTUNE");
    setenv("HALDX_AUTOTUNE_WINDOWS", "2", 1);

    const haldx::port::HardwareInfo& info = haldx::port::detectHardware();
    if (info.logical_cpus < 1 || info.physical_cores < 1)
        return fail("invalid CPU counts");
    if (info.fingerprint.size() != 16)
        return fail("unexpected fingerprint format");
    if (haldx::port::getHardwareFingerprint() != info.fingerprint)
        return fail("fingerprint is not stable");
    const std::string summary = haldx::port::getHardwareSummary();
    if (summary.find("CPU ") == std::string::npos ||
        summary.find("GPU ") == std::string::npos)
        return fail("summary missing CPU/GPU sections");

    haldx::port::initTopology();
    if (haldx::port::getTopologySummary().empty())
        return fail("empty topology summary");

    haldx::port::setThreadPolicy(haldx::port::ThreadPolicy::ALL_CORES);
    if (haldx::port::getThreadPolicy() != haldx::port::ThreadPolicy::ALL_CORES)
        return fail("setThreadPolicy ALL_CORES did not stick");
    if (std::string(haldx::port::threadPolicyName(haldx::port::ThreadPolicy::ALL_CORES)) != "all")
        return fail("unexpected all policy name");
    haldx::port::setThreadPolicy(haldx::port::ThreadPolicy::AUTO);
    if (haldx::port::getThreadPolicy() != haldx::port::ThreadPolicy::AUTO)
        return fail("setThreadPolicy AUTO did not stick");

    haldx::port::autotuneStart(true);
    if (!haldx::port::autotuneRunning())
        return fail("calibration did not start");
    haldx::port::autotuneStep(10.0);
    if (!haldx::port::autotuneRunning())
        return fail("calibration ended after one window");
    haldx::port::ThreadPolicy switched = haldx::port::autotuneStep(10.0);
    if (switched != haldx::port::ThreadPolicy::ALL_CORES ||
        !haldx::port::autotuneRunning())
        return fail("candidate switch to ALL_CORES failed");
    haldx::port::autotuneStep(20.0);
    const haldx::port::ThreadPolicy winner = haldx::port::autotuneStep(20.0);
    if (winner != haldx::port::ThreadPolicy::AUTO || haldx::port::autotuneRunning())
        return fail("winner selection failed");
    if (haldx::port::getThreadPolicy() != haldx::port::ThreadPolicy::AUTO)
        return fail("winner was not applied");

    FILE* fp = std::fopen(path, "r");
    if (!fp)
        return fail("calibration was not saved");
    std::fclose(fp);

    haldx::port::autotuneStart(false);
    if (haldx::port::autotuneRunning())
        return fail("saved calibration was not reused");
    if (haldx::port::autotuneStatus().find("auto") == std::string::npos)
        return fail("unexpected autotune status");

    std::remove(path);
    std::printf("performance_tuner: ok (%s)\n", info.fingerprint.c_str());
    return 0;
}
