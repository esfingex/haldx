// SPDX-License-Identifier: MIT
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "haldx/diag.h"

#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <utility>

#if defined(_WIN32)
// Crash-summary handler is POSIX-only for now; event log and ring still work.
#else
#include <fcntl.h>
#include <link.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <unistd.h>
#if defined(__linux__)
#if __has_include(<execinfo.h>)
#include <execinfo.h>
#define HALDX_DIAG_HAVE_BACKTRACE 1
#endif
#endif
#endif

namespace {

constexpr uint32_t kDefaultRing = 64;
constexpr uint32_t kMaxRing = HALDX_DIAG_MAX_EVENTS;
constexpr size_t kPathMax = 1024;

struct EventSlot {
    uint64_t timestamp_ms = 0;
    haldx_log_level level = HALDX_LOG_INFO;
    char category[HALDX_DIAG_CATEGORY_MAX]{};
    char message[HALDX_DIAG_MESSAGE_MAX]{};
};

std::mutex g_mutex;
bool g_active = false;
FILE* g_log = nullptr;
char g_log_path[kPathMax]{};
char g_crash_dir[kPathMax]{};
uint32_t g_ring = kDefaultRing;

std::array<EventSlot, kMaxRing> g_events{};
std::atomic<uint32_t> g_head{0};
std::atomic<uint64_t> g_total_events{0};
std::atomic<uint32_t> g_capacity{0};

std::atomic<bool> g_guest_active{false};
uint64_t g_guest_host_base = 0;
uint64_t g_guest_host_size = 0;
uint64_t g_guest_base = 0;
char g_guest_name[64]{};
std::atomic<const uint32_t*> g_guest_func{nullptr};

#if !defined(_WIN32)
constexpr size_t kSignalCount = 5;
struct SignalSlot {
    int signal = 0;
    struct sigaction old_action{};
    bool installed = false;
};
std::array<SignalSlot, kSignalCount> g_signal_slots{};
bool g_signals_installed = false;
volatile sig_atomic_t g_in_handler = 0;
uintptr_t g_exe_base = 0;
#endif

const char* levelName(haldx_log_level level) {
    switch (level) {
    case HALDX_LOG_TRACE:
        return "TRACE";
    case HALDX_LOG_DEBUG:
        return "DEBUG";
    case HALDX_LOG_INFO:
        return "INFO";
    case HALDX_LOG_WARN:
        return "WARN";
    case HALDX_LOG_ERROR:
        return "ERROR";
    }
    return "INFO";
}

uint64_t epochMillis() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

void copyText(char* destination, size_t capacity, const char* source) {
    if (capacity == 0) {
        return;
    }
    if (source == nullptr) {
        destination[0] = '\0';
        return;
    }
    size_t index = 0;
    for (; index + 1 < capacity && source[index] != '\0'; ++index) {
        destination[index] = source[index];
    }
    destination[index] = '\0';
}

int formatEventLine(char* output, size_t capacity, const EventSlot& event) {
    if (output == nullptr || capacity == 0) {
        return 0;
    }
    const int written =
        std::snprintf(output, capacity, "%llu [%s] %s: %s\n",
                      static_cast<unsigned long long>(event.timestamp_ms), levelName(event.level),
                      event.category[0] != '\0' ? event.category : "general", event.message);
    if (written < 0) {
        output[0] = '\0';
        return 0;
    }
    if (std::cmp_greater_equal(static_cast<uint64_t>(written), static_cast<uint64_t>(capacity))) {
        return static_cast<int>(capacity - 1);
    }
    return written;
}

void appendSnapshot(char* output, uint32_t output_size, uint32_t& required, const char* text,
                    size_t length) {
    if (output != nullptr && output_size > 0 && required + 1 < output_size) {
        const uint32_t available = output_size - 1 - required;
        const size_t copy = length < available ? length : available;
        std::memcpy(output + required, text, copy);
    }
    required += static_cast<uint32_t>(length);
}

void resetStateLocked() {
    if (g_log != nullptr) {
        std::fclose(g_log);
        g_log = nullptr;
    }
    g_log_path[0] = '\0';
    g_crash_dir[0] = '\0';
    g_ring = kDefaultRing;
    g_events.fill(EventSlot{});
    g_head.store(0, std::memory_order_relaxed);
    g_total_events.store(0, std::memory_order_relaxed);
    g_capacity.store(0, std::memory_order_relaxed);
    g_guest_active.store(false, std::memory_order_relaxed);
    g_guest_host_base = 0;
    g_guest_host_size = 0;
    g_guest_base = 0;
    g_guest_name[0] = '\0';
    g_guest_func.store(nullptr, std::memory_order_relaxed);
}

void clearEventsLocked() {
    g_events.fill(EventSlot{});
    g_head.store(0, std::memory_order_relaxed);
    g_total_events.store(0, std::memory_order_relaxed);
    g_capacity.store(g_ring, std::memory_order_relaxed);
}

#if !defined(_WIN32)
void writeAll(int fd, const char* data, size_t size) {
    size_t offset = 0;
    while (offset < size) {
        const ssize_t written = ::write(fd, data + offset, size - offset);
        if (written <= 0) {
            return;
        }
        offset += static_cast<size_t>(written);
    }
}

struct AsyncLine {
    char* data = nullptr;
    size_t capacity = 0;
    size_t length = 0;

    void append(const char* text, size_t count) {
        if (data == nullptr || length >= capacity) {
            return;
        }
        const size_t room = capacity - length;
        const size_t copy = count < room ? count : room;
        for (size_t index = 0; index < copy; ++index) {
            data[length + index] = text[index];
        }
        length += copy;
    }

    void append(const char* text) {
        if (text == nullptr) {
            return;
        }
        size_t count = 0;
        while (text[count] != '\0') {
            ++count;
        }
        append(text, count);
    }

    void appendChar(char value) {
        append(&value, 1);
    }

    void appendUnsigned(uint64_t value) {
        char digits[24];
        size_t count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10U);
            value /= 10U;
        } while (value != 0U && count < sizeof(digits));
        while (count > 0) {
            appendChar(digits[--count]);
        }
    }

    void appendHex(uint64_t value) {
        static constexpr char kHex[] = "0123456789abcdef";
        append("0x");
        char digits[16];
        size_t count = 0;
        do {
            digits[count++] = kHex[value & 0xFU];
            value >>= 4U;
        } while (value != 0U && count < sizeof(digits));
        while (count > 0) {
            appendChar(digits[--count]);
        }
    }

    void flush(int fd) {
        writeAll(fd, data, length);
        length = 0;
    }
};

const char* signalName(int signal_number) {
    switch (signal_number) {
    case SIGSEGV:
        return "SIGSEGV";
    case SIGBUS:
        return "SIGBUS";
    case SIGABRT:
        return "SIGABRT";
    case SIGFPE:
        return "SIGFPE";
    case SIGILL:
        return "SIGILL";
    default:
        return "signal";
    }
}

int findMainProgram(struct dl_phdr_info* info, size_t /*size*/, void* data) {
    if (info == nullptr) {
        return 0;
    }
    if (info->dlpi_name == nullptr || info->dlpi_name[0] == '\0') {
        *static_cast<uintptr_t*>(data) = static_cast<uintptr_t>(info->dlpi_addr);
        return 1;
    }
    return 0;
}

uintptr_t executableBase() {
#if defined(__linux__)
    uintptr_t base = 0;
    ::dl_iterate_phdr(findMainProgram, &base);
    return base;
#else
    return 0;
#endif
}

uintptr_t faultInstructionPointer(void* context) {
#if defined(__linux__) && defined(__x86_64__)
    if (context != nullptr) {
        const auto* uc = static_cast<const ucontext_t*>(context);
        return static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RIP]);
    }
#elif defined(__linux__) && defined(__aarch64__)
    if (context != nullptr) {
        const auto* uc = static_cast<const ucontext_t*>(context);
        return static_cast<uintptr_t>(uc->uc_mcontext.pc);
    }
#else
    (void)context;
#endif
    return 0;
}

long currentTid() {
#if defined(__linux__)
    return ::syscall(SYS_gettid);
#else
    return static_cast<long>(::getpid());
#endif
}

bool buildCrashPath(char* output, size_t capacity) {
    AsyncLine line{.data = output, .capacity = capacity, .length = 0};
    if (g_crash_dir[0] == '\0') {
        return false;
    }
    line.append(g_crash_dir);
    if (line.length > 0 && g_crash_dir[line.length - 1] != '/') {
        line.appendChar('/');
    }
    line.append("crash-");
    line.appendUnsigned(static_cast<uint64_t>(::getpid()));
    line.append(".txt");
    line.appendChar('\0');
    return line.length < capacity;
}

void writeEventDump(int fd) {
    char line[640];
    const uint32_t head = g_head.load(std::memory_order_acquire);
    const uint32_t capacity = g_capacity.load(std::memory_order_acquire);
    if (capacity == 0) {
        return;
    }
    uint32_t count = head < capacity ? head : capacity;
    if (head > capacity) {
        count = capacity;
    }
    AsyncLine out{.data = line, .capacity = sizeof(line), .length = 0};
    out.append("events=");
    out.appendUnsigned(count);
    out.appendChar('\n');
    out.flush(fd);

    const uint32_t start = head > count ? head - count : 0;
    for (uint32_t index = start; index < head; ++index) {
        const EventSlot& event = g_events[index % capacity];
        char formatted[640];
        const int length = formatEventLine(formatted, sizeof(formatted), event);
        if (length > 0) {
            writeAll(fd, formatted, static_cast<size_t>(length));
        }
    }
}

uint32_t readGuestFunc() {
    const uint32_t* slot = g_guest_func.load(std::memory_order_relaxed);
    if (slot == nullptr) {
        return 0U;
    }
#if defined(__GNUC__) || defined(__clang__)
    return __atomic_load_n(slot, __ATOMIC_RELAXED);
#else
    return *slot;
#endif
}

void writeHostBacktrace(int fd) {
#if defined(HALDX_DIAG_HAVE_BACKTRACE)
    constexpr int kMaxFrames = 16;
    std::array<void*, kMaxFrames> frames{};
    const int count = ::backtrace(frames.data(), kMaxFrames);
    char line[512];
    AsyncLine out{.data = line, .capacity = sizeof(line), .length = 0};
    out.append("host_backtrace=");
    if (count <= 0) {
        out.append("unavailable\n");
        out.flush(fd);
        return;
    }
    for (int index = 0; index < count; ++index) {
        if (index > 0) {
            out.appendChar(' ');
        }
        out.appendHex(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(frames[index])));
    }
    out.appendChar('\n');
    out.flush(fd);
#else
    constexpr char kUnavailable[] = "host_backtrace=unavailable\n";
    writeAll(fd, kUnavailable, sizeof(kUnavailable) - 1);
#endif
}

constexpr unsigned kMaxCrashMaps = 48;

bool parseHexValue(const char*& cursor, const char* end, uint64_t& value) {
    value = 0;
    const char* start = cursor;
    while (cursor < end) {
        const char c = *cursor;
        unsigned digit = 0;
        if (c >= '0' && c <= '9') {
            digit = static_cast<unsigned>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = static_cast<unsigned>(c - 'a') + 10U;
        } else {
            break;
        }
        value = (value << 4U) | static_cast<uint64_t>(digit);
        ++cursor;
    }
    return cursor != start;
}

void writeMapLine(int fd, const char* line, size_t length, uintptr_t pc, uint64_t fault_addr,
                  unsigned& emitted) {
    if (length == 0 || emitted >= kMaxCrashMaps) {
        return;
    }
    const char* cursor = line;
    const char* end = line + length;
    uint64_t start = 0;
    uint64_t finish = 0;
    if (!parseHexValue(cursor, end, start) || cursor >= end || *cursor != '-') {
        return;
    }
    ++cursor;
    if (!parseHexValue(cursor, end, finish) || cursor >= end || *cursor != ' ') {
        return;
    }
    while (cursor < end && *cursor == ' ') {
        ++cursor;
    }
    if (end - cursor < 4) {
        return;
    }
    const char* perms = cursor;
    cursor += 4;
    for (int field = 0; field < 3; ++field) {
        while (cursor < end && *cursor == ' ') {
            ++cursor;
        }
        const char* field_start = cursor;
        while (cursor < end && *cursor != ' ') {
            ++cursor;
        }
        if (cursor == field_start) {
            return;
        }
    }
    while (cursor < end && *cursor == ' ') {
        ++cursor;
    }
    const char* path = cursor;
    auto path_length = static_cast<size_t>(end - cursor);
    if (path_length == 0) {
        path = "[anon]";
        path_length = 6;
    }
    const auto pc64 = static_cast<uint64_t>(pc);
    const bool executable = perms[2] == 'x';
    const bool holds_pc = pc != 0 && pc64 >= start && pc64 < finish;
    const bool holds_fault = fault_addr != 0 && fault_addr >= start && fault_addr < finish;
    if (!executable && !holds_pc && !holds_fault) {
        return;
    }
    char output[640];
    AsyncLine out{.data = output, .capacity = sizeof(output), .length = 0};
    out.append("map=");
    out.appendHex(start);
    out.appendChar('-');
    out.appendHex(finish);
    out.appendChar(' ');
    out.append(perms, 4);
    out.appendChar(' ');
    out.append(path, path_length);
    out.appendChar('\n');
    out.flush(fd);
    ++emitted;
}

void writeHostMaps(int fd, uintptr_t pc, uint64_t fault_addr) {
#if defined(__linux__)
    const int maps_fd = ::open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (maps_fd < 0) {
        constexpr char kUnavailable[] = "host_maps=unavailable\n";
        writeAll(fd, kUnavailable, sizeof(kUnavailable) - 1);
        return;
    }
    constexpr char kHeader[] = "host_maps:\n";
    writeAll(fd, kHeader, sizeof(kHeader) - 1);
    char line[512];
    size_t line_length = 0;
    bool overflow = false;
    unsigned emitted = 0;
    char buffer[2048];
    while (emitted < kMaxCrashMaps) {
        const ssize_t count = ::read(maps_fd, buffer, sizeof(buffer));
        if (count <= 0) {
            break;
        }
        for (ssize_t index = 0; index < count && emitted < kMaxCrashMaps; ++index) {
            const char c = buffer[index];
            if (c == '\n') {
                if (!overflow) {
                    writeMapLine(fd, line, line_length, pc, fault_addr, emitted);
                }
                line_length = 0;
                overflow = false;
            } else if (!overflow) {
                if (line_length + 1 < sizeof(line)) {
                    line[line_length++] = c;
                } else {
                    overflow = true;
                }
            }
        }
    }
    if (!overflow && emitted < kMaxCrashMaps) {
        writeMapLine(fd, line, line_length, pc, fault_addr, emitted);
    }
    ::close(maps_fd);
#else
    (void)pc;
    (void)fault_addr;
    constexpr char kUnavailable[] = "host_maps=unavailable\n";
    writeAll(fd, kUnavailable, sizeof(kUnavailable) - 1);
#endif
}

void handleFatalSignal(int signal_number, siginfo_t* info, void* context) {
    if (g_in_handler != 0) {
        ::raise(signal_number);
        ::_exit(128 + signal_number);
    }
    g_in_handler = 1;

    char path[1400];
    const bool has_path = buildCrashPath(path, sizeof(path));
    int fd = -1;
    if (has_path) {
        fd = ::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    }
    if (fd >= 0) {
        char line[640];
        AsyncLine out{.data = line, .capacity = sizeof(line), .length = 0};
        out.append("haldx crash summary\n");
        out.append("signal=");
        out.appendUnsigned(static_cast<uint64_t>(signal_number));
        out.append(" (");
        out.append(signalName(signal_number));
        out.append(") si_code=");
        out.appendUnsigned(info != nullptr ? static_cast<uint64_t>(info->si_code) : 0U);
        out.append(" pid=");
        out.appendUnsigned(static_cast<uint64_t>(::getpid()));
        out.append(" tid=");
        out.appendUnsigned(static_cast<uint64_t>(currentTid()));
        out.appendChar('\n');
        out.flush(fd);

        const bool has_fault_addr = signal_number == SIGSEGV || signal_number == SIGBUS ||
                                    signal_number == SIGILL || signal_number == SIGFPE;
        const uint64_t fault_addr =
            has_fault_addr && info != nullptr
                ? static_cast<uint64_t>(reinterpret_cast<uintptr_t>(info->si_addr))
                : 0U;
        const uintptr_t pc = faultInstructionPointer(context);
        out.append("fault_addr=");
        out.appendHex(fault_addr);
        out.appendChar('\n');
        out.append("host_pc=");
        out.appendHex(static_cast<uint64_t>(pc));
        out.append(" host_offset=");
        out.appendHex(static_cast<uint64_t>(pc >= g_exe_base ? pc - g_exe_base : pc));
        out.appendChar('\n');
        if (g_guest_active.load(std::memory_order_acquire)) {
            out.append("guest=");
            out.append(g_guest_name[0] != '\0' ? g_guest_name : "guest");
            out.append(" host_base=");
            out.appendHex(g_guest_host_base);
            out.append(" host_size=");
            out.appendHex(g_guest_host_size);
            out.append(" guest_base=");
            out.appendHex(g_guest_base);
            out.appendChar('\n');
            if (has_fault_addr && g_guest_host_size != 0 && fault_addr >= g_guest_host_base &&
                fault_addr - g_guest_host_base < g_guest_host_size) {
                out.append("guest_fault=");
                out.appendHex(g_guest_base + (fault_addr - g_guest_host_base));
                out.appendChar('\n');
            }
        }
        if (g_guest_func.load(std::memory_order_relaxed) != nullptr) {
            out.append("guest_func=");
            out.appendHex(readGuestFunc());
            out.appendChar('\n');
        }
        out.flush(fd);
        writeHostBacktrace(fd);
        writeHostMaps(fd, pc, fault_addr);
        writeEventDump(fd);
        ::close(fd);
    }
    ::raise(signal_number);
    ::_exit(128 + signal_number);
}

bool installSignalHandlers() {
    const std::array<int, kSignalCount> signals = {SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL};
    for (size_t index = 0; index < signals.size(); ++index) {
        const int signal_number = signals[index];
        struct sigaction action{};
        action.sa_sigaction = handleFatalSignal;
        action.sa_flags = SA_SIGINFO | SA_RESETHAND | SA_NODEFER;
        sigemptyset(&action.sa_mask);
        if (::sigaction(signal_number, &action, &g_signal_slots[index].old_action) != 0) {
            for (size_t restore = 0; restore < index; ++restore) {
                if (g_signal_slots[restore].installed) {
                    ::sigaction(g_signal_slots[restore].signal, &g_signal_slots[restore].old_action,
                                nullptr);
                    g_signal_slots[restore].installed = false;
                }
            }
            return false;
        }
        g_signal_slots[index].signal = signal_number;
        g_signal_slots[index].installed = true;
    }
    g_signals_installed = true;
    return true;
}

void restoreSignalHandlers() {
    if (!g_signals_installed) {
        return;
    }
    for (auto& slot : g_signal_slots) {
        if (slot.installed) {
            ::sigaction(slot.signal, &slot.old_action, nullptr);
            slot.installed = false;
        }
    }
    g_signals_installed = false;
}
#else
void restoreSignalHandlers() {}
bool installSignalHandlers() {
    return true;
}
#endif

bool ensureParentDirectory(const char* file_path) {
    if (file_path == nullptr || file_path[0] == '\0') {
        return true;
    }
    std::error_code error;
    const std::filesystem::path path(file_path);
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, error);
        if (error) {
            return false;
        }
    }
    return true;
}

bool ensureDirectory(const char* directory) {
    if (directory == nullptr || directory[0] == '\0') {
        return true;
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    return !error;
}

haldx_status diagInit(const haldx_diag_config* config) {
    if (config != nullptr &&
        config->struct_size < static_cast<uint32_t>(sizeof(haldx_diag_config))) {
        return HALDX_ERR_INVALID_ARGUMENT;
    }

    haldx_diag_shutdown();

    const char* log_path = config != nullptr ? config->log_path : nullptr;
    const char* crash_dir = config != nullptr ? config->crash_dir : nullptr;
    uint32_t ring_events = config != nullptr ? config->ring_events : 0U;
    const uint32_t flags = config != nullptr ? config->flags : 0U;
    if (ring_events == 0U) {
        ring_events = kDefaultRing;
    }
    if (ring_events > kMaxRing) {
        ring_events = kMaxRing;
    }
    if (log_path != nullptr && log_path[0] != '\0' && std::strlen(log_path) >= kPathMax) {
        return HALDX_ERR_INVALID_ARGUMENT;
    }
    if (crash_dir != nullptr && crash_dir[0] != '\0' && std::strlen(crash_dir) >= kPathMax) {
        return HALDX_ERR_INVALID_ARGUMENT;
    }
    if (!ensureParentDirectory(log_path) || !ensureDirectory(crash_dir)) {
        return HALDX_ERR_INTERNAL;
    }

    {
        std::scoped_lock lock(g_mutex);
        resetStateLocked();
        g_ring = ring_events;
        clearEventsLocked();
        if (log_path != nullptr && log_path[0] != '\0') {
            copyText(g_log_path, sizeof(g_log_path), log_path);
            g_log = std::fopen(g_log_path, "ab");
            if (g_log == nullptr) {
                resetStateLocked();
                return HALDX_ERR_INTERNAL;
            }
        }
        if (crash_dir != nullptr && crash_dir[0] != '\0') {
            copyText(g_crash_dir, sizeof(g_crash_dir), crash_dir);
            if (g_crash_dir[0] != '\0') {
                const size_t length = std::strlen(g_crash_dir);
                if (length > 0 && g_crash_dir[length - 1] == '/') {
                    g_crash_dir[length - 1] = '\0';
                }
            }
        }
        g_active = true;
#if !defined(_WIN32)
        if ((flags & HALDX_DIAG_FLAG_INSTALL_SIGNALS) != 0U) {
            g_exe_base = executableBase();
#if defined(HALDX_DIAG_HAVE_BACKTRACE)
            // Resolve libgcc's unwinder before a fatal signal needs it.
            void* warm_frame = nullptr;
            (void)::backtrace(&warm_frame, 1);
#endif
        }
#endif
    }

    if ((flags & HALDX_DIAG_FLAG_INSTALL_SIGNALS) != 0U && !installSignalHandlers()) {
        haldx_diag_shutdown();
        return HALDX_ERR_UNSUPPORTED;
    }
    return HALDX_OK;
}

void diagShutdown() {
    restoreSignalHandlers();
    std::scoped_lock lock(g_mutex);
    g_active = false;
    resetStateLocked();
}

void diagEmit(haldx_log_level level, const char* category, const char* message) {
    if (message == nullptr) {
        return;
    }
    std::scoped_lock lock(g_mutex);
    if (!g_active) {
        return;
    }
    const uint64_t timestamp = epochMillis();
    const uint32_t capacity = g_capacity.load(std::memory_order_relaxed);
    if (capacity == 0U) {
        return;
    }
    const uint32_t index = g_head.load(std::memory_order_relaxed) % capacity;
    EventSlot& slot = g_events[index];
    slot.timestamp_ms = timestamp;
    slot.level = level;
    copyText(slot.category, sizeof(slot.category), category);
    copyText(slot.message, sizeof(slot.message), message);
    const uint32_t next_head = g_head.load(std::memory_order_relaxed) + 1U;
    g_head.store(next_head, std::memory_order_release);
    g_total_events.fetch_add(1U, std::memory_order_relaxed);

    if (g_log != nullptr) {
        char line[640];
        const int length = formatEventLine(line, sizeof(line), slot);
        if (length > 0) {
            std::fwrite(line, 1, static_cast<size_t>(length), g_log);
            std::fflush(g_log);
        }
    }
}

haldx_status diagSetGuestFunc(const uint32_t* function_slot) {
    std::scoped_lock lock(g_mutex);
    if (!g_active) {
        return HALDX_ERR_UNSUPPORTED;
    }
    g_guest_func.store(function_slot, std::memory_order_release);
    return HALDX_OK;
}

haldx_status diagSetGuest(const haldx_diag_guest* guest) {
    if (guest == nullptr || guest->struct_size < static_cast<uint32_t>(sizeof(haldx_diag_guest))) {
        return HALDX_ERR_INVALID_ARGUMENT;
    }
    std::scoped_lock lock(g_mutex);
    if (!g_active) {
        return HALDX_ERR_UNSUPPORTED;
    }
    g_guest_active.store(false, std::memory_order_release);
    g_guest_host_base = guest->host_base;
    g_guest_host_size = guest->host_size;
    g_guest_base = guest->guest_base;
    copyText(g_guest_name, sizeof(g_guest_name), guest->name);
    g_guest_active.store(true, std::memory_order_release);
    return HALDX_OK;
}

uint32_t diagSnapshot(char* buffer, uint32_t buffer_size) {
    std::scoped_lock lock(g_mutex);
    if (buffer != nullptr && buffer_size > 0) {
        buffer[0] = '\0';
    }
    if (!g_active) {
        return 0;
    }
    const uint32_t capacity = g_capacity.load(std::memory_order_relaxed);
    if (capacity == 0U) {
        return 0;
    }
    const uint32_t head = g_head.load(std::memory_order_relaxed);
    const uint32_t count = head < capacity ? head : capacity;
    const uint32_t start = head > count ? head - count : 0;
    uint32_t required = 0;
    char line[640];
    for (uint32_t index = start; index < head; ++index) {
        const EventSlot& event = g_events[index % capacity];
        const int length = formatEventLine(line, sizeof(line), event);
        if (length > 0) {
            appendSnapshot(buffer, buffer_size, required, line, static_cast<size_t>(length));
        }
    }
    if (buffer != nullptr && buffer_size > 0) {
        const uint32_t terminator = required < buffer_size ? required : buffer_size - 1;
        buffer[terminator] = '\0';
    }
    return required;
}

} // namespace

extern "C" HALDX_API haldx_status haldx_diag_init(const haldx_diag_config* config) {
    try {
        return diagInit(config);
    } catch (...) {
        return HALDX_ERR_INTERNAL;
    }
}

extern "C" HALDX_API void haldx_diag_shutdown(void) {
    try {
        diagShutdown();
    } catch (...) { // NOLINT(bugprone-empty-catch)
    }
}

extern "C" HALDX_API void haldx_diag_emit(haldx_log_level level, const char* category,
                                          const char* message) {
    try {
        diagEmit(level, category, message);
    } catch (...) { // NOLINT(bugprone-empty-catch)
    }
}

extern "C" HALDX_API haldx_status haldx_diag_set_guest(const haldx_diag_guest* guest) {
    try {
        return diagSetGuest(guest);
    } catch (...) {
        return HALDX_ERR_INTERNAL;
    }
}

extern "C" HALDX_API haldx_status haldx_diag_set_guest_func(const uint32_t* function_slot) {
    try {
        return diagSetGuestFunc(function_slot);
    } catch (...) {
        return HALDX_ERR_INTERNAL;
    }
}

extern "C" HALDX_API uint64_t haldx_diag_event_count(void) {
    return g_total_events.load(std::memory_order_relaxed);
}

extern "C" HALDX_API uint32_t haldx_diag_snapshot(char* buffer, uint32_t buffer_size) {
    try {
        return diagSnapshot(buffer, buffer_size);
    } catch (...) {
        if (buffer != nullptr && buffer_size > 0) {
            buffer[0] = '\0';
        }
        return 0;
    }
}
