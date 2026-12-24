// SPDX-License-Identifier: MIT
#ifndef HALDX_CORE_CARTRIDGE_H
#define HALDX_CORE_CARTRIDGE_H

#include "core/dynamic_library.h"
#include "haldx/cartridge.h"

#include <string>
#include <string_view>

namespace haldx {

/* Owns the cartridge shared library and its descriptor. load() validates the
 * descriptor and runs init(); unload() runs shutdown() and releases the
 * library. Must be used from the context thread. */
class Cartridge {
public:
    Cartridge() = default;
    ~Cartridge() = default;

    Cartridge(const Cartridge&) = delete;
    Cartridge& operator=(const Cartridge&) = delete;

    haldx_status load(std::string_view path, haldx_ctx* ctx, std::string& error,
                      const char* expected_id = nullptr);
    void unload(haldx_ctx* ctx);

    haldx_status tick(haldx_ctx* ctx, double dt_seconds);
    haldx_status run_interactive(haldx_ctx* ctx, int& exit_code);

    [[nodiscard]] bool is_loaded() const {
        return desc_ != nullptr;
    }
    [[nodiscard]] const char* id() const;
    [[nodiscard]] const char* name() const;
    [[nodiscard]] const char* version() const;

private:
    DynamicLibrary library_;
    const haldx_cartridge_desc* desc_ = nullptr;
    int (*run_fn_)(haldx_ctx*) = nullptr;
    bool initialized_ = false;
};

} // namespace haldx

#endif // HALDX_CORE_CARTRIDGE_H
