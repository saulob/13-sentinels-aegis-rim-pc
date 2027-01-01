// Report 13S-V7K86M: a Vulkan driver that runs what the renderer records, as far as the vertex fetch, and the parts of
// the loader the video core calls. No graphics card: it proves what the driver is asked for, not what one draws.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include "tsr_win_compat.h"
#endif

#include <xxhash.h>

#include "tsr_toggles.h"
#include "common/elf_info.h"
#include "common/path_util.h"
#include "common/types.h"
#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_platform.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace Core {
class Emulator {
public:
    static void IdentifyForTest(std::string serial, std::string version) {
        auto& info = Common::ElfInfo::Instance();
        info.game_serial = std::move(serial);
        info.app_ver = std::move(version);
        info.initialized = true;
    }
};
} // namespace Core

// Guest memory at one address on every run, below the GPU's 40 bits, and an inaccessible page behind it.
namespace guest {
constexpr std::uintptr_t kArena = 0x20'0000'0000;
constexpr std::uint64_t kGuard = 64 * 1024;
constexpr std::uint64_t kSize = 160 * 1024 * 1024; // two 4K targets and what a scenario draws
inline bool Reserve() {
    static const bool done = [] {
#ifdef _WIN32
        void* const start = reinterpret_cast<void*>(kArena);
        return VirtualAlloc(start, kSize + kGuard, MEM_RESERVE, PAGE_NOACCESS) == start && VirtualAlloc(start, kSize, MEM_COMMIT, PAGE_READWRITE) == start;
#else
        void* const start = reinterpret_cast<void*>(kArena);
        return mmap(start, kSize + kGuard, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == start &&
               mprotect(start, kSize, PROT_READ | PROT_WRITE) == 0;
#endif
    }();
    return done;
}
} // namespace guest

// Host memory a scenario adds to what the simulated guest has mapped.
std::uintptr_t g_mapped_start = 0;
std::uint64_t g_mapped_size = 0;

// Normally the loader's: this test links the video core without it.
extern "C" {
std::uint64_t runtime_memory_clamp(std::uintptr_t address, std::uint64_t size) {
    const auto within = [&](std::uintptr_t start, std::uint64_t bytes) {
        return address >= start && address < start + bytes ? std::min<std::uint64_t>(size, start + bytes - address) : 0;
    };
    return std::max(within(g_mapped_start, g_mapped_size), within(guest::kArena, guest::kSize));
}
int runtime_memory_region(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end, int* mapped) {
    *mapped = address >= guest::kArena && address < guest::kArena + guest::kSize;
    *start = *mapped ? guest::kArena : address < guest::kArena ? 0 : guest::kArena + guest::kSize;
    *end = *mapped ? guest::kArena + guest::kSize : address < guest::kArena ? guest::kArena : ~std::uintptr_t{0};
    return 1;
}
int runtime_memory_write_backing(std::uintptr_t, const void*, std::uint64_t) { return 0; }
void runtime_memory_gpu_protect(std::uintptr_t, std::uint64_t, int, int) {} // the tests tell the renderer about their writes
void runtime_memory_set_gpu_hooks(void*, void*, void*) {}
std::uint64_t runtime_tsc_frequency() { return 1'000'000'000; }
std::uint64_t runtime_process_time_us() { return 0; }
std::uint64_t runtime_process_time_counter() { return 0; }
std::int32_t* runtime_errno() {
    static std::int32_t error;
    return &error;
}
void runtime_report() {}
void runtime_log_mark_clean_exit() {}
void runtime_log_finalize() {}
void runtime_log_flush() {}
void runtime_thread_wait_begin(const char*) {}
void runtime_thread_wait_end() {}
std::uint64_t runtime_disabled_optimizations = 0;
__thread sigjmp_buf* runtime_fault_recover = nullptr;
}

namespace {

struct Gpu {
    const char* name;
    u32 vendor, device;
    VkDriverId driver;
    bool integrated, dynamic_inputs;
};
constexpr Gpu kRx6600{"AMD Radeon RX 6600", 0x1002, 0x73FF, VK_DRIVER_ID_AMD_PROPRIETARY, false, true};
constexpr Gpu kRx580{"Radeon RX 580 Series", 0x1002, 0x67DF, VK_DRIVER_ID_AMD_PROPRIETARY, false, false};
constexpr Gpu kRadeonIgpu{"AMD Radeon(TM) Graphics", 0x1002, 0x1638, VK_DRIVER_ID_AMD_PROPRIETARY, true, true};
constexpr Gpu kGeForce{"NVIDIA GeForce RTX 3080", 0x10DE, 0x2206, VK_DRIVER_ID_NVIDIA_PROPRIETARY, false, true};
constexpr Gpu kIntel{"Intel(R) Arc(TM) A770 Graphics", 0x8086, 0x56A0, VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, false, true};
constexpr Gpu kRadv{"AMD Radeon RX 6800 XT (RADV NAVI21)", 0x1002, 0x73BF, VK_DRIVER_ID_MESA_RADV, false, true};
constexpr Gpu kSteamDeck{"AMD Custom GPU 0405 (RADV VANGOGH)", 0x1002, 0x163F, VK_DRIVER_ID_MESA_RADV, true, true};

struct Attribute {
    u32 location;
    u32 format;
    u32 stride; // of the binding, in pipelines with static vertex inputs
};

// What a draw's vertex input or attachment looks like to the driver when the draw is recorded.
struct BoundStream {
    u32 location = 0, binding = 0, format = 0, stride = 0, divisor = 1;
    u64 offset = 0;
    bool per_instance = false;
    bool null = true;             // no buffer bound: every read is zero
    std::vector<std::vector<u8>> elements{}; // the bytes the GPU reads, one entry per vertex (or instance step)
};
struct RecordedDraw {
    u64 pipeline = 0, vertex_module = 0, fragment_module = 0;
    std::shared_ptr<const std::vector<u32>> vertex_code{};
    bool indexed = false;
    u32 count = 0, instances = 0, first_vertex = 0, first_instance = 0;
    std::vector<BoundStream> streams{};
    std::vector<u32> indices{};
    std::vector<u32> color_formats{}; // 0: nothing attached
    VkExtent2D extent{};              // of the first attachment
    std::vector<u64> image_views{};   // sampled; 0: the null descriptor
    std::vector<VkSamplerCreateInfo> samplers{};
};

u32 FormatBytes(u32 format) {
    switch (format) {
    case VK_FORMAT_R8_UNORM: case VK_FORMAT_R8_SNORM: case VK_FORMAT_R8_UINT: case VK_FORMAT_R8_SINT: return 1;
    case VK_FORMAT_R8G8_UNORM: case VK_FORMAT_R8G8_SNORM: case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8_SINT:
    case VK_FORMAT_R16_UNORM: case VK_FORMAT_R16_SNORM: case VK_FORMAT_R16_UINT: case VK_FORMAT_R16_SINT: case VK_FORMAT_R16_SFLOAT: return 2;
    case VK_FORMAT_R16G16B16A16_UNORM: case VK_FORMAT_R16G16B16A16_SNORM: case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_R16G16B16A16_SINT:
    case VK_FORMAT_R16G16B16A16_SFLOAT: case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32_SINT: case VK_FORMAT_R32G32_SFLOAT: return 8;
    case VK_FORMAT_R32G32B32_UINT: case VK_FORMAT_R32G32B32_SINT: case VK_FORMAT_R32G32B32_SFLOAT: return 12;
    case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SINT: case VK_FORMAT_R32G32B32A32_SFLOAT: return 16;
    default: return 4;
    }
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetProc(VkInstance, const char* name);

/// Zeros that take memory of this computer only where they were written, or all of them once they are mapped.
class DeviceMemory {
public:
    static constexpr u64 kPage = 64 * 1024;
    explicit DeviceMemory(u64 size = 0) : size_(size) {}
    void Write(u64 at, const u8* bytes, u64 count) {
        if (mapped_) {
            std::memcpy(mapped_.get() + at, bytes, count);
            return;
        }
        while (count) {
            const u64 n = std::min(count, kPage - at % kPage);
            auto& page = pages_[at / kPage];
            page.resize(kPage);
            std::memcpy(page.data() + at % kPage, bytes, n);
            at += n, bytes += n, count -= n;
        }
    }
    void Read(u64 at, u8* out, u64 count) const {
        if (mapped_) {
            std::memcpy(out, mapped_.get() + at, count);
            return;
        }
        while (count) {
            const u64 n = std::min(count, kPage - at % kPage);
            const auto page = pages_.find(at / kPage);
            page == pages_.end() ? std::memset(out, 0, n) : std::memcpy(out, page->second.data() + at % kPage, n);
            at += n, out += n, count -= n;
        }
    }
    u8* Map() {
        if (!mapped_) {
            mapped_.reset(static_cast<u8*>(std::calloc(size_, 1)));
            for (const auto& [index, page] : pages_) {
                if (mapped_) {
                    std::memcpy(mapped_.get() + index * kPage, page.data(), std::min(kPage, size_ - index * kPage));
                }
            }
            if (mapped_) {
                pages_.clear();
            }
        }
        return mapped_.get();
    }
    u64 Resident() const { return mapped_ ? size_ : pages_.size() * kPage; }

private:
    u64 size_;
    std::map<u64, std::vector<u8>> pages_;
    std::unique_ptr<u8[], decltype(&std::free)> mapped_{nullptr, &std::free};
};

struct Driver {
    std::mutex mutex;
    Gpu gpu = kRx6600;
    u64 next = 0x1000;
    std::map<u64, const char*> live; // what each handle is
    std::vector<std::string> misuse;
    std::vector<std::vector<Attribute>> pipelines; // the vertex inputs of each graphics pipeline
    std::vector<VkSamplerCreateInfo> samplers{};
    std::vector<std::array<float, 4>> borders;

    struct PipelineState {
        std::vector<BoundStream> streams;
        u64 vertex_module = 0, fragment_module = 0;
        std::vector<u32> color_formats;
    };
    struct BufferState {
        u64 size = 0, memory = 0, memory_offset = 0;
        DeviceMemory sparse; // what was copied into a buffer without memory of its own
    };
    struct VertexBuffer {
        u64 buffer = 0, offset = 0, stride = 0;
        bool own_stride = false;
    };
    // One recorded command that matters here, executed in order when it is submitted.
    struct Command {
        std::function<void()> run;
    };
    struct CommandState {
        std::vector<Command> commands;
        u64 pipeline = 0;
        std::vector<BoundStream> inputs; // dynamic vertex input
        std::map<u32, VertexBuffer> vertex_buffers;
        VertexBuffer index;
        bool index16 = false;
        std::vector<u32> color_formats;
        VkExtent2D extent{};
        std::vector<u64> image_views;
        std::vector<VkSamplerCreateInfo> samplers;
    };
    std::map<u64, PipelineState> pipeline_states;
    std::map<u64, BufferState> buffers;
    std::map<u64, DeviceMemory> memories;
    std::map<u64, u64> image_sizes;
    std::map<u64, u32> image_formats, view_formats;
    std::map<u64, VkExtent2D> image_extents, view_extents;
    std::map<u64, VkSamplerCreateInfo> sampler_infos;
    std::map<u64, u64> modules; // the hash of each module's code
    std::map<u64, std::shared_ptr<const std::vector<u32>>> module_code;
    std::map<u64, CommandState> recording;
    std::vector<RecordedDraw> draws;
    u32 refuse_pipelines = 0; // the next ones fail
    std::function<void(std::span<const u32>)> on_module; // called with each module's code before it exists

    u64 New(const char* kind) {
        std::scoped_lock lock{mutex};
        live[++next] = kind;
        return next;
    }
    void Gone(u64 handle) {
        std::scoped_lock lock{mutex};
        if (handle && !live.erase(handle)) {
            misuse.push_back("double destruction");
        }
    }
    // Every session starts here: without the entry point the renderer would open this computer's own driver.
    void Reset(const Gpu& new_gpu) {
        Vulkan::vulkan_entry_point = &GetProc;
        std::scoped_lock lock{mutex};
        gpu = new_gpu;
        live.clear();
        misuse.clear();
        pipelines.clear();
        samplers.clear();
        borders.clear();
        pipeline_states.clear();
        buffers.clear();
        memories.clear();
        image_sizes.clear();
        image_formats.clear();
        view_formats.clear();
        image_extents.clear();
        view_extents.clear();
        sampler_infos.clear();
        modules.clear();
        module_code.clear();
        recording.clear();
        draws.clear();
        refuse_pipelines = 0;
        on_module = nullptr;
    }

    u64 Resident() {
        std::scoped_lock lock{mutex};
        u64 bytes = 0;
        for (const auto& [handle, memory] : memories) {
            bytes += memory.Resident();
        }
        for (const auto& [handle, buffer] : buffers) {
            bytes += buffer.sparse.Resident();
        }
        return bytes;
    }

    void Copy(BufferState& from, u64 from_offset, BufferState& to, u64 to_offset, u64 size) {
        while (size) {
            std::array<u8, DeviceMemory::kPage> bytes;
            const u64 n = std::min<u64>(size, bytes.size());
            ReadBuffer(from, from_offset, bytes.data(), n);
            to.memory ? memories.at(to.memory).Write(to.memory_offset + to_offset, bytes.data(), n) : to.sparse.Write(to_offset, bytes.data(), n);
            from_offset += n, to_offset += n, size -= n;
        }
    }
    void ReadBuffer(const BufferState& buffer, u64 offset, u8* out, u64 size) {
        // Past the end reads zero, as robustBufferAccess2 promises.
        const u64 within = offset < buffer.size ? std::min(size, buffer.size - offset) : 0;
        std::memset(out + within, 0, size - within);
        if (within) {
            buffer.memory ? memories.at(buffer.memory).Read(buffer.memory_offset + offset, out, within) : buffer.sparse.Read(offset, out, within);
        }
    }
    // The vertex fetch of a real GPU: format, stride, offset, step rate and divisor as the renderer gave them.
    void Fetch(RecordedDraw& draw, const std::map<u32, VertexBuffer>& vertex_buffers, const VertexBuffer& index, bool index16) {
        if (draw.indexed) {
            const auto found = buffers.find(index.buffer);
            for (u32 i = 0; found != buffers.end() && i < std::min(draw.count, 64u); ++i) {
                u32 value = 0;
                ReadBuffer(found->second, index.offset + i * (index16 ? 2 : 4), reinterpret_cast<u8*>(&value), index16 ? 2 : 4);
                draw.indices.push_back(value);
            }
        }
        for (auto& stream : draw.streams) {
            const auto bound = vertex_buffers.find(stream.binding);
            if (bound == vertex_buffers.end()) {
                misuse.push_back("a draw reads a vertex binding nothing was bound to");
                continue;
            }
            if (stream.format == VK_FORMAT_UNDEFINED) {
                misuse.push_back("a draw reads a vertex attribute of undefined format");
            }
            if (bound->second.own_stride) {
                stream.stride = u32(bound->second.stride);
            }
            stream.null = bound->second.buffer == 0;
            const u32 size = FormatBytes(stream.format);
            const u32 steps = std::min(stream.per_instance ? (stream.divisor ? (draw.instances + stream.divisor - 1) / stream.divisor : 1) : draw.count, 64u);
            for (u32 i = 0; i < steps; ++i) {
                auto& element = stream.elements.emplace_back(size);
                if (stream.null) {
                    continue;
                }
                const auto buffer = buffers.find(bound->second.buffer);
                if (buffer == buffers.end()) {
                    misuse.push_back("a draw reads a vertex buffer that does not exist");
                    break;
                }
                const u64 step = stream.per_instance ? draw.first_instance + i : draw.indexed ? draw.first_vertex + (i < draw.indices.size() ? draw.indices[i] : 0)
                                                                                             : draw.first_vertex + i;
                ReadBuffer(buffer->second, bound->second.offset + stream.offset + step * stream.stride, element.data(), size);
            }
        }
    }
};
Driver driver;

template <typename Info, typename Handle>
VKAPI_ATTR VkResult VKAPI_CALL CreateObject(VkDevice, const Info*, const VkAllocationCallbacks*, Handle* out) {
    *out = reinterpret_cast<Handle>(driver.New(__PRETTY_FUNCTION__));
    return VK_SUCCESS;
}
template <typename Handle> VKAPI_ATTR void VKAPI_CALL DestroyObject(VkDevice, Handle handle, const VkAllocationCallbacks*) {
    driver.Gone(reinterpret_cast<u64>(handle));
}
VKAPI_ATTR VkResult VKAPI_CALL Nothing() { return VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL EnumerateInstanceVersion(uint32_t* version) {
    *version = VK_MAKE_API_VERSION(0, 1, 3, 260);
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL EnumerateNoLayers(uint32_t* count, VkLayerProperties*) { return *count = 0, VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL EnumerateNoExtensions(const char*, uint32_t* count, VkExtensionProperties*) { return *count = 0, VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL EnumerateNoTools(VkPhysicalDevice, uint32_t* count, VkPhysicalDeviceToolProperties*) { return *count = 0, VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance* out) {
    *out = reinterpret_cast<VkInstance>(driver.New("CreateInstance"));
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL EnumeratePhysicalDevices(VkInstance, uint32_t* count, VkPhysicalDevice* devices) {
    *count = 1;
    if (devices) {
        *devices = reinterpret_cast<VkPhysicalDevice>(u64{0x10});
    }
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL EnumerateDeviceExtensions(VkPhysicalDevice, const char*, uint32_t* count, VkExtensionProperties* out) {
    std::vector<const char*> names{VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME,
                                   VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME,
                                   VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME};
    if (driver.gpu.dynamic_inputs) {
        names.push_back(VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME);
    }
    if (out) {
        for (size_t i = 0; i < names.size(); ++i) {
            out[i] = {};
            std::snprintf(out[i].extensionName, sizeof(out[i].extensionName), "%s", names[i]);
        }
    }
    *count = uint32_t(names.size());
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL GetProperties(VkPhysicalDevice, VkPhysicalDeviceProperties* out) {
    *out = {};
    out->apiVersion = VK_MAKE_API_VERSION(0, 1, 3, 260);
    out->driverVersion = 0x800161;
    out->vendorID = driver.gpu.vendor;
    out->deviceID = driver.gpu.device;
    out->deviceType = driver.gpu.integrated ? VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU : VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    std::snprintf(out->deviceName, sizeof(out->deviceName), "%s", driver.gpu.name);
    out->limits.bufferImageGranularity = out->limits.nonCoherentAtomSize = 1;
    out->limits.minStorageBufferOffsetAlignment = out->limits.minUniformBufferOffsetAlignment = 4;
    out->limits.maxMemoryAllocationCount = 4096;
    out->limits.maxStorageBufferRange = out->limits.maxUniformBufferRange = ~0u;
    out->limits.sparseAddressSpaceSize = u64{1} << 44;
    out->limits.maxVertexInputAttributes = out->limits.maxVertexInputBindings = 32;
    out->limits.maxImageDimension2D = out->limits.maxFramebufferWidth = out->limits.maxFramebufferHeight = 16384;
    out->limits.maxPushConstantsSize = 256;
    out->limits.maxViewportDimensions[0] = out->limits.maxViewportDimensions[1] = 16384;
    out->limits.maxSamplerAllocationCount = 4000;
    out->limits.maxComputeSharedMemorySize = 32768;
    out->limits.timestampPeriod = 1;
    out->limits.maxSamplerAnisotropy = out->limits.maxSamplerLodBias = 16;
    out->limits.framebufferColorSampleCounts = out->limits.framebufferDepthSampleCounts = out->limits.framebufferStencilSampleCounts = VK_SAMPLE_COUNT_1_BIT;
}
template <typename Visit> void EachNext(void* next, const Visit& visit) {
    for (auto* item = static_cast<VkBaseOutStructure*>(next); item; item = item->pNext) {
        visit(item);
    }
}
VKAPI_ATTR void VKAPI_CALL GetProperties2(VkPhysicalDevice device, VkPhysicalDeviceProperties2* out) {
    GetProperties(device, &out->properties);
    EachNext(out->pNext, [](VkBaseOutStructure* item) {
        if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES) {
            reinterpret_cast<VkPhysicalDeviceDriverProperties*>(item)->driverID = driver.gpu.driver;
        } else if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES) {
            reinterpret_cast<VkPhysicalDeviceVulkan11Properties*>(item)->subgroupSize = 64;
            reinterpret_cast<VkPhysicalDeviceVulkan11Properties*>(item)->maxMemoryAllocationSize = u64{4} << 30;
        } else if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES) {
            reinterpret_cast<VkPhysicalDeviceVulkan13Properties*>(item)->maxSubgroupSize = 64;
            reinterpret_cast<VkPhysicalDeviceVulkan13Properties*>(item)->maxBufferSize = u64{4} << 30;
        } else if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR) {
            reinterpret_cast<VkPhysicalDevicePushDescriptorPropertiesKHR*>(item)->maxPushDescriptors = 32;
        }
    });
}
VKAPI_ATTR void VKAPI_CALL GetFeatures2(VkPhysicalDevice, VkPhysicalDeviceFeatures2* out) {
    out->features.samplerAnisotropy = VK_TRUE;
    EachNext(out->pNext, [](VkBaseOutStructure* item) {
        if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT) {
            auto* features = reinterpret_cast<VkPhysicalDeviceRobustness2FeaturesEXT*>(item);
            features->robustBufferAccess2 = features->robustImageAccess2 = features->nullDescriptor = VK_TRUE;
        } else if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) {
            reinterpret_cast<VkPhysicalDeviceVulkan13Features*>(item)->subgroupSizeControl = VK_TRUE;
        }
    });
}
VKAPI_ATTR void VKAPI_CALL GetFormatProperties2(VkPhysicalDevice, VkFormat, VkFormatProperties2* out) {
    EachNext(out->pNext, [](VkBaseOutStructure* item) {
        if (item->sType == VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3) {
            auto* properties = reinterpret_cast<VkFormatProperties3*>(item);
            properties->linearTilingFeatures = properties->optimalTilingFeatures = properties->bufferFeatures = ~VkFormatFeatureFlags2{0};
        }
    });
}
VKAPI_ATTR void VKAPI_CALL GetMemoryProperties(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties* out) {
    *out = {};
    out->memoryHeapCount = out->memoryTypeCount = 1;
    out->memoryHeaps[0] = {u64{8} << 30, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    out->memoryTypes[0] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0};
}
VKAPI_ATTR void VKAPI_CALL GetMemoryProperties2(VkPhysicalDevice device, VkPhysicalDeviceMemoryProperties2* out) {
    GetMemoryProperties(device, &out->memoryProperties);
}
VKAPI_ATTR void VKAPI_CALL GetQueueFamilies(VkPhysicalDevice, uint32_t* count, VkQueueFamilyProperties* out) {
    if (out) {
        out[0] = {VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT, 1, 64, {1, 1, 1}};
    }
    *count = 1;
}
VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo*, const VkAllocationCallbacks*, VkDevice* out) {
    *out = reinterpret_cast<VkDevice>(driver.New("CreateDevice"));
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL GetQueue(VkDevice, uint32_t, uint32_t, VkQueue* out) { *out = reinterpret_cast<VkQueue>(u64{0x20}); }
VKAPI_ATTR VkResult VKAPI_CALL AllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo* info, VkCommandBuffer* out) {
    for (uint32_t i = 0; i < info->commandBufferCount; ++i) {
        out[i] = reinterpret_cast<VkCommandBuffer>(driver.New("AllocateCommandBuffers"));
    }
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL GetSemaphoreValue(VkDevice, VkSemaphore, uint64_t* value) { return *value = u64{1} << 40, VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL CreateGraphics(VkDevice, VkPipelineCache, uint32_t, const VkGraphicsPipelineCreateInfo* info,
                                              const VkAllocationCallbacks*, VkPipeline* out) {
    std::vector<Attribute> inputs;
    Driver::PipelineState state;
    {
        std::scoped_lock lock{driver.mutex};
        if (driver.refuse_pipelines) {
            --driver.refuse_pipelines;
            *out = VK_NULL_HANDLE;
            return VK_ERROR_INITIALIZATION_FAILED;
        }
    }
    EachNext(const_cast<void*>(info->pNext), [&](VkBaseOutStructure* item) {
        if (item->sType == VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO) {
            const auto* rendering = reinterpret_cast<const VkPipelineRenderingCreateInfo*>(item);
            for (u32 i = 0; i < rendering->colorAttachmentCount; ++i) {
                state.color_formats.push_back(u32(rendering->pColorAttachmentFormats[i]));
            }
        }
    });
    for (u32 i = 0; i < info->stageCount; ++i) {
        const u64 module = reinterpret_cast<u64>(info->pStages[i].module);
        (info->pStages[i].stage == VK_SHADER_STAGE_VERTEX_BIT ? state.vertex_module : state.fragment_module) = module;
    }
    if (const auto* input = info->pVertexInputState) {
        for (uint32_t i = 0; i < input->vertexAttributeDescriptionCount; ++i) {
            const auto& attribute = input->pVertexAttributeDescriptions[i];
            u32 stride = 0;
            for (uint32_t b = 0; b < input->vertexBindingDescriptionCount; ++b) {
                if (input->pVertexBindingDescriptions[b].binding == attribute.binding) {
                    stride = input->pVertexBindingDescriptions[b].stride;
                }
            }
            inputs.push_back({attribute.location, u32(attribute.format), stride});
            BoundStream stream{.location = attribute.location, .binding = attribute.binding, .format = u32(attribute.format), .stride = stride, .offset = attribute.offset};
            for (uint32_t b = 0; b < input->vertexBindingDescriptionCount; ++b) {
                stream.per_instance |= input->pVertexBindingDescriptions[b].binding == attribute.binding &&
                                       input->pVertexBindingDescriptions[b].inputRate == VK_VERTEX_INPUT_RATE_INSTANCE;
            }
            EachNext(const_cast<void*>(input->pNext), [&](VkBaseOutStructure* item) {
                if (item->sType == VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO) {
                    const auto* divisors = reinterpret_cast<const VkPipelineVertexInputDivisorStateCreateInfo*>(item);
                    for (u32 d = 0; d < divisors->vertexBindingDivisorCount; ++d) {
                        if (divisors->pVertexBindingDivisors[d].binding == attribute.binding) {
                            stream.divisor = divisors->pVertexBindingDivisors[d].divisor;
                        }
                    }
                }
            });
            state.streams.push_back(stream);
        }
    }
    *out = reinterpret_cast<VkPipeline>(driver.New("CreateGraphics"));
    std::scoped_lock lock{driver.mutex};
    driver.pipelines.push_back(std::move(inputs));
    driver.pipeline_states[reinterpret_cast<u64>(*out)] = std::move(state);
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL CreateSampler(VkDevice, const VkSamplerCreateInfo* info, const VkAllocationCallbacks*, VkSampler* out) {
    *out = reinterpret_cast<VkSampler>(driver.New("CreateSampler"));
    std::scoped_lock lock{driver.mutex};
    driver.samplers.push_back(*info);
    driver.sampler_infos[reinterpret_cast<u64>(*out)] = *info;
    for (const auto* next = static_cast<const VkBaseInStructure*>(info->pNext); next; next = next->pNext) {
        if (next->sType == VK_STRUCTURE_TYPE_SAMPLER_CUSTOM_BORDER_COLOR_CREATE_INFO_EXT) {
            const auto* custom = reinterpret_cast<const VkSamplerCustomBorderColorCreateInfoEXT*>(next);
            driver.borders.push_back(std::to_array(custom->customBorderColor.float32));
        }
    }
    return VK_SUCCESS;
}

// Memory, buffers, images and the commands a draw's result depends on.
VKAPI_ATTR VkResult VKAPI_CALL AllocateMemory(VkDevice, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks*, VkDeviceMemory* out) {
    const u64 handle = driver.New("AllocateMemory");
    std::scoped_lock lock{driver.mutex};
    driver.memories.emplace(handle, DeviceMemory(info->allocationSize));
    *out = reinterpret_cast<VkDeviceMemory>(handle);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL FreeMemory(VkDevice, VkDeviceMemory memory, const VkAllocationCallbacks*) {
    driver.Gone(reinterpret_cast<u64>(memory));
    std::scoped_lock lock{driver.mutex};
    driver.memories.erase(reinterpret_cast<u64>(memory));
}
VKAPI_ATTR VkResult VKAPI_CALL MapMemory(VkDevice, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize, VkMemoryMapFlags, void** out) {
    std::scoped_lock lock{driver.mutex};
    u8* const bytes = driver.memories.at(reinterpret_cast<u64>(memory)).Map();
    *out = bytes ? bytes + offset : nullptr;
    return bytes ? VK_SUCCESS : VK_ERROR_MEMORY_MAP_FAILED;
}
VKAPI_ATTR VkResult VKAPI_CALL CreateBuffer(VkDevice, const VkBufferCreateInfo* info, const VkAllocationCallbacks*, VkBuffer* out) {
    const u64 handle = driver.New("CreateBuffer");
    std::scoped_lock lock{driver.mutex};
    driver.buffers[handle].size = info->size;
    *out = reinterpret_cast<VkBuffer>(handle);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL DestroyBuffer(VkDevice, VkBuffer buffer, const VkAllocationCallbacks*) {
    driver.Gone(reinterpret_cast<u64>(buffer));
    std::scoped_lock lock{driver.mutex};
    driver.buffers.erase(reinterpret_cast<u64>(buffer));
}
VKAPI_ATTR VkDeviceAddress VKAPI_CALL BufferAddress(VkDevice, const VkBufferDeviceAddressInfo* info) { return reinterpret_cast<u64>(info->buffer) << 40; }
VKAPI_ATTR void VKAPI_CALL BufferRequirements(VkDevice, VkBuffer buffer, VkMemoryRequirements* out) {
    std::scoped_lock lock{driver.mutex};
    *out = {driver.buffers.at(reinterpret_cast<u64>(buffer)).size, 65536, 1};
}
VKAPI_ATTR void VKAPI_CALL BufferRequirements2(VkDevice device, const VkBufferMemoryRequirementsInfo2* info, VkMemoryRequirements2* out) {
    BufferRequirements(device, info->buffer, &out->memoryRequirements);
}
VKAPI_ATTR void VKAPI_CALL DeviceBufferRequirements(VkDevice, const VkDeviceBufferMemoryRequirements* info, VkMemoryRequirements2* out) {
    out->memoryRequirements = {info->pCreateInfo->size, 65536, 1};
}
VKAPI_ATTR VkResult VKAPI_CALL BindBufferMemory(VkDevice, VkBuffer buffer, VkDeviceMemory memory, VkDeviceSize offset) {
    std::scoped_lock lock{driver.mutex};
    auto& state = driver.buffers.at(reinterpret_cast<u64>(buffer));
    state.memory = reinterpret_cast<u64>(memory);
    state.memory_offset = offset;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL BindBufferMemory2(VkDevice device, uint32_t count, const VkBindBufferMemoryInfo* infos) {
    for (u32 i = 0; i < count; ++i) {
        BindBufferMemory(device, infos[i].buffer, infos[i].memory, infos[i].memoryOffset);
    }
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL CreateImage(VkDevice, const VkImageCreateInfo* info, const VkAllocationCallbacks*, VkImage* out) {
    const u64 handle = driver.New("CreateImage");
    std::scoped_lock lock{driver.mutex};
    driver.image_formats[handle] = u32(info->format);
    driver.image_extents[handle] = {info->extent.width, info->extent.height};
    if (info->format == VK_FORMAT_UNDEFINED) {
        driver.misuse.push_back("an image of undefined format");
    }
    *out = reinterpret_cast<VkImage>(handle);
    return VK_SUCCESS;
}
// Nothing reads the texels back: images get a token amount of memory.
VKAPI_ATTR void VKAPI_CALL ImageRequirements(VkDevice, VkImage, VkMemoryRequirements* out) { *out = {4096, 4096, 1}; }
VKAPI_ATTR void VKAPI_CALL ImageRequirements2(VkDevice, const VkImageMemoryRequirementsInfo2*, VkMemoryRequirements2* out) { out->memoryRequirements = {4096, 4096, 1}; }
VKAPI_ATTR VkResult VKAPI_CALL ImageFormatProperties2(VkPhysicalDevice, const VkPhysicalDeviceImageFormatInfo2*, VkImageFormatProperties2* out) {
    out->imageFormatProperties = {{16384, 16384, 2048}, 15, 2048, VK_SAMPLE_COUNT_1_BIT, u64{1} << 32};
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL CreateView(VkDevice, const VkImageViewCreateInfo* info, const VkAllocationCallbacks*, VkImageView* out) {
    const u64 handle = driver.New("CreateView");
    std::scoped_lock lock{driver.mutex};
    driver.view_formats[handle] = u32(info->format);
    driver.view_extents[handle] = driver.image_extents[reinterpret_cast<u64>(info->image)];
    if (info->format == VK_FORMAT_UNDEFINED) {
        driver.misuse.push_back("an image view of undefined format");
    }
    *out = reinterpret_cast<VkImageView>(handle);
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL CreateModule(VkDevice, const VkShaderModuleCreateInfo* info, const VkAllocationCallbacks*, VkShaderModule* out) {
    if (driver.on_module) {
        driver.on_module({info->pCode, info->codeSize / sizeof(u32)});
    }
    const u64 handle = driver.New("CreateModule");
    std::scoped_lock lock{driver.mutex};
    driver.modules[handle] = XXH3_64bits(info->pCode, info->codeSize);
    driver.module_code[handle] = std::make_shared<const std::vector<u32>>(info->pCode, info->pCode + info->codeSize / sizeof(u32));
    *out = reinterpret_cast<VkShaderModule>(handle);
    return VK_SUCCESS;
}

Driver::CommandState& Commands(VkCommandBuffer cmd) { return driver.recording[reinterpret_cast<u64>(cmd)]; }
VKAPI_ATTR VkResult VKAPI_CALL BeginCommands(VkCommandBuffer cmd, const VkCommandBufferBeginInfo*) {
    std::scoped_lock lock{driver.mutex};
    Commands(cmd) = {};
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL CmdBindPipeline(VkCommandBuffer cmd, VkPipelineBindPoint point, VkPipeline pipeline) {
    std::scoped_lock lock{driver.mutex};
    if (point == VK_PIPELINE_BIND_POINT_GRAPHICS) {
        Commands(cmd).pipeline = reinterpret_cast<u64>(pipeline);
    }
}
VKAPI_ATTR void VKAPI_CALL CmdSetVertexInput(VkCommandBuffer cmd, uint32_t binding_count, const VkVertexInputBindingDescription2EXT* bindings,
                                             uint32_t attribute_count, const VkVertexInputAttributeDescription2EXT* attributes) {
    std::scoped_lock lock{driver.mutex};
    auto& inputs = Commands(cmd).inputs;
    inputs.clear();
    for (u32 i = 0; i < attribute_count; ++i) {
        BoundStream stream{.location = attributes[i].location, .binding = attributes[i].binding, .format = u32(attributes[i].format), .offset = attributes[i].offset};
        for (u32 b = 0; b < binding_count; ++b) {
            if (bindings[b].binding == stream.binding) {
                stream.stride = bindings[b].stride;
                stream.divisor = bindings[b].divisor;
                stream.per_instance = bindings[b].inputRate == VK_VERTEX_INPUT_RATE_INSTANCE;
            }
        }
        inputs.push_back(stream);
    }
}
VKAPI_ATTR void VKAPI_CALL CmdBindVertexBuffers(VkCommandBuffer cmd, uint32_t first, uint32_t count, const VkBuffer* buffers, const VkDeviceSize* offsets) {
    std::scoped_lock lock{driver.mutex};
    for (u32 i = 0; i < count; ++i) {
        Commands(cmd).vertex_buffers[first + i] = {reinterpret_cast<u64>(buffers[i]), offsets[i]};
        if (!buffers[i] && offsets[i]) {
            driver.misuse.push_back("a null vertex buffer with an offset");
        }
    }
}
VKAPI_ATTR void VKAPI_CALL CmdBindVertexBuffers2(VkCommandBuffer cmd, uint32_t first, uint32_t count, const VkBuffer* buffers, const VkDeviceSize* offsets,
                                                 const VkDeviceSize*, const VkDeviceSize* strides) {
    std::scoped_lock lock{driver.mutex};
    for (u32 i = 0; i < count; ++i) {
        Commands(cmd).vertex_buffers[first + i] = {reinterpret_cast<u64>(buffers[i]), offsets[i], strides ? strides[i] : 0, strides != nullptr};
    }
}
VKAPI_ATTR void VKAPI_CALL CmdBindIndexBuffer(VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkIndexType type) {
    std::scoped_lock lock{driver.mutex};
    Commands(cmd).index = {reinterpret_cast<u64>(buffer), offset};
    Commands(cmd).index16 = type == VK_INDEX_TYPE_UINT16;
}
VKAPI_ATTR void VKAPI_CALL CmdBeginRendering(VkCommandBuffer cmd, const VkRenderingInfo* info) {
    std::scoped_lock lock{driver.mutex};
    auto& formats = Commands(cmd).color_formats;
    formats.clear();
    for (u32 i = 0; i < info->colorAttachmentCount; ++i) {
        const auto view = driver.view_formats.find(reinterpret_cast<u64>(info->pColorAttachments[i].imageView));
        formats.push_back(view == driver.view_formats.end() ? 0 : view->second);
        if (i == 0) {
            Commands(cmd).extent = view == driver.view_formats.end() ? VkExtent2D{} : driver.view_extents[view->first];
        }
    }
}
VKAPI_ATTR void VKAPI_CALL CmdPushDescriptors(VkCommandBuffer cmd, VkPipelineBindPoint point, VkPipelineLayout, uint32_t, uint32_t count, const VkWriteDescriptorSet* writes) {
    if (point != VK_PIPELINE_BIND_POINT_GRAPHICS) {
        return;
    }
    std::scoped_lock lock{driver.mutex};
    auto& state = Commands(cmd);
    state.image_views.clear();
    state.samplers.clear();
    for (u32 i = 0; i < count; ++i) {
        for (u32 j = 0; j < writes[i].descriptorCount; ++j) {
            if (writes[i].descriptorType == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) {
                state.image_views.push_back(reinterpret_cast<u64>(writes[i].pImageInfo[j].imageView));
            } else if (writes[i].descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER) {
                const auto sampler = driver.sampler_infos.find(reinterpret_cast<u64>(writes[i].pImageInfo[j].sampler));
                if (sampler == driver.sampler_infos.end()) {
                    driver.misuse.push_back("a sampler that does not exist");
                } else {
                    state.samplers.push_back(sampler->second);
                }
            }
        }
    }
}
VKAPI_ATTR void VKAPI_CALL CmdCopyBuffer(VkCommandBuffer cmd, VkBuffer from, VkBuffer to, uint32_t count, const VkBufferCopy* regions) {
    std::scoped_lock lock{driver.mutex};
    Commands(cmd).commands.push_back({[from, to, copies = std::vector<VkBufferCopy>(regions, regions + count)] {
        for (const auto& copy : copies) {
            driver.Copy(driver.buffers.at(reinterpret_cast<u64>(from)), copy.srcOffset, driver.buffers.at(reinterpret_cast<u64>(to)), copy.dstOffset, copy.size);
        }
    }});
}
void RecordDraw(VkCommandBuffer cmd, RecordedDraw draw) {
    std::scoped_lock lock{driver.mutex};
    auto& state = Commands(cmd);
    const auto pipeline = driver.pipeline_states.find(state.pipeline);
    if (pipeline == driver.pipeline_states.end()) {
        driver.misuse.push_back("a draw without a pipeline");
        return;
    }
    draw.pipeline = state.pipeline;
    draw.vertex_module = driver.modules[pipeline->second.vertex_module];
    draw.vertex_code = driver.module_code[pipeline->second.vertex_module];
    draw.fragment_module = driver.modules[pipeline->second.fragment_module];
    draw.streams = driver.gpu.dynamic_inputs ? state.inputs : pipeline->second.streams;
    draw.color_formats = state.color_formats;
    draw.extent = state.extent;
    draw.image_views = state.image_views;
    draw.samplers = state.samplers;
    if (state.color_formats.size() == pipeline->second.color_formats.size() && state.color_formats != pipeline->second.color_formats) {
        driver.misuse.push_back("the pipeline's color formats are not the attached ones");
    }
    state.commands.push_back({[draw = std::move(draw), buffers = state.vertex_buffers, index = state.index, index16 = state.index16]() mutable {
        driver.Fetch(draw, buffers, index, index16);
        driver.draws.push_back(std::move(draw));
    }});
}
VKAPI_ATTR void VKAPI_CALL CmdDraw(VkCommandBuffer cmd, uint32_t count, uint32_t instances, uint32_t first_vertex, uint32_t first_instance) {
    RecordDraw(cmd, {.count = count, .instances = instances, .first_vertex = first_vertex, .first_instance = first_instance});
}
VKAPI_ATTR void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer cmd, uint32_t count, uint32_t instances, uint32_t, int32_t vertex_offset, uint32_t first_instance) {
    RecordDraw(cmd, {.indexed = true, .count = count, .instances = instances, .first_vertex = u32(vertex_offset), .first_instance = first_instance});
}
VKAPI_ATTR VkResult VKAPI_CALL Submit(VkQueue, uint32_t count, const VkSubmitInfo* infos, VkFence) {
    std::scoped_lock lock{driver.mutex};
    for (u32 i = 0; i < count; ++i) {
        for (u32 c = 0; c < infos[i].commandBufferCount; ++c) {
            for (auto& command : Commands(infos[i].pCommandBuffers[c]).commands) {
                command.run();
            }
            Commands(infos[i].pCommandBuffers[c]).commands.clear();
        }
    }
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL AllocateSets(VkDevice, const VkDescriptorSetAllocateInfo* info, VkDescriptorSet* out) {
    for (u32 i = 0; i < info->descriptorSetCount; ++i) {
        out[i] = reinterpret_cast<VkDescriptorSet>(driver.New("AllocateSets"));
    }
    return VK_SUCCESS;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProc(VkDevice, const char* name) { return GetProc({}, name); }

PFN_vkVoidFunction Find(std::string_view name) {
#define ENTRY(vulkan_name, ...) {vulkan_name, reinterpret_cast<PFN_vkVoidFunction>(&__VA_ARGS__)}
    static const std::map<std::string_view, PFN_vkVoidFunction> entries{
        ENTRY("vkGetInstanceProcAddr", GetProc),
        ENTRY("vkGetDeviceProcAddr", GetDeviceProc),
        ENTRY("vkEnumerateInstanceVersion", EnumerateInstanceVersion),
        ENTRY("vkEnumerateInstanceLayerProperties", EnumerateNoLayers),
        ENTRY("vkEnumerateInstanceExtensionProperties", EnumerateNoExtensions),
        ENTRY("vkGetPhysicalDeviceToolProperties", EnumerateNoTools),
        ENTRY("vkCreateInstance", CreateInstance),
        ENTRY("vkEnumeratePhysicalDevices", EnumeratePhysicalDevices),
        ENTRY("vkEnumerateDeviceExtensionProperties", EnumerateDeviceExtensions),
        ENTRY("vkGetPhysicalDeviceProperties", GetProperties),
        ENTRY("vkGetPhysicalDeviceProperties2", GetProperties2),
        ENTRY("vkGetPhysicalDeviceFeatures2", GetFeatures2),
        ENTRY("vkGetPhysicalDeviceFormatProperties2", GetFormatProperties2),
        ENTRY("vkGetPhysicalDeviceMemoryProperties", GetMemoryProperties),
        ENTRY("vkGetPhysicalDeviceMemoryProperties2", GetMemoryProperties2),
        ENTRY("vkGetPhysicalDeviceQueueFamilyProperties", GetQueueFamilies),
        ENTRY("vkCreateDevice", CreateDevice),
        ENTRY("vkGetDeviceQueue", GetQueue),
        ENTRY("vkAllocateCommandBuffers", AllocateCommandBuffers),
        ENTRY("vkGetSemaphoreCounterValue", GetSemaphoreValue),
        ENTRY("vkCreatePipelineCache", CreateObject<VkPipelineCacheCreateInfo, VkPipelineCache>),
        ENTRY("vkDestroyPipelineCache", DestroyObject<VkPipelineCache>),
        ENTRY("vkCreateDescriptorSetLayout", CreateObject<VkDescriptorSetLayoutCreateInfo, VkDescriptorSetLayout>),
        ENTRY("vkDestroyDescriptorSetLayout", DestroyObject<VkDescriptorSetLayout>),
        ENTRY("vkCreatePipelineLayout", CreateObject<VkPipelineLayoutCreateInfo, VkPipelineLayout>),
        ENTRY("vkDestroyPipelineLayout", DestroyObject<VkPipelineLayout>),
        ENTRY("vkCreateShaderModule", CreateModule),
        ENTRY("vkAllocateMemory", AllocateMemory),
        ENTRY("vkFreeMemory", FreeMemory),
        ENTRY("vkMapMemory", MapMemory),
        ENTRY("vkCreateBuffer", CreateBuffer),
        ENTRY("vkDestroyBuffer", DestroyBuffer),
        ENTRY("vkGetBufferDeviceAddress", BufferAddress),
        ENTRY("vkGetBufferMemoryRequirements", BufferRequirements),
        ENTRY("vkGetBufferMemoryRequirements2", BufferRequirements2),
        ENTRY("vkGetDeviceBufferMemoryRequirements", DeviceBufferRequirements),
        ENTRY("vkBindBufferMemory", BindBufferMemory),
        ENTRY("vkBindBufferMemory2", BindBufferMemory2),
        ENTRY("vkCreateImage", CreateImage),
        ENTRY("vkDestroyImage", DestroyObject<VkImage>),
        ENTRY("vkGetImageMemoryRequirements", ImageRequirements),
        ENTRY("vkGetImageMemoryRequirements2", ImageRequirements2),
        ENTRY("vkGetPhysicalDeviceImageFormatProperties2", ImageFormatProperties2),
        ENTRY("vkCreateImageView", CreateView),
        ENTRY("vkDestroyImageView", DestroyObject<VkImageView>),
        ENTRY("vkCreateQueryPool", CreateObject<VkQueryPoolCreateInfo, VkQueryPool>),
        ENTRY("vkCreateFence", CreateObject<VkFenceCreateInfo, VkFence>),
        ENTRY("vkAllocateDescriptorSets", AllocateSets),
        ENTRY("vkBeginCommandBuffer", BeginCommands),
        ENTRY("vkQueueSubmit", Submit),
        ENTRY("vkCmdBindPipeline", CmdBindPipeline),
        ENTRY("vkCmdSetVertexInputEXT", CmdSetVertexInput),
        ENTRY("vkCmdBindVertexBuffers", CmdBindVertexBuffers),
        ENTRY("vkCmdBindVertexBuffers2", CmdBindVertexBuffers2),
        ENTRY("vkCmdBindIndexBuffer", CmdBindIndexBuffer),
        ENTRY("vkCmdBeginRendering", CmdBeginRendering),
        ENTRY("vkCmdPushDescriptorSetKHR", CmdPushDescriptors),
        ENTRY("vkCmdCopyBuffer", CmdCopyBuffer),
        ENTRY("vkCmdDraw", CmdDraw),
        ENTRY("vkCmdDrawIndexed", CmdDrawIndexed),
        ENTRY("vkCreateCommandPool", CreateObject<VkCommandPoolCreateInfo, VkCommandPool>),
        ENTRY("vkCreateDescriptorPool", CreateObject<VkDescriptorPoolCreateInfo, VkDescriptorPool>),
        ENTRY("vkCreateSemaphore", CreateObject<VkSemaphoreCreateInfo, VkSemaphore>),
        ENTRY("vkCreateGraphicsPipelines", CreateGraphics),
        ENTRY("vkDestroyPipeline", DestroyObject<VkPipeline>),
        ENTRY("vkCreateSampler", CreateSampler),
        ENTRY("vkDestroySampler", DestroyObject<VkSampler>),
    };
#undef ENTRY
    if (const auto found = entries.find(name); found != entries.end()) {
        return found->second;
    }
    for (const std::string_view suffix : {"KHR", "EXT"}) {
        if (name.ends_with(suffix)) {
            return Find(name.substr(0, name.size() - suffix.size()));
        }
    }
    return reinterpret_cast<PFN_vkVoidFunction>(&Nothing);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetProc(VkInstance, const char* name) { return Find(name); }

// In force before main: no path of these programs starts with the entry point that opens this computer's own driver.
[[maybe_unused]] const bool kInjected = (Vulkan::vulkan_entry_point = &GetProc, true);
constexpr int kRealDriver = 31;
#ifdef TSR_BR02_DEFECT
void DefectBeforeStart();
#endif
/// Called before every Vulkan::Instance, which would load the real driver without the simulated entry point.
void RequireSimulatedDriver() {
#ifdef TSR_BR02_DEFECT
    DefectBeforeStart();
#endif
    if (Vulkan::vulkan_entry_point != &GetProc) {
        std::printf("isolation: refused to start Vulkan without the simulated driver\n");
        std::fflush(stdout);
        std::_Exit(kRealDriver);
    }
}

} // namespace
