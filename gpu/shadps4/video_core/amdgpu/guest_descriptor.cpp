// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include "video_core/amdgpu/guest_descriptor.h"
#include "video_core/amdgpu/resource.h"
#include "video_core/renderer_vulkan/liverpool_to_vk.h"

namespace AmdGpu::GuestDescriptors {
namespace {

constexpr std::array<const char*, NumKinds> KindNames{
    "vertex buffer", "formatted buffer", "sampler", "border color", "texture", "color target"};
constexpr std::array<const char*, NumKinds> KindOutcomes{
    "it reads as zeros",       "it reads as zeros",  "its reserved fields are reset",
    "transparent black is used", "a null texture is used", "nothing is drawn to it"};
constexpr u32 MostKnown = 32;

struct Known {
    u64 shader;
    u64 slot;
    std::array<u64, 2> raw;
    bool may_recover;
};

struct KindState {
    std::atomic<u64> rejections{0};
    // One bit per descriptor that may recover: any other valid descriptor costs one load.
    std::atomic<u64> waiting{0};
    std::array<Known, MostKnown> known{};
    u32 count{};
    u32 oldest{};
    u32 notes{};
};

std::array<KindState, NumKinds> kinds;
std::atomic<u64> recoveries{0};
std::mutex mutex;

u64 KeyBit(u64 shader, u64 slot) {
    const u64 key = (shader ^ (slot << 8)) * 0x9E3779B97F4A7C15ULL;
    return u64{1} << (key >> 58);
}

void PublishWaiting(KindState& state) {
    u64 bits = 0;
    for (u32 i = 0; i < state.count; ++i) {
        const auto& entry = state.known[i];
        bits |= entry.may_recover ? KeyBit(entry.shader, entry.slot) : 0;
    }
    state.waiting.store(bits, std::memory_order_release);
}

u64 ThreadTag() {
    return std::hash<std::thread::id>{}(std::this_thread::get_id()) & 0xffff;
}

/// False when this very rejection is already known. The oldest one makes room when all are taken.
bool Remember(KindState& state, const Known& rejected) {
    for (u32 i = 0; i < state.count; ++i) {
        auto& entry = state.known[i];
        if (entry.shader == rejected.shader && entry.slot == rejected.slot) {
            return std::exchange(entry.raw, rejected.raw) != rejected.raw;
        }
    }
    if (state.count < MostKnown) {
        state.known[state.count++] = rejected;
    } else {
        state.known[state.oldest] = rejected;
        state.oldest = (state.oldest + 1) % MostKnown;
    }
    PublishWaiting(state);
    return true;
}

void Reject(Kind kind, const Known& rejected, const char* reason, u32 data_format,
            u32 num_format) noexcept {
    auto& state = kinds[u32(kind)];
    const char* name = KindNames[u32(kind)];
    const u64 total = ++state.rejections;
    std::scoped_lock lock{mutex};
    if (Remember(state, rejected) && state.notes < MostNotes) {
        ++state.notes;
        std::printf("GPU: guest %s rejected: %s (data_format=%u num_format=%u raw=%016llx:%016llx "
                    "shader=%016llx thread=%04llx); %s\n",
                    name, reason, data_format, num_format,
                    static_cast<unsigned long long>(rejected.raw[0]),
                    static_cast<unsigned long long>(rejected.raw[1]),
                    static_cast<unsigned long long>(rejected.shader),
                    static_cast<unsigned long long>(ThreadTag()), KindOutcomes[u32(kind)]);
        std::fflush(stdout);
    } else if (std::has_single_bit(total) && total >= 64) {
        std::printf("GPU: guest %s rejections so far: %llu\n", name,
                    static_cast<unsigned long long>(total));
        std::fflush(stdout);
    }
}

void Accept(Kind kind, u64 shader, u64 slot) noexcept {
    auto& state = kinds[u32(kind)];
    if (!(state.waiting.load(std::memory_order_acquire) & KeyBit(shader, slot))) [[likely]] {
        return;
    }
    std::scoped_lock lock{mutex};
    for (u32 i = 0; i < state.count; ++i) {
        auto& entry = state.known[i];
        if (entry.may_recover && entry.shader == shader && entry.slot == slot) {
            entry = state.known[--state.count];
            state.oldest = 0;
            PublishWaiting(state);
            if (++recoveries <= MostNotes) {
                std::printf("GPU: guest %s valid again (shader=%016llx)\n", KindNames[u32(kind)],
                            static_cast<unsigned long long>(shader));
                std::fflush(stdout);
            }
            return;
        }
    }
}

std::array<u64, 2> Raw(const Buffer& buffer) {
    std::array<u64, 2> raw;
    static_assert(sizeof(raw) == sizeof(buffer));
    std::memcpy(raw.data(), &buffer, sizeof(raw));
    return raw;
}

Buffer NullAttribute() {
    Buffer buffer{};
    buffer.data_format = u32(DataFormat::Format32_32_32_32);
    buffer.num_format = u32(NumberFormat::Float);
    return buffer;
}

} // namespace

void CheckVertexBuffer(Buffer& buffer, u64 shader, u64 slot) noexcept {
    const DataFormat data_format = buffer.GetDataFmt();
    const char* reason = nullptr;
    if (!HasNumberConversion(NumberFormat(buffer.num_format), DataFormat(buffer.data_format))) {
        reason = "no number conversion";
    } else if (data_format != DataFormat::FormatInvalid &&
               !HasHostFormat(data_format, buffer.GetNumberFmt())) {
        reason = "no host format";
    }
    if (reason) {
        Reject(Kind::VertexBuffer, {shader, slot, Raw(buffer), true}, reason, buffer.data_format,
               buffer.num_format);
        buffer = NullAttribute();
        return;
    }
    Accept(Kind::VertexBuffer, shader, slot);
    if (data_format == DataFormat::FormatInvalid) {
        // An unused attribute: its swizzle may select constants, and num_records makes the
        // specialization tell it from a null descriptor.
        Buffer unused = NullAttribute();
        unused.num_records = buffer.num_records;
        unused.dst_sel_x = buffer.dst_sel_x;
        unused.dst_sel_y = buffer.dst_sel_y;
        unused.dst_sel_z = buffer.dst_sel_z;
        unused.dst_sel_w = buffer.dst_sel_w;
        buffer = unused;
    }
}

void CheckBufferConversion(Buffer& buffer, u64 shader, u64 slot) noexcept {
    if (HasNumberConversion(NumberFormat(buffer.num_format), DataFormat(buffer.data_format)))
        [[likely]] {
        Accept(Kind::FormattedBuffer, shader, slot);
        return;
    }
    Reject(Kind::FormattedBuffer, {shader, slot, Raw(buffer), true}, "no number conversion",
           buffer.data_format, buffer.num_format);
    buffer = Buffer::Null();
}

bool CheckBufferFormat(const Buffer& sharp, DataFormat data_format, NumberFormat num_format,
                       u64 shader, u64 slot) noexcept {
    // The pairs IREmitter packs and unpacks.
    const bool integer = num_format == NumberFormat::Uint || num_format == NumberFormat::Sint;
    const bool normalized = num_format == NumberFormat::Unorm || num_format == NumberFormat::Snorm;
    const bool real = num_format == NumberFormat::Float;
    bool readable = false;
    switch (data_format) {
    case DataFormat::FormatInvalid:
        readable = true;
        break;
    case DataFormat::Format8:
    case DataFormat::Format8_8:
    case DataFormat::Format8_8_8_8:
    case DataFormat::Format2_10_10_10:
        readable = integer || normalized;
        break;
    case DataFormat::Format16:
    case DataFormat::Format16_16:
    case DataFormat::Format16_16_16_16:
        readable = integer || normalized || real;
        break;
    case DataFormat::Format10_11_11:
        readable = real;
        break;
    case DataFormat::Format32:
    case DataFormat::Format32_32:
    case DataFormat::Format32_32_32:
    case DataFormat::Format32_32_32_32:
        readable = integer || real;
        break;
    default:
        break;
    }
    if (!readable) {
        Reject(Kind::FormattedBuffer, {shader, slot, Raw(sharp), false}, "format cannot be read",
               u32(data_format), u32(num_format));
    }
    return readable;
}

void CheckSampler(Sampler& sampler, u64 shader, u64 slot) noexcept {
    const bool bad_aniso = u64(sampler.max_aniso.Value()) > u64(AnisoRatio::Sixteen);
    const bool bad_mip = u64(sampler.mip_filter.Value()) > u64(MipFilter::Linear);
    if (bad_aniso || bad_mip) [[unlikely]] {
        Reject(Kind::Sampler, {shader, slot, {sampler.raw0, sampler.raw1}, true},
               bad_mip ? "reserved mip filter" : "reserved anisotropy ratio", 0, 0);
        // Only the reserved fields change.
        if (bad_aniso) {
            sampler.max_aniso.Assign(AnisoRatio::One);
        }
        if (bad_mip) {
            sampler.mip_filter.Assign(MipFilter::None);
        }
        return;
    }
    Accept(Kind::Sampler, shader, slot);
}

void RejectBorderColor(VAddr table, u32 index) noexcept {
    Reject(Kind::BorderColor, {0, index, {table, index}, false}, "unmapped color table", 0, 0);
}

bool HasHostFormat(DataFormat data_format, NumberFormat num_format) noexcept {
    return Vulkan::LiverpoolToVK::TrySurfaceFormat(data_format, num_format) !=
           vk::Format::eUndefined;
}

void RejectImage(u64 address, DataFormat data_format, NumberFormat num_format) noexcept {
    Reject(Kind::Image, {0, address, {address, u64(data_format) << 32 | u32(num_format)}, false},
           "invalid address or format", u32(data_format), u32(num_format));
}

void RejectColorBuffer(u32 target, DataFormat data_format, NumberFormat num_format) noexcept {
    Reject(Kind::ColorBuffer, {0, target, {target, u64(data_format) << 32 | u32(num_format)}, false},
           "no host format", u32(data_format), u32(num_format));
}

u64 Rejections(Kind kind) noexcept {
    return kinds[u32(kind)].rejections.load();
}

u64 Recoveries() noexcept {
    return recoveries.load();
}

void Reset() noexcept {
    std::scoped_lock lock{mutex};
    for (auto& state : kinds) {
        state.rejections = 0;
        state.waiting = 0;
        state.count = state.oldest = state.notes = 0;
    }
    recoveries = 0;
}

} // namespace AmdGpu::GuestDescriptors
