// SPDX-License-Identifier: MIT
// NOLINTBEGIN
#ifndef HALDX_RUNTIME_GUEST_BRIDGE_ARENA_H
#define HALDX_RUNTIME_GUEST_BRIDGE_ARENA_H

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <haldx/runtime/guest_memory.h>
#include <initializer_list>
#include <map>
#include <utility>

// Runtime-owned guest allocations (D3D9 COM wrapper objects/vtables and lock
// staging buffers) must not share GuestHeaps. The game heap reuses freed
// blocks aggressively; putting synthetic COM vtables there can overwrite a
// stale game pointer with 0x7e00xxxx method tokens, turning a stale reference
// into a SIGSEGV when the game dereferences it as data. Windows keeps the real
// D3D9 COM vtables in d3d9.dll, outside the game's heap.
class GuestBridgeArena {
    using Region = std::pair<uint32_t, uint32_t>;

    GuestMemory& memory_;
    std::map<uint32_t, uint32_t> free_;
    std::map<uint32_t, uint32_t> blocks_;

public:
    GuestBridgeArena(GuestMemory& memory, std::initializer_list<Region> regions) : memory_(memory) {
        for (const auto& [base, size] : regions)
            if (size)
                free_[base] = size;
    }

    uint32_t alloc(uint32_t bytes) {
        if (!bytes)
            bytes = 1;
        const uint64_t capacity = (uint64_t(bytes) + 15u) & ~uint64_t(15);
        if (capacity > UINT32_MAX)
            return 0;
        auto slot = std::find_if(free_.begin(), free_.end(),
                                 [&](const auto& entry) { return entry.second >= capacity; });
        if (slot == free_.end())
            return 0;
        const uint32_t address = slot->first;
        const uint32_t remaining = slot->second - static_cast<uint32_t>(capacity);
        memory_.commit(address, capacity);
        free_.erase(slot);
        if (remaining)
            free_[address + static_cast<uint32_t>(capacity)] = remaining;
        blocks_[address] = static_cast<uint32_t>(capacity);
        std::memset(memory_.address(address, capacity), 0, capacity);
        return address;
    }

    bool free(uint32_t address) {
        if (!address)
            return true;
        auto block = blocks_.find(address);
        if (block == blocks_.end())
            return false;
        uint32_t base = address;
        uint32_t capacity = block->second;
        blocks_.erase(block);
        auto next = free_.lower_bound(base);
        if (next != free_.begin()) {
            auto before = std::prev(next);
            if (uint64_t(before->first) + before->second == base) {
                base = before->first;
                capacity += before->second;
                free_.erase(before);
            }
        }
        next = free_.lower_bound(base);
        if (next != free_.end() && uint64_t(base) + capacity == next->first) {
            capacity += next->second;
            free_.erase(next);
        }
        free_[base] = capacity;
        return true;
    }

    uint32_t size(uint32_t address) const {
        auto block = blocks_.find(address);
        return block == blocks_.end() ? UINT32_MAX : block->second;
    }
};
#endif /* HALDX_RUNTIME_GUEST_BRIDGE_ARENA_H */
// NOLINTEND
