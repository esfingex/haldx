// SPDX-License-Identifier: MIT
// NOLINTBEGIN
#include <haldx/port/performance_tuner.h>

#if defined(_WIN32)

namespace haldx::port {

const HardwareInfo& detectHardware() {
    static HardwareInfo info;
    if (info.fingerprint.empty()) {
        info.cpu_model = "unknown";
        info.gpu_name = "unknown";
        info.fingerprint = "windows";
        info.logical_cpus = 1;
        info.physical_cores = 1;
    }
    return info;
}
std::string getHardwareSummary() {
    return "Hardware: unavailable on Windows";
}
std::string getHardwareFingerprint() {
    return detectHardware().fingerprint;
}
void initTopology() {}
void tuneThread(ThreadRole, const char*) {}
std::string getTopologySummary() {
    return "CPU topology: unavailable on Windows";
}
void setThreadPolicy(ThreadPolicy policy) {
    (void)policy;
}
ThreadPolicy getThreadPolicy() {
    return ThreadPolicy::AUTO;
}
const char* threadPolicyName(ThreadPolicy policy) {
    return policy == ThreadPolicy::ALL_CORES ? "all" : "auto";
}
void autotuneStart(bool force) {
    (void)force;
}
bool autotuneRunning() {
    return false;
}
ThreadPolicy autotuneStep(double avg_ms, double cpu_ms) {
    (void)avg_ms;
    (void)cpu_ms;
    return ThreadPolicy::AUTO;
}
std::string autotuneStatus() {
    return "autotune: unavailable on Windows";
}

} // namespace haldx::port

#elif defined(__linux__)

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <filesystem>
#include <fstream>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <sstream>
#include <string>
#include <sys/resource.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace haldx::port {
namespace {

struct CoreGroup {
    int package = 0;
    int core_id = 0;
    int primary = 0;
    unsigned long freq_khz = 0;
    unsigned long capacity = 0;
    std::vector<int> cpus;
};

std::string trimCopy(std::string value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
        value.erase(value.begin());
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
        value.pop_back();
    return value;
}

bool readTrimmed(const std::string& path, std::string& out) {
    FILE* fp = std::fopen(path.c_str(), "r");
    if (!fp)
        return false;
    char buffer[256];
    const size_t count = std::fread(buffer, 1, sizeof(buffer) - 1, fp);
    std::fclose(fp);
    if (count == 0)
        return false;
    buffer[count] = '\0';
    out = trimCopy(std::string(buffer));
    return !out.empty();
}

bool readUnsigned(const std::string& path, unsigned long& out) {
    std::string text;
    if (!readTrimmed(path, text))
        return false;
    char* end = nullptr;
    errno = 0;
    const unsigned long value = std::strtoul(text.c_str(), &end, 10);
    if (errno != 0 || end == text.c_str())
        return false;
    out = value;
    return true;
}

unsigned long parseSizeKb(const std::string& text) {
    if (text.empty())
        return 0;
    char* end = nullptr;
    const unsigned long value = std::strtoul(text.c_str(), &end, 10);
    if (end == text.c_str())
        return 0;
    const char suffix =
        end != nullptr ? static_cast<char>(std::toupper(static_cast<unsigned char>(*end))) : '\0';
    if (suffix == 'M')
        return value * 1024UL;
    if (suffix == 'G')
        return value * 1024UL * 1024UL;
    return value;
}

unsigned long long hashAppend(unsigned long long hash, const std::string& value) {
    for (const unsigned char byte : value) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    hash ^= 0xffu;
    hash *= 1099511628211ULL;
    return hash;
}

std::string detectCpuModel() {
    FILE* fp = std::fopen("/proc/cpuinfo", "r");
    if (!fp)
        return "unknown";
    char line[256];
    std::string model;
    while (std::fgets(line, sizeof(line), fp)) {
        char* colon = std::strchr(line, ':');
        if (!colon)
            continue;
        *colon = '\0';
        const std::string key = trimCopy(std::string(line));
        if (key == "model name" || key == "Hardware" || key == "Model" || key == "cpu model") {
            const std::string value = trimCopy(std::string(colon + 1));
            if (!value.empty()) {
                model = value;
                if (key == "model name")
                    break;
            }
        }
    }
    std::fclose(fp);
    return model.empty() ? "unknown" : model;
}

std::string detectGpu() {
    if (const char* env = std::getenv("HALDX_GPU_ID"); env && *env)
        return std::string(env);
    DIR* dir = opendir("/sys/class/drm");
    if (!dir)
        return "unknown";
    std::string result;
    while (dirent* entry = readdir(dir)) {
        if (std::strncmp(entry->d_name, "card", 4) != 0)
            continue;
        bool numeric = entry->d_name[4] != '\0';
        for (const char* p = entry->d_name + 4; *p; ++p) {
            if (!std::isdigit(static_cast<unsigned char>(*p))) {
                numeric = false;
                break;
            }
        }
        if (!numeric)
            continue;
        const std::string device_dir = std::string("/sys/class/drm/") + entry->d_name + "/device";
        std::string vendor;
        std::string device;
        if (!readTrimmed(device_dir + "/vendor", vendor) ||
            !readTrimmed(device_dir + "/device", device))
            continue;
        std::string klass;
        if (readTrimmed(device_dir + "/class", klass) && klass.rfind("0x03", 0) != 0)
            continue;
        std::string driver;
        char link_target[PATH_MAX];
        const std::string driver_link = device_dir + "/driver";
        const ssize_t len = readlink(driver_link.c_str(), link_target, sizeof(link_target) - 1);
        if (len > 0) {
            link_target[len] = '\0';
            const std::string path(link_target);
            const size_t slash = path.find_last_of('/');
            driver = slash == std::string::npos ? path : path.substr(slash + 1);
        }
        result = vendor + ":" + device;
        if (!driver.empty())
            result += "(" + driver + ")";
        break;
    }
    closedir(dir);
    return result.empty() ? "unknown" : result;
}

int countNumaNodes() {
    DIR* dir = opendir("/sys/devices/system/node");
    if (!dir)
        return 1;
    int nodes = 0;
    while (dirent* entry = readdir(dir)) {
        if (std::strncmp(entry->d_name, "node", 4) == 0 &&
            std::isdigit(static_cast<unsigned char>(entry->d_name[4])))
            ++nodes;
    }
    closedir(dir);
    return nodes > 0 ? nodes : 1;
}

unsigned long readCpuFreqKhz(int cpu) {
    unsigned long value = 0;
    const std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(cpu);
    if (readUnsigned(base + "/cpufreq/cpuinfo_max_freq", value) && value > 0)
        return value;
    if (readUnsigned(base + "/cpu_capacity", value) && value > 0)
        return value * 1000UL;
    return 0;
}

unsigned long detectMaxFreqFallback() {
    FILE* fp = std::fopen("/proc/cpuinfo", "r");
    if (!fp)
        return 0;
    char line[256];
    double max_mhz = 0.0;
    while (std::fgets(line, sizeof(line), fp)) {
        if (std::strncmp(line, "cpu MHz", 7) != 0)
            continue;
        const char* colon = std::strchr(line, ':');
        if (!colon)
            continue;
        const double mhz = std::atof(colon + 1);
        if (mhz > max_mhz)
            max_mhz = mhz;
    }
    std::fclose(fp);
    return static_cast<unsigned long>(max_mhz * 1000.0);
}

HardwareInfo s_hardware;
std::vector<CoreGroup> s_cores;
cpu_set_t s_allowed_mask;
cpu_set_t s_main_mask;
cpu_set_t s_audio_mask;
cpu_set_t s_worker_mask;
int s_main_cpu = 0;
int s_audio_cpu = 0;
bool s_topology_initialized = false;
bool s_topology_logged = false;
ThreadPolicy s_policy = ThreadPolicy::AUTO;
bool s_policy_loaded = false;

bool s_autotune_disabled = false;
bool s_autotune_initialized = false;
bool s_calibrating = false;
size_t s_candidate_index = 0;
int s_window_count = 0;
double s_window_sum_ms = 0.0;
double s_candidate_avg_ms[2] = {0.0, 0.0};
const ThreadPolicy kCandidates[2] = {ThreadPolicy::AUTO, ThreadPolicy::ALL_CORES};

std::string cacheFilePath() {
    if (const char* env = std::getenv("HALDX_AUTOTUNE_FILE"); env && *env)
        return std::string(env);
    const char* xdg = std::getenv("XDG_CACHE_HOME");
    if (xdg && *xdg)
        return std::string(xdg) + "/haldx/autotune.conf";
    const char* home = std::getenv("HOME");
    if (home && *home)
        return std::string(home) + "/.cache/haldx/autotune.conf";
    return {};
}

bool parsePolicy(const std::string& value, ThreadPolicy& out) {
    if (value == "auto")
        out = ThreadPolicy::AUTO;
    else if (value == "all" || value == "all_cores")
        out = ThreadPolicy::ALL_CORES;
    else
        return false;
    return true;
}

void loadSavedPolicy() {
    if (s_policy_loaded)
        return;
    s_policy_loaded = true;
    const std::string path = cacheFilePath();
    if (path.empty())
        return;
    std::ifstream in(path);
    if (!in)
        return;
    std::string fingerprint;
    std::string policy_text;
    std::string line;
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = trimCopy(line.substr(0, eq));
        const std::string value = trimCopy(line.substr(eq + 1));
        if (key == "fingerprint")
            fingerprint = value;
        else if (key == "policy")
            policy_text = value;
    }
    ThreadPolicy parsed = ThreadPolicy::AUTO;
    if (fingerprint == s_hardware.fingerprint && parsePolicy(policy_text, parsed))
        s_policy = parsed;
}

void saveCalibration(ThreadPolicy policy, double avg_ms) {
    const std::string path = cacheFilePath();
    if (path.empty())
        return;
    std::error_code error;
    const std::filesystem::path fs_path(path);
    std::filesystem::create_directories(fs_path.parent_path(), error);
    std::ofstream out(path, std::ios::trunc);
    if (!out)
        return;
    out << "fingerprint=" << s_hardware.fingerprint << "\n";
    out << "policy=" << threadPolicyName(policy) << "\n";
    out << "avg_ms=" << avg_ms << "\n";
    out << "cpu=" << s_hardware.cpu_model << "\n";
    out << "gpu=" << s_hardware.gpu_name << "\n";
    out << "logical_cpus=" << s_hardware.logical_cpus << "\n";
    out << "physical_cores=" << s_hardware.physical_cores << "\n";
}

cpu_set_t maskForPolicy(ThreadPolicy policy) {
    return policy == ThreadPolicy::ALL_CORES ? s_allowed_mask : s_main_mask;
}

void applyAffinity(const cpu_set_t& mask) {
    if (CPU_COUNT(&mask) == 0)
        return;
    (void)sched_setaffinity(0, sizeof(cpu_set_t), &mask);
}

void applyMainPolicy(ThreadPolicy policy) {
    applyAffinity(maskForPolicy(policy));
}

void setThreadName(const char* name) {
    if (name && name[0] != '\0')
        (void)pthread_setname_np(pthread_self(), name);
}

void buildTopology() {
    s_hardware = HardwareInfo{};
    s_cores.clear();
    CPU_ZERO(&s_allowed_mask);
    CPU_ZERO(&s_main_mask);
    CPU_ZERO(&s_audio_mask);
    CPU_ZERO(&s_worker_mask);

    if (sched_getaffinity(0, sizeof(cpu_set_t), &s_allowed_mask) != 0 ||
        CPU_COUNT(&s_allowed_mask) == 0) {
        CPU_ZERO(&s_allowed_mask);
        long online = sysconf(_SC_NPROCESSORS_ONLN);
        if (online <= 0)
            online = 1;
        if (online > CPU_SETSIZE)
            online = CPU_SETSIZE;
        for (int cpu = 0; cpu < online; ++cpu)
            CPU_SET(cpu, &s_allowed_mask);
    }

    std::vector<int> allowed;
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
        if (CPU_ISSET(cpu, &s_allowed_mask))
            allowed.push_back(cpu);
    }
    if (allowed.empty()) {
        CPU_SET(0, &s_allowed_mask);
        allowed.push_back(0);
    }
    s_hardware.logical_cpus = static_cast<int>(allowed.size());
    s_hardware.cpu_model = detectCpuModel();
    s_hardware.gpu_name = detectGpu();
    s_hardware.numa_nodes = countNumaNodes();

    for (const int cpu : allowed) {
        const std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/topology";
        unsigned long package = 0;
        unsigned long core_id = 0;
        const bool has_pkg = readUnsigned(base + "/physical_package_id", package);
        const bool has_core = readUnsigned(base + "/core_id", core_id);
        const int pkg = has_pkg ? static_cast<int>(package) : 0;
        const int cid = has_core ? static_cast<int>(core_id) : cpu;
        CoreGroup* group = nullptr;
        for (CoreGroup& candidate : s_cores) {
            if (candidate.package == pkg && candidate.core_id == cid) {
                group = &candidate;
                break;
            }
        }
        if (!group) {
            CoreGroup created;
            created.package = pkg;
            created.core_id = cid;
            created.primary = cpu;
            s_cores.push_back(created);
            group = &s_cores.back();
        }
        group->cpus.push_back(cpu);
        const unsigned long freq = readCpuFreqKhz(cpu);
        if (freq > group->freq_khz)
            group->freq_khz = freq;
        unsigned long capacity = 0;
        if (readUnsigned("/sys/devices/system/cpu/cpu" + std::to_string(cpu) + "/cpu_capacity",
                         capacity) &&
            capacity > group->capacity)
            group->capacity = capacity;
        if (freq > s_hardware.max_freq_khz)
            s_hardware.max_freq_khz = freq;
    }
    if (s_hardware.max_freq_khz == 0)
        s_hardware.max_freq_khz = detectMaxFreqFallback();
    s_hardware.physical_cores = static_cast<int>(s_cores.size());
    s_hardware.smt = s_hardware.logical_cpus > s_hardware.physical_cores;

    unsigned long cache_kb = 0;
    if (!allowed.empty()) {
        std::string size_text;
        const std::string cache_path =
            "/sys/devices/system/cpu/cpu" + std::to_string(allowed.front()) + "/cache/index3/size";
        if (readTrimmed(cache_path, size_text))
            cache_kb = parseSizeKb(size_text);
    }
    s_hardware.cache_l3_kb = cache_kb;

    auto better = [](const CoreGroup& a, const CoreGroup& b) {
        if (a.freq_khz != b.freq_khz)
            return a.freq_khz > b.freq_khz;
        if (a.capacity != b.capacity)
            return a.capacity > b.capacity;
        return a.primary < b.primary;
    };
    size_t main_index = 0;
    for (size_t i = 1; i < s_cores.size(); ++i) {
        if (better(s_cores[i], s_cores[main_index]))
            main_index = i;
    }
    size_t audio_index = main_index;
    bool have_audio = false;
    for (size_t i = 0; i < s_cores.size(); ++i) {
        if (i == main_index)
            continue;
        if (!have_audio || better(s_cores[i], s_cores[audio_index])) {
            audio_index = i;
            have_audio = true;
        }
    }
    s_main_cpu = s_cores[main_index].primary;
    s_audio_cpu = have_audio ? s_cores[audio_index].primary : s_main_cpu;
    CPU_SET(s_main_cpu, &s_main_mask);
    CPU_SET(s_audio_cpu, &s_audio_mask);
    s_worker_mask = s_allowed_mask;
    for (const int cpu : s_cores[main_index].cpus)
        CPU_CLR(cpu, &s_worker_mask);
    if (CPU_COUNT(&s_worker_mask) == 0)
        s_worker_mask = s_allowed_mask;

    unsigned long long hash = 1469598103934665603ULL;
    hash = hashAppend(hash, s_hardware.cpu_model);
    hash = hashAppend(hash, s_hardware.gpu_name);
    hash = hashAppend(hash, std::to_string(s_hardware.logical_cpus));
    hash = hashAppend(hash, std::to_string(s_hardware.physical_cores));
    hash = hashAppend(hash, std::to_string(s_hardware.numa_nodes));
    hash = hashAppend(hash, s_hardware.smt ? "smt" : "nosmt");
    hash = hashAppend(hash, std::to_string(s_hardware.max_freq_khz));
    hash = hashAppend(hash, std::to_string(s_hardware.cache_l3_kb));
    char fingerprint[17];
    std::snprintf(fingerprint, sizeof(fingerprint), "%016llx", hash);
    s_hardware.fingerprint = fingerprint;
    s_topology_initialized = true;
    loadSavedPolicy();
}

void ensureTopology() {
    if (!s_topology_initialized)
        buildTopology();
}

void ensureAutotuneInit() {
    if (s_autotune_initialized)
        return;
    s_autotune_initialized = true;
    if (const char* env = std::getenv("HALDX_AUTOTUNE"); env && *env) {
        std::string value(env);
        std::transform(value.begin(), value.end(), value.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (value == "0" || value == "false" || value == "off" || value == "no")
            s_autotune_disabled = true;
    }
    if (!s_autotune_disabled)
        loadSavedPolicy();
}

bool forceFromEnv() {
    const char* env = std::getenv("HALDX_AUTOTUNE");
    if (!env || !*env)
        return false;
    std::string value(env);
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value == "1" || value == "true" || value == "force";
}

bool savedCalibrationMatches() {
    const std::string path = cacheFilePath();
    if (path.empty())
        return false;
    std::ifstream in(path);
    if (!in)
        return false;
    std::string line;
    while (std::getline(in, line)) {
        if (line == "fingerprint=" + s_hardware.fingerprint)
            return true;
    }
    return false;
}

int windowsPerCandidate() {
    if (const char* env = std::getenv("HALDX_AUTOTUNE_WINDOWS"); env && *env) {
        const int parsed = std::atoi(env);
        if (parsed >= 1 && parsed <= 20)
            return parsed;
    }
    return 2;
}

void beginCandidate(size_t index) {
    s_candidate_index = index;
    s_policy = kCandidates[index];
    s_window_count = 0;
    s_window_sum_ms = 0.0;
    applyMainPolicy(s_policy);
}

} // namespace

const HardwareInfo& detectHardware() {
    ensureTopology();
    return s_hardware;
}

std::string getHardwareSummary() {
    ensureTopology();
    std::string summary = "CPU " + s_hardware.cpu_model;
    summary += " (" + std::to_string(s_hardware.physical_cores) + "c/" +
               std::to_string(s_hardware.logical_cpus) + "t";
    summary += s_hardware.smt ? ", smt=on" : ", smt=off";
    if (s_hardware.max_freq_khz > 0)
        summary += ", " + std::to_string(s_hardware.max_freq_khz / 1000UL) + " MHz";
    if (s_hardware.cache_l3_kb > 0)
        summary += ", l3=" + std::to_string(s_hardware.cache_l3_kb / 1024UL) + " MiB";
    summary += ", numa=" + std::to_string(s_hardware.numa_nodes) + ")";
    summary += " GPU " + s_hardware.gpu_name;
    return summary;
}

std::string getHardwareFingerprint() {
    ensureTopology();
    return s_hardware.fingerprint;
}

void initTopology() {
    ensureTopology();
    if (!s_topology_logged) {
        s_topology_logged = true;
        std::fprintf(stderr, "[haldx] hardware: %s\n", getHardwareSummary().c_str());
        std::fprintf(stderr,
                     "[haldx] CPU topology: %d logical, %d physical, main=cpu%d, audio=cpu%d\n",
                     s_hardware.logical_cpus, s_hardware.physical_cores, s_main_cpu, s_audio_cpu);
    }
}

void tuneThread(ThreadRole role, const char* name) {
    ensureTopology();
    loadSavedPolicy();
    setThreadName(name);
    switch (role) {
    case ThreadRole::RENDER_MAIN: {
        applyMainPolicy(s_policy);
        (void)setpriority(PRIO_PROCESS, 0, -20);
        break;
    }
    case ThreadRole::GUEST_AUDIO: {
        applyAffinity(s_audio_mask);
        (void)setpriority(PRIO_PROCESS, 0, -16);
        break;
    }
    case ThreadRole::BACKGROUND_WORKER: {
        applyAffinity(s_worker_mask);
        (void)setpriority(PRIO_PROCESS, 0, -10);
        break;
    }
    }
}

std::string getTopologySummary() {
    ensureTopology();
    std::ostringstream ss;
    ss << "Total: " << s_hardware.logical_cpus << " logical (" << s_hardware.physical_cores
       << " physical), main=cpu" << s_main_cpu << ", audio=cpu" << s_audio_cpu
       << ", smt=" << (s_hardware.smt ? "on" : "off");
    return ss.str();
}

void setThreadPolicy(ThreadPolicy policy) {
    ensureTopology();
    s_policy = policy;
}

ThreadPolicy getThreadPolicy() {
    ensureTopology();
    loadSavedPolicy();
    return s_policy;
}

const char* threadPolicyName(ThreadPolicy policy) {
    return policy == ThreadPolicy::ALL_CORES ? "all" : "auto";
}

void autotuneStart(bool force) {
    ensureTopology();
    ensureAutotuneInit();
    if (s_autotune_disabled)
        return;
    if (!force && !forceFromEnv()) {
        // With a saved calibration for this fingerprint there is nothing to do.
        if (savedCalibrationMatches()) {
            s_policy_loaded = false;
            loadSavedPolicy();
            return;
        }
    }
    s_calibrating = true;
    s_candidate_avg_ms[0] = s_candidate_avg_ms[1] = 0.0;
    beginCandidate(0);
    std::fprintf(stderr, "[haldx] autotune: start (%s) candidates=auto,all windows=%d\n",
                 getHardwareFingerprint().c_str(), windowsPerCandidate());
}

bool autotuneRunning() {
    ensureTopology();
    ensureAutotuneInit();
    return s_calibrating;
}

ThreadPolicy autotuneStep(double avg_ms, double cpu_ms) {
    (void)cpu_ms;
    ensureTopology();
    ensureAutotuneInit();
    if (!s_calibrating)
        return s_policy;
    if (!std::isfinite(avg_ms) || avg_ms <= 0.0)
        return s_policy;
    s_window_sum_ms += avg_ms;
    ++s_window_count;
    const int windows = windowsPerCandidate();
    if (s_window_count < windows)
        return s_policy;
    const double mean = s_window_sum_ms / static_cast<double>(s_window_count);
    s_candidate_avg_ms[s_candidate_index] = mean;
    if (s_candidate_index + 1 < sizeof(kCandidates) / sizeof(kCandidates[0])) {
        beginCandidate(s_candidate_index + 1);
        return s_policy;
    }
    const size_t winner =
        s_candidate_avg_ms[1] > 0.0 && s_candidate_avg_ms[1] < s_candidate_avg_ms[0] ? 1 : 0;
    const ThreadPolicy chosen = kCandidates[winner];
    s_calibrating = false;
    s_policy = chosen;
    applyMainPolicy(chosen);
    saveCalibration(chosen, s_candidate_avg_ms[winner]);
    std::fprintf(stderr, "[haldx] autotune: done policy=%s auto_ms=%.2f all_ms=%.2f\n",
                 threadPolicyName(chosen), s_candidate_avg_ms[0], s_candidate_avg_ms[1]);
    return chosen;
}

std::string autotuneStatus() {
    ensureTopology();
    ensureAutotuneInit();
    std::ostringstream ss;
    ss << "policy=" << threadPolicyName(s_policy);
    if (s_autotune_disabled) {
        ss << " autotune=disabled";
    } else if (s_calibrating) {
        ss << " autotune=calibrating candidate=" << threadPolicyName(kCandidates[s_candidate_index])
           << " window=" << s_window_count << "/" << windowsPerCandidate();
    } else {
        ss << " autotune=ready";
    }
    return ss.str();
}

} // namespace haldx::port

#else

namespace haldx::port {

const HardwareInfo& detectHardware() {
    static HardwareInfo info;
    if (info.fingerprint.empty()) {
        info.cpu_model = "unknown";
        info.gpu_name = "unknown";
        info.fingerprint = "generic";
        info.logical_cpus = 1;
        info.physical_cores = 1;
    }
    return info;
}
std::string getHardwareSummary() {
    return "Hardware: unavailable on this platform";
}
std::string getHardwareFingerprint() {
    return detectHardware().fingerprint;
}
void initTopology() {}
void tuneThread(ThreadRole, const char*) {}
std::string getTopologySummary() {
    return "CPU topology: unavailable on this platform";
}
void setThreadPolicy(ThreadPolicy policy) {
    (void)policy;
}
ThreadPolicy getThreadPolicy() {
    return ThreadPolicy::AUTO;
}
const char* threadPolicyName(ThreadPolicy policy) {
    return policy == ThreadPolicy::ALL_CORES ? "all" : "auto";
}
void autotuneStart(bool force) {
    (void)force;
}
bool autotuneRunning() {
    return false;
}
ThreadPolicy autotuneStep(double avg_ms, double cpu_ms) {
    (void)avg_ms;
    (void)cpu_ms;
    return ThreadPolicy::AUTO;
}
std::string autotuneStatus() {
    return "autotune: unavailable on this platform";
}

} // namespace haldx::port

#endif
// NOLINTEND
