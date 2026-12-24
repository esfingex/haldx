// SPDX-License-Identifier: MIT
// NOLINTBEGIN
#ifndef HALDX_RUNTIME_RUNTIME_LOG_H
#define HALDX_RUNTIME_RUNTIME_LOG_H
#ifdef __ANDROID__
#include <android/log.h>
#else
#include <cstdarg>
#include <cstdio>
constexpr int ANDROID_LOG_INFO = 4, ANDROID_LOG_WARN = 5, ANDROID_LOG_ERROR = 6;
#endif
#include <cctype>
#include <cstdlib>
#include <cstring>

inline int runtimeLogThreshold() {
    static const int threshold = [] {
        const char* value = std::getenv("HALDX_LOG_LEVEL");
        if (value == nullptr || *value == '\0') {
            return ANDROID_LOG_INFO;
        }
        char lowered[32];
        size_t length = 0;
        while (value[length] != '\0' && length + 1 < sizeof(lowered)) {
            lowered[length] =
                static_cast<char>(std::tolower(static_cast<unsigned char>(value[length])));
            ++length;
        }
        lowered[length] = '\0';
        if (std::strcmp(lowered, "quiet") == 0 || std::strcmp(lowered, "error") == 0) {
            return ANDROID_LOG_ERROR;
        }
        if (std::strcmp(lowered, "warn") == 0 || std::strcmp(lowered, "warning") == 0) {
            return ANDROID_LOG_WARN;
        }
        if (std::strcmp(lowered, "debug") == 0 || std::strcmp(lowered, "verbose") == 0 ||
            std::strcmp(lowered, "trace") == 0) {
            return 0;
        }
        return ANDROID_LOG_INFO;
    }();
    return threshold;
}

inline int runtimeLog(int priority, const char* tag, const char* format, ...) {
    if (priority < runtimeLogThreshold()) {
        return 0;
    }
    va_list args;
    va_start(args, format);
#ifdef __ANDROID__
    const int result = __android_log_vprint(priority, tag, format, args);
#else
    std::fprintf(stderr, "[%s] ", tag != nullptr ? tag : "?");
    const int result = std::vfprintf(stderr, format, args);
    std::fputc('\n', stderr);
#endif
    va_end(args);
    return result;
}
#define NFS_RUNTIME_LOG runtimeLog
#define HALDX_RUNTIME_LOG runtimeLog
#endif /* HALDX_RUNTIME_RUNTIME_LOG_H */
// NOLINTEND
