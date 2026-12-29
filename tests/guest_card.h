// The guest's memory as src/runtime_memory.c keeps it, and what a graphics card is given of it: a buffer's address has 40
// bits, and only what lies in the guest's mappings is copied (MemoryManager::ClampRangeSize and CopySparseMemory).
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

#include "wide_view.h"

extern "C" {
void* runtime_memory_port_map(uint64_t size);
int runtime_memory_is_mapped(uintptr_t address, uint64_t size);
uint64_t runtime_memory_port_reads(void);
uint64_t runtime_memory_unmapped_reads(void);
uint64_t runtime_memory_clamp(uintptr_t address, uint64_t size);
int runtime_memory_region(uintptr_t address, uintptr_t* start, uintptr_t* end, int* mapped);
uint64_t runtime_memory_flexible_available(void);
}

namespace card {

inline constexpr uint64_t kAddresses = uint64_t(1) << 40;

// The product never gives such memory back; the tests use theirs again, zeroed.
inline std::multimap<uint64_t, void*>& Spare() {
    static auto* const spare = new std::multimap<uint64_t, void*>;
    return *spare;
}
inline uint64_t Rounded(uint64_t size) { return (std::max<uint64_t>(size, 1) + 0x3fff) & ~uint64_t(0x3fff); }
inline void* Block(uint64_t size) {
    size = Rounded(size);
    const auto found = Spare().find(size);
    void* block = nullptr;
    if (found != Spare().end()) {
        block = found->second;
        Spare().erase(found);
        std::memset(block, 0, size);
    } else {
        block = runtime_memory_port_map(size);
    }
    if (!block) throw std::runtime_error("no guest memory for the test");
    return block;
}
inline void Give(void* block, uint64_t size) { Spare().emplace(Rounded(size), block); }

// Words in the guest's memory, as the game's files lie there.
class Words {
public:
    Words() = default;
    explicit Words(size_t count) { assign(count, 0); }
    ~Words() { Release(); }
    Words(const Words&) = delete;
    Words& operator=(const Words&) = delete;
    void assign(size_t count, uint64_t value) {
        Release();
        data_ = static_cast<uint64_t*>(Block(count * 8));
        count_ = count;
        std::fill_n(data_, count, value);
    }
    uint64_t* data() { return data_; }
    const uint64_t* data() const { return data_; }
    size_t size() const { return count_; }

private:
    void Release() {
        if (data_) Give(data_, count_ * 8);
        data_ = nullptr;
    }
    uint64_t* data_ = nullptr;
    size_t count_ = 0;
};

// What the title takes, until the scenario ends.
inline std::vector<std::pair<void*, uint64_t>> taken;
inline int asked = 0;
inline void* Take(uint64_t size) {
    ++asked;
    taken.emplace_back(Block(size), size);
    return taken.back().first;
}
inline void Recycle() {
    for (const auto& [block, size] : taken) Give(block, size);
    taken.clear();
    asked = 0;
}
inline int Drawable(const void* start, uint64_t size) {
    const uint64_t at = reinterpret_cast<uintptr_t>(start);
    return at < kAddresses && size <= kAddresses - at && runtime_memory_is_mapped(at, size);
}
// The hooks get the same memory as in the game.
inline void Connect(uint64_t (*reads)(void) = nullptr) {
    wide_view_set_memory_map(runtime_memory_is_mapped);
    wide_view_set_card_memory(Take, reads);
}

// Copies what the card is given from an address, zeros for the rest. How many bytes there were.
inline uint64_t Given(uint64_t address, void* out, uint64_t size) {
    address &= kAddresses - 1;
    std::memset(out, 0, size);
    const uint64_t there = runtime_memory_clamp(address, size);
    for (uint64_t done = 0; done < there;) {
        uintptr_t start = 0, end = 0;
        int mapped = 0;
        if (!runtime_memory_region(address + done, &start, &end, &mapped) || !mapped) break;
        const uint64_t part = std::min<uint64_t>(there - done, end - (address + done));
        std::memcpy(static_cast<uint8_t*>(out) + done, reinterpret_cast<const void*>(address + done), part);
        done += part;
    }
    return there;
}

} // namespace card
