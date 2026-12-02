// SPDX-License-Identifier: MIT
#include "core/dynamic_library.h"

#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <filesystem>
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace haldx {

DynamicLibrary::~DynamicLibrary() {
    close();
}

DynamicLibrary::DynamicLibrary(DynamicLibrary&& other) noexcept : handle_(other.handle_) {
    other.handle_ = nullptr;
}

DynamicLibrary& DynamicLibrary::operator=(DynamicLibrary&& other) noexcept {
    if (this != &other) {
        close();
        handle_ = other.handle_;
        other.handle_ = nullptr;
    }
    return *this;
}

bool DynamicLibrary::open(std::string_view path, std::string& error) {
    close();
    if (path.empty()) {
        error = "empty library path";
        return false;
    }

#if defined(_WIN32)
    // LoadLibraryW keeps non-ASCII paths working on Windows.
    const std::filesystem::path native_path{std::string(path)};
    handle_ = reinterpret_cast<void*>(LoadLibraryW(native_path.c_str()));
    if (handle_ == nullptr) {
        error = "LoadLibrary failed with error " + std::to_string(GetLastError());
        return false;
    }
#else
    const std::string native_path(path);
    handle_ = dlopen(native_path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (handle_ == nullptr) {
        const char* message = dlerror();
        error = message != nullptr ? message : "dlopen failed";
        return false;
    }
#endif
    return true;
}

void DynamicLibrary::close() {
    if (handle_ == nullptr) {
        return;
    }
#if defined(_WIN32)
    FreeLibrary(reinterpret_cast<HMODULE>(handle_));
#else
    dlclose(handle_);
#endif
    handle_ = nullptr;
}

void* DynamicLibrary::symbol(std::string_view name) const {
    if (handle_ == nullptr || name.empty()) {
        return nullptr;
    }
#if defined(_WIN32)
    const std::string symbol_name(name);
    FARPROC address = GetProcAddress(reinterpret_cast<HMODULE>(handle_), symbol_name.c_str());
    return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(address));
#else
    const std::string symbol_name(name);
    return dlsym(handle_, symbol_name.c_str());
#endif
}

} // namespace haldx
