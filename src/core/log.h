// SPDX-License-Identifier: MIT
#ifndef HALDX_LOG_H
#define HALDX_LOG_H

#include "haldx/hal.h"

#include <string_view>

namespace haldx {

class Logger {
public:
    Logger() = default;
    Logger(haldx_log_fn fn, void* user) : fn_(fn), user_(user) {}

    void log(haldx_log_level level, std::string_view message) const;

private:
    haldx_log_fn fn_ = nullptr;
    void* user_ = nullptr;
};

} // namespace haldx

#endif // HALDX_LOG_H
