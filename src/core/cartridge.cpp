// SPDX-License-Identifier: MIT
#include "core/cartridge.h"

#include <cstdint>
#include <cstring>
#include <exception>

namespace haldx {
namespace {

constexpr const char* kEmpty = "";

} // namespace

haldx_status Cartridge::load(std::string_view path, haldx_ctx* ctx, std::string& error,
                             const char* expected_id) {
    if (desc_ != nullptr) {
        error = "a cartridge is already loaded";
        return HALDX_ERR_ALREADY_LOADED;
    }
    if (!library_.open(path, error)) {
        return HALDX_ERR_CARTRIDGE_LOAD;
    }

    void* entry = library_.symbol(HALDX_CARTRIDGE_ENTRY);
    if (entry == nullptr) {
        error = "cartridge entry point " HALDX_CARTRIDGE_ENTRY " not found";
        library_.close();
        return HALDX_ERR_CARTRIDGE_SYMBOL;
    }

    const haldx_cartridge_desc* desc = nullptr;
    try {
        const auto get_desc = reinterpret_cast<haldx_cartridge_get_desc_fn>(entry);
        desc = get_desc();
    } catch (...) {
        error = "haldx_cartridge_get_desc threw an exception";
        library_.close();
        return HALDX_ERR_CARTRIDGE_FAILED;
    }

    if (desc == nullptr) {
        error = "haldx_cartridge_get_desc returned NULL";
        library_.close();
        return HALDX_ERR_CARTRIDGE_ABI;
    }
    if (desc->struct_size < static_cast<uint32_t>(sizeof(haldx_cartridge_desc))) {
        error = "cartridge descriptor is older/smaller than the host ABI";
        library_.close();
        return HALDX_ERR_CARTRIDGE_ABI;
    }
    if (desc->id == nullptr || desc->tick == nullptr) {
        error = "cartridge descriptor is missing id or tick";
        library_.close();
        return HALDX_ERR_CARTRIDGE_ABI;
    }
    if (expected_id != nullptr && expected_id[0] != '\0' &&
        std::strcmp(desc->id, expected_id) != 0) {
        error = "cartridge manifest id '" + std::string(expected_id) +
                "' does not match descriptor id '" + desc->id + "'";
        library_.close();
        return HALDX_ERR_CARTRIDGE_ABI;
    }

    desc_ = desc;
    run_fn_ = reinterpret_cast<int (*)(haldx_ctx*)>(library_.symbol(HALDX_CARTRIDGE_RUN_ENTRY));
    if (desc_->init != nullptr) {
        haldx_status status = HALDX_OK;
        try {
            status = desc_->init(desc_->user, ctx);
        } catch (...) {
            error = "cartridge init threw an exception";
            desc_ = nullptr;
            library_.close();
            return HALDX_ERR_CARTRIDGE_FAILED;
        }
        if (status != HALDX_OK) {
            error = "cartridge init failed";
            desc_ = nullptr;
            library_.close();
            return status;
        }
    }
    initialized_ = true;
    return HALDX_OK;
}

void Cartridge::unload(haldx_ctx* ctx) {
    if (desc_ == nullptr) {
        return;
    }
    if (initialized_ && desc_->shutdown != nullptr) {
        try {
            desc_->shutdown(desc_->user, ctx);
        } catch (...) { // NOLINT(bugprone-empty-catch)
            // A cartridge must not throw; swallow here so unload always finishes.
        }
    }
    desc_ = nullptr;
    run_fn_ = nullptr;
    initialized_ = false;
    library_.close();
}

haldx_status Cartridge::tick(haldx_ctx* ctx, double dt_seconds) {
    if (desc_ == nullptr || desc_->tick == nullptr) {
        return HALDX_ERR_NO_CARTRIDGE;
    }
    try {
        return desc_->tick(desc_->user, ctx, dt_seconds);
    } catch (...) {
        return HALDX_ERR_CARTRIDGE_FAILED;
    }
}

haldx_status Cartridge::run_interactive(haldx_ctx* ctx, int& exit_code) {
    if (desc_ == nullptr) {
        return HALDX_ERR_NO_CARTRIDGE;
    }
    if (run_fn_ == nullptr) {
        return HALDX_ERR_UNSUPPORTED;
    }
    try {
        exit_code = run_fn_(ctx);
        return HALDX_OK;
    } catch (...) {
        return HALDX_ERR_CARTRIDGE_FAILED;
    }
}

const char* Cartridge::id() const {
    return desc_ != nullptr && desc_->id != nullptr ? desc_->id : kEmpty;
}

const char* Cartridge::name() const {
    return desc_ != nullptr && desc_->name != nullptr ? desc_->name : kEmpty;
}

const char* Cartridge::version() const {
    return desc_ != nullptr && desc_->version != nullptr ? desc_->version : kEmpty;
}

} // namespace haldx
