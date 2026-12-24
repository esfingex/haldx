// SPDX-License-Identifier: MIT
// NOLINTBEGIN
// Standalone self-test for the dedicated D3D9 guest bridge arena.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <haldx/runtime/guest_bridge_arena.h>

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
    GuestMemory memory;
    GuestBridgeArena arena(memory, {{0x10000000u, 0x100u}, {0x20000000u, 0x100u}});

    const uint32_t a = arena.alloc(17);
    check(a == 0x10000000u, "first allocation should start at the first region");
    check(arena.size(a) == 32, "allocation capacity should be 16-byte aligned");
    check(memory.writable(a, 32), "allocation should be committed writable");
    unsigned char* bytes = static_cast<unsigned char*>(memory.address(a, 32));
    for (unsigned i = 0; i < 32; ++i)
        check(bytes[i] == 0, "allocation should be zeroed");
    std::memset(bytes, 0xa5, 32);

    const uint32_t b = arena.alloc(128);
    check(b == 0x10000020u, "second allocation should follow the first");
    const uint32_t c = arena.alloc(128);
    check(c == 0x20000000u, "region switch should use the second region");

    check(!arena.free(0x30000000u), "free should reject unknown blocks");
    check(arena.free(0), "free(NULL) should succeed");
    check(arena.free(a), "free should release a block");
    check(!arena.free(a), "double free should fail");
    check(arena.size(a) == UINT32_MAX, "freed block size should be unknown");

    const uint32_t reused = arena.alloc(32);
    check(reused == a, "freed block should be reused");
    bytes = static_cast<unsigned char*>(memory.address(reused, 32));
    for (unsigned i = 0; i < 32; ++i)
        check(bytes[i] == 0, "reused block should be zeroed");

    check(arena.free(reused), "free reused block");
    check(arena.free(b), "free second block");
    check(arena.free(c), "free second-region block");
    const uint32_t whole = arena.alloc(0x100);
    check(whole == 0x10000000u, "coalesced free region should be reusable whole");
    check(arena.size(whole) == 0x100, "coalesced capacity should be exact");
    check(arena.alloc(1) == 0x20000000u, "second region should still be available");
    check(arena.alloc(0x100) == 0, "exhausted arena should reject allocation");

    if (failures) {
        std::fprintf(stderr, "bridge arena: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("ok: bridge arena allocation, zeroing, reuse, coalescing and regions\n");
    return 0;
}
// NOLINTEND
