// SPDX-License-Identifier: MIT
// NOLINTBEGIN
// Standalone regression test for the C++ thunk code snapshot guard.
#include <cstdint>
#include <cstdio>
#include <haldx/runtime/thunk_code_guard.h>
#include <vector>

namespace {
int failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}
} // namespace

int main() {
    constexpr uint32_t start = 0x10f36778u;
    std::vector<uint8_t> code(32, 0x11);
    ThunkCodeGuard guard;
    auto bytesAt = [&](uint32_t address, size_t length) -> const uint8_t* {
        if (address != start || length > code.size())
            return nullptr;
        return code.data();
    };

    auto first = guard.beforeCall(start, bytesAt);
    check(first.decision == ThunkCodeGuard::Decision::InterpretFirst,
          "first encounter must run the interpreter to capture exact code length");
    check(!first.codeChanged, "first encounter is not a stale-cache change");

    guard.remember(start, code.data(), static_cast<uint32_t>(code.size()));
    auto fast = guard.beforeCall(start, bytesAt);
    check(fast.decision == ThunkCodeGuard::Decision::UseFast,
          "unchanged code may use the fast Rust engine");

    code[3] = 0x22;
    auto changed = guard.beforeCall(start, bytesAt);
    check(changed.decision == ThunkCodeGuard::Decision::InterpretOnly,
          "modified code at the same VA must use the interpreter");
    check(changed.codeChanged, "transition from Rust cache must report codeChanged");

    guard.remember(start, code.data(), static_cast<uint32_t>(code.size()));
    auto stale = guard.beforeCall(start, bytesAt);
    check(stale.decision == ThunkCodeGuard::Decision::InterpretOnly,
          "a stale VA must never return to the fast cache");

    ThunkCodeGuard failedGuard;
    std::vector<uint8_t> other(16, 0x33);
    auto otherAt = [&](uint32_t address, size_t length) -> const uint8_t* {
        if (address != start || length != other.size())
            return nullptr;
        return other.data();
    };
    auto firstOther = failedGuard.beforeCall(start, otherAt);
    check(firstOther.decision == ThunkCodeGuard::Decision::InterpretFirst,
          "fresh guard must capture the first callback");
    failedGuard.remember(start, other.data(), static_cast<uint32_t>(other.size()));
    auto ready = failedGuard.beforeCall(start, otherAt);
    check(ready.decision == ThunkCodeGuard::Decision::UseFast, "unchanged snapshot should be fast");
    failedGuard.fastFailed(start);
    auto failed = failedGuard.beforeCall(start, otherAt);
    check(failed.decision == ThunkCodeGuard::Decision::InterpretOnly,
          "fast-engine failure must leave the VA on the interpreter");

    if (failures) {
        std::fprintf(stderr, "thunk guard: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("ok: thunk code snapshot guard detects reused generated callbacks\n");
    return 0;
}
// NOLINTEND
