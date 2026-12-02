// SPDX-License-Identifier: MIT
#ifndef HALDX_DYNAMIC_LIBRARY_H
#define HALDX_DYNAMIC_LIBRARY_H

#include <string>
#include <string_view>

namespace haldx {

/* Minimal cross-platform wrapper around dlopen/LoadLibrary. Non-copyable,
 * movable. An open library owns its handle; close() releases it. */
class DynamicLibrary {
public:
    DynamicLibrary() = default;
    ~DynamicLibrary();

    DynamicLibrary(const DynamicLibrary&) = delete;
    DynamicLibrary& operator=(const DynamicLibrary&) = delete;

    DynamicLibrary(DynamicLibrary&& other) noexcept;
    DynamicLibrary& operator=(DynamicLibrary&& other) noexcept;

    bool open(std::string_view path, std::string& error);
    void close();
    [[nodiscard]] void* symbol(std::string_view name) const;
    [[nodiscard]] bool is_open() const {
        return handle_ != nullptr;
    }

private:
    void* handle_ = nullptr;
};

} // namespace haldx

#endif // HALDX_DYNAMIC_LIBRARY_H
