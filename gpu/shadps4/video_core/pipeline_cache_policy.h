// SPDX-License-Identifier: GPL-2.0-or-later
// tsr: the Vulkan-independent rules of the persistent pipeline cache: blob integrity, when pipelines
// may build in parallel, and what a failed creation leads to.

#pragma once

#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace PipelineCachePolicy {

/// Largest blob the cache reads; bounds every allocation made from a file's size.
constexpr std::size_t MaxBlobBytes = 64u * 1024 * 1024;

inline std::uint64_t Fnv1a(std::span<const std::uint8_t> bytes) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const auto byte : bytes) {
        hash = (hash ^ byte) * 0x100000001b3ull;
    }
    return hash;
}

namespace Detail {
template <typename T>
void Append(std::vector<std::uint8_t>& bytes, const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    const auto* p = reinterpret_cast<const std::uint8_t*>(&value);
    bytes.insert(bytes.end(), p, p + sizeof(value));
}
template <typename T>
T At(std::span<const std::uint8_t> bytes, std::size_t offset) {
    T value;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}
} // namespace Detail

constexpr std::uint32_t SealMagic = 0x42525354; // "TSRB"
constexpr std::size_t SealSize = 16;

/// Appends magic, payload size and checksum.
inline void Seal(std::vector<std::uint8_t>& bytes) {
    const auto size = std::uint32_t(bytes.size());
    const auto hash = Fnv1a(bytes);
    Detail::Append(bytes, SealMagic);
    Detail::Append(bytes, size);
    Detail::Append(bytes, hash);
}

/// Unsealed: written by 0.1.0, or cut before its seal. Its reader still has to check the contents.
enum class BlobState { Intact, Unsealed, Corrupt };

/// Strips an intact seal; otherwise the bytes stay as they are.
inline BlobState Unseal(std::vector<std::uint8_t>& bytes) {
    if (bytes.size() > MaxBlobBytes + SealSize) {
        return BlobState::Corrupt;
    }
    if (bytes.size() < SealSize) {
        return BlobState::Unsealed;
    }
    const std::size_t payload = bytes.size() - SealSize;
    const std::span<const std::uint8_t> all{bytes};
    if (Detail::At<std::uint32_t>(all, payload) != SealMagic) {
        return BlobState::Unsealed;
    }
    if (Detail::At<std::uint32_t>(all, payload + 4) != payload ||
        Detail::At<std::uint64_t>(all, payload + 8) != Fnv1a(all.first(payload))) {
        return BlobState::Corrupt;
    }
    bytes.resize(payload);
    return BlobState::Intact;
}

/// A whole SPIR-V module: the header, then instructions that end exactly at the end with
/// OpFunctionEnd. A cut module never passes.
inline bool IsWholeSpirv(std::span<const std::uint32_t> words) {
    constexpr std::uint32_t Magic = 0x07230203;
    constexpr std::size_t HeaderWords = 5;
    constexpr std::uint32_t OpFunctionEnd = 56;
    if (words.size() <= HeaderWords || words[0] != Magic) {
        return false;
    }
    std::uint32_t opcode = 0;
    for (std::size_t at = HeaderWords; at < words.size();) {
        const std::size_t count = words[at] >> 16;
        if (!count || count > words.size() - at) {
            return false;
        }
        opcode = words[at] & 0xffff;
        at += count;
    }
    return opcode == OpFunctionEnd;
}

/// The GPU and driver a pipeline failed on.
struct GpuIdentity {
    std::uint32_t vendor_id{};
    std::uint32_t device_id{};
    std::uint32_t driver_id{};
    std::uint32_t driver_version{};
    std::uint32_t api_version{};
    bool operator==(const GpuIdentity&) const = default;
};

constexpr std::uint32_t SerialRecordMagic = 0x57525354; // "TSRW"
constexpr std::uint32_t SerialRecordVersion = 1;

/// Kept after a pipeline that failed in a parallel build was built alone.
inline std::vector<std::uint8_t> EncodeSerialRecord(const GpuIdentity& gpu) {
    std::vector<std::uint8_t> bytes;
    Detail::Append(bytes, SerialRecordMagic);
    Detail::Append(bytes, SerialRecordVersion);
    Detail::Append(bytes, gpu);
    return bytes;
}

/// True only on the exact GPU and driver of the record: a driver update gets parallel builds back.
inline bool NeedsSerialBuilds(std::span<const std::uint8_t> record, const GpuIdentity& gpu) {
    return record.size() == 8 + sizeof(GpuIdentity) &&
           Detail::At<std::uint32_t>(record, 0) == SerialRecordMagic &&
           Detail::At<std::uint32_t>(record, 4) == SerialRecordVersion &&
           Detail::At<GpuIdentity>(record, 8) == gpu;
}

/// Pipelines build in parallel until EnableSerial, then one at a time, the game's own first.
class BuildGate {
public:
    enum class Kind { Warmup, Game };

    class Slot {
    public:
        Slot(BuildGate& gate_, Kind kind) : gate{gate_}, ticket{gate_.Enter(kind)} {}
        ~Slot() {
            gate.Leave(ticket.parallel);
        }
        Slot(const Slot&) = delete;
        Slot& operator=(const Slot&) = delete;

        /// Another build ran at the same time as this one.
        bool Overlapped() const {
            return gate.Overlapped(ticket);
        }

    private:
        friend class BuildGate;
        struct Ticket {
            bool parallel;
            bool peers;
            std::uint64_t entry;
        };
        BuildGate& gate;
        const Ticket ticket;
    };

    /// True for the call that switched to serial builds.
    bool EnableSerial() {
        std::scoped_lock lock{mutex};
        return !std::exchange(serial, true);
    }
    bool Serial() const {
        std::scoped_lock lock{mutex};
        return serial;
    }
    unsigned Running() const {
        std::scoped_lock lock{mutex};
        return parallel + (serial_running ? 1u : 0u);
    }

private:
    Slot::Ticket Enter(Kind kind) {
        std::unique_lock lock{mutex};
        if (!serial) {
            const bool peers = parallel > 0;
            ++parallel;
            return {true, peers, ++entries};
        }
        if (kind == Kind::Game) {
            ++games_waiting;
        }
        cv.wait(lock, [&] {
            return !parallel && !serial_running && (kind == Kind::Game || !games_waiting);
        });
        if (kind == Kind::Game) {
            --games_waiting;
        }
        serial_running = true;
        return {false, false, entries};
    }
    void Leave(bool was_parallel) {
        {
            std::scoped_lock lock{mutex};
            if (was_parallel) {
                --parallel;
            } else {
                serial_running = false;
            }
        }
        cv.notify_all();
    }
    bool Overlapped(const Slot::Ticket& ticket) const {
        std::scoped_lock lock{mutex};
        return ticket.parallel && (ticket.peers || entries != ticket.entry);
    }

    mutable std::mutex mutex;
    std::condition_variable cv;
    std::uint64_t entries{};
    unsigned parallel{};
    unsigned games_waiting{};
    bool serial{};
    bool serial_running{};
};

/// What a refused creation says about the device and about the request.
enum class FailureKind {
    Refused,     ///< this pipeline, with this cache, now
    OutOfMemory, ///< may pass once other builds have ended
    DeviceLost,  ///< nothing more can be created
};

/// The driver call is repeated at once, without the shared pipeline cache.
constexpr bool RetryWithoutCache(FailureKind kind) {
    return kind == FailureKind::Refused;
}

/// The build is repeated once, alone. A warm-up build that already ran alone is not: it would only
/// repeat the same calls.
constexpr bool RetryAlone(FailureKind kind, BuildGate::Kind origin, bool overlapped) {
    return kind != FailureKind::DeviceLost && (origin == BuildGate::Kind::Game || overlapped);
}

/// The stored entry itself is at fault only when it also failed alone and without the cache.
constexpr bool DropStoredEntry(FailureKind kind) {
    return kind == FailureKind::Refused;
}

} // namespace PipelineCachePolicy
