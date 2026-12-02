// SPDX-License-Identifier: MIT
#include "core/log.h"

#include <string>

namespace haldx {

void Logger::log(haldx_log_level level, std::string_view message) const {
    if (fn_ == nullptr) {
        return;
    }
    try {
        const std::string text(message);
        fn_(user_, level, text.c_str());
    } catch (...) { // NOLINT(bugprone-empty-catch)
        // Logging must never take the console down.
    }
}

} // namespace haldx
