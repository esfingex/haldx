// SPDX-License-Identifier: MIT
// NOLINTBEGIN
#ifndef HALDX_RUNTIME_THUNK_CODE_GUARD_H
#define HALDX_RUNTIME_THUNK_CODE_GUARD_H

#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

// Protects the Rust dynamic-thunk decoder cache (keyed only by callback start
// VA in older libgraphics_cache.so builds) from replaying stale bytecode when
// the game frees and reuses a generated callback buffer. The first call at a
// VA captures the exact interpreter-decoded byte range; the fast engine is
// only allowed while those bytes remain identical. Once they change, the VA
// stays on the C++ interpreter for the rest of the process.
class ThunkCodeGuard {
public:
    enum class Decision : uint8_t { InterpretFirst, UseFast, InterpretOnly };
    struct Result {
        Decision decision;
        bool codeChanged;
    };

    // bytesAt(start, length) returns nullptr when that range is unreadable.
    template <typename BytesAt> Result beforeCall(uint32_t start, BytesAt&& bytesAt) {
        std::lock_guard<std::mutex> lock(mutex_);
        Entry& entry = entries_[start];
        if (entry.state == State::Stale)
            return {Decision::InterpretOnly, false};
        if (entry.bytes.empty())
            return {Decision::InterpretFirst, false};
        const uint8_t* current = bytesAt(start, entry.bytes.size());
        if (current && std::memcmp(current, entry.bytes.data(), entry.bytes.size()) == 0) {
            if (entry.state == State::Fresh)
                entry.state = State::RustCached;
            return {Decision::UseFast, false};
        }
        const bool wasCached = entry.state == State::RustCached;
        entry.state = State::Stale;
        return {Decision::InterpretOnly, wasCached};
    }

    void remember(uint32_t start, const uint8_t* bytes, uint32_t length) {
        if (!bytes || !length)
            return;
        std::lock_guard<std::mutex> lock(mutex_);
        Entry& entry = entries_[start];
        if (entry.state != State::Fresh)
            return;
        entry.bytes.assign(bytes, bytes + length);
    }

    void fastFailed(uint32_t start) {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_[start].state = State::Stale;
    }

private:
    enum class State : uint8_t { Fresh, RustCached, Stale };
    struct Entry {
        State state = State::Fresh;
        std::vector<uint8_t> bytes;
    };
    std::mutex mutex_;
    std::map<uint32_t, Entry> entries_;
};
#endif /* HALDX_RUNTIME_THUNK_CODE_GUARD_H */
// NOLINTEND
