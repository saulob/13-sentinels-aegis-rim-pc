// The Vulkan pipeline cache, its warm-up and its recovery: the renderer's own code over a simulated driver that refuses,
// delays and records calls. No graphics card, window or Vulkan loader; what a simulated GPU does proves nothing about a real one.
#include <array>
#include <algorithm>
#include <atomic>
#include <barrier>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <fstream>
#include <sys/resource.h>
#endif

#include "common/elf_info.h"
#include "common/hash.h"
#include "common/path_util.h"
#include "common/serdes.h"
#include "tsr_toggles.h"
#include "video_core/amdgpu/liverpool.h"
#include "video_core/cache_files.h"
#include "video_core/cache_request_queue.h"
#include "video_core/cache_storage.h"
#include "video_core/renderer_vulkan/vk_async_compiler.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_pipeline_recovery.h"
#include "video_core/renderer_vulkan/vk_pipeline_serialization.h"
#include "video_core/renderer_vulkan/vk_platform.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

#include "announced.h"
#include "bugreports01_refusals.h"
#include "incident_report.h"
#include "log_scrubber.h"

// Normally the loader's: this test links the video core without it.
extern "C" {
std::uint64_t runtime_disabled_optimizations = 0;
__thread sigjmp_buf* runtime_fault_recover = nullptr;
#ifdef _WIN32
int tsr_setjmp(sigjmp_buf) {
    std::abort(); // only draw preparation calls it
}
#endif
}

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

namespace Vulkan {
struct PipelineCacheProbe {
    static void Pump(PipelineCache& cache) { cache.PumpWarmUp(); }
    static WarmUpCounts Counts(const PipelineCache& cache) { return cache.CountWarmUp(); }
    static void Seed(PipelineCache& cache) { cache.SeedWorkerCaches(); }
    static vk::PipelineCache Main(const PipelineCache& cache) { return *cache.pipeline_cache; }
    static bool Serial(const PipelineCache& cache) { return cache.build_gate.Serial(); }
    static unsigned Running(const PipelineCache& cache) { return cache.build_gate.Running(); }
    static bool Restore(PipelineCache& cache, u64 hash) { return cache.RestoreStoredProgram(hash); }
    static size_t Permutations(const PipelineCache& cache, u64 hash) {
        const auto program = cache.program_cache.find(hash);
        return program == cache.program_cache.end() ? 0 : program->second->modules.size();
    }
    static const GraphicsPipeline* Draw(PipelineCache& cache, const GraphicsPipelineKey& key, const Shader::Info& vertex,
                                        const Shader::Info& fragment, vk::ShaderModule module) {
        cache.sel.graphics_key = key;
        cache.sel.fetch_shader.reset();
        cache.sel.infos.fill(nullptr);
        cache.sel.modules.fill(nullptr);
        for (const auto* info : {&vertex, &fragment}) {
            cache.sel.infos[u32(info->sw_stage)] = info;
            cache.sel.modules[u32(info->sw_stage)] = module;
        }
        return cache.CompileGraphics();
    }
    static const ComputePipeline* Dispatch(PipelineCache& cache, ComputePipelineKey key, const Shader::Info& info, vk::ShaderModule module) {
        cache.compute_key = key;
        cache.sel.infos.fill(nullptr);
        cache.sel.infos[0] = &info;
        cache.sel.modules[0] = module;
        return cache.CompileCompute();
    }
    static bool Holds(const PipelineCache& cache, const GraphicsPipelineKey& key) { return cache.graphics_pipelines.contains(key); }
    // The published key whose pipeline the test gave this id, as it is in the renderer's table.
    static std::optional<GraphicsPipelineKey> KeyOf(const PipelineCache& cache, u32 id) {
        for (const auto& [key, pipeline] : cache.graphics_pipelines) {
            if (key.patch_control_points == id) {
                return key;
            }
        }
        return std::nullopt;
    }
    static size_t Published(const PipelineCache& cache) { return cache.graphics_pipelines.size() + cache.compute_pipelines.size(); }
    static size_t Nulls(const PipelineCache& cache) {
        size_t nulls = 0;
        for (const auto& [key, pipeline] : cache.graphics_pipelines) {
            nulls += !pipeline || !pipeline->Handle();
        }
        for (const auto& [key, pipeline] : cache.compute_pipelines) {
            nulls += !pipeline || !pipeline->Handle();
        }
        return nulls;
    }
};
} // namespace Vulkan

namespace {

namespace fs = std::filesystem;
using fixture::Scenario;
using PipelineCachePolicy::BuildGate;
using Probe = Vulkan::PipelineCacheProbe;
using Vulkan::DriverActivity;
using Vulkan::RecoveryLog;
using Vulkan::ResultText;

constexpr std::chrono::seconds kPatience{60}; // a wait this long means a deadlock

// ------------------------------------------------------- the simulated driver ---

struct Gpu {
    const char* name;
    u32 vendor, device;
    VkDriverId driver;
    u32 version;
    bool integrated, dynamic_inputs, binaries;
};
constexpr Gpu kRadeon5900HS{"AMD Radeon(TM) Graphics", 0x1002, 0x1638, VK_DRIVER_ID_AMD_PROPRIETARY, 0x800117, true, true, false};
constexpr Gpu kRx580{"Radeon RX 580 2048SP", 0x1002, 0x6FDF, VK_DRIVER_ID_AMD_PROPRIETARY, 0x800117, false, false, false};
constexpr Gpu kGeForce{"NVIDIA GeForce RTX 3080", 0x10DE, 0x2206, VK_DRIVER_ID_NVIDIA_PROPRIETARY, 0x8C5D0000, false, true, true};
constexpr Gpu kIntel{"Intel(R) Arc(TM) A770 Graphics", 0x8086, 0x56A0, VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, 0x1950E3, false, true, false};
constexpr Gpu kMesa{"AMD Radeon RX 6800 XT (RADV NAVI21)", 0x1002, 0x73BF, VK_DRIVER_ID_MESA_RADV, 0x6402003, false, true, true};
constexpr Gpu kSteamDeck{"AMD Custom GPU 0405 (RADV VANGOGH)", 0x1002, 0x163F, VK_DRIVER_ID_MESA_RADV, 0x6402003, true, true, true};

enum Kind : size_t { kPipeline, kCache, kSetLayout, kPipelineLayout, kShaderModule, kBinary, kOther, kKinds };
constexpr const char* kKindNames[kKinds] = {"pipeline", "pipeline cache", "descriptor set layout", "pipeline layout", "shader module", "pipeline binary", "object"};

// One pipeline creation. `id` is what the test put in the key's patch control points, 0 for compute.
struct Compile {
    u32 id = 0;
    bool compute = false, with_cache = false, restored = false, on_test_thread = false;
    bool static_inputs = false; // the vertex inputs are part of it
    u32 attributes = 0, bindings = 0;
    u32 others = 0;  // creations already running
    u32 attempt = 0; // of this id, from 1
};
struct Answer {
    VkResult result = VK_SUCCESS;
    enum { Valid, Null, Stale } handle = Valid;
};
struct Merge {
    u64 destination = 0;
    std::vector<u64> sources;
    u32 ordinal = 0; // from 1
    bool source_in_use = false;
};

template <typename Handle> u64 Number(Handle handle) { return reinterpret_cast<u64>(handle); }

class Driver {
public:
    void Reset(const Gpu& new_gpu) {
        std::scoped_lock lock{mutex};
        gpu = new_gpu;
        compile = {};
        merge = {};
        object = {};
        hold = {};
        allowed.clear();
        compiles.clear();
        merges.clear();
        failed_destinations.clear();
        misuse.clear();
        lines.clear();
        attempts.clear();
        live.clear();
        ids.clear();
        users.clear();
        merging.clear();
        created.fill(0);
        destroyed.fill(0);
        running = most_running = held = refused = 0;
        test_thread = std::this_thread::get_id();
    }

    // What the driver answers. Set before the calls they are for.
    std::function<Answer(const Compile&)> compile;
    std::function<VkResult(const Merge&)> merge;
    std::function<VkResult(Kind)> object;
    Gpu gpu{};

    // Creations that match wait inside the driver until Allow or Release.
    void Hold(std::function<bool(const Compile&)> which) {
        std::scoped_lock lock{mutex};
        hold = std::move(which);
    }
    void Allow(u32 id) {
        std::scoped_lock lock{mutex};
        allowed.insert(id);
        changed.notify_all();
    }
    void Release() {
        std::scoped_lock lock{mutex};
        hold = {};
        changed.notify_all();
    }
    bool WaitHeld(u32 count) {
        return Until([&] { return held >= count; });
    }
    bool WaitRefused(u32 count) {
        return Until([&] { return refused >= count; });
    }
    bool WaitCreated(u32 pipelines) {
        return Until([&] { return created[kPipeline] >= pipelines; });
    }

    template <typename Value> Value Read(Value Driver::*member) {
        std::scoped_lock lock{mutex};
        return this->*member;
    }
    u32 Compiles() {
        std::scoped_lock lock{mutex};
        return u32(compiles.size());
    }
    u32 Restored() {
        std::scoped_lock lock{mutex};
        return u32(std::ranges::count_if(compiles, &Compile::restored));
    }
    u32 Attempts(u32 id) {
        std::scoped_lock lock{mutex};
        return attempts[id];
    }
    u32 Live(Kind kind) {
        std::scoped_lock lock{mutex};
        return u32(std::ranges::count_if(live, [&](const auto& object_) { return object_.second == kind; }));
    }
    bool IsLive(u64 handle) {
        std::scoped_lock lock{mutex};
        return live.contains(handle);
    }
    u32 Created(Kind kind) {
        std::scoped_lock lock{mutex};
        return created[kind];
    }
    u32 Destroyed(Kind kind) {
        std::scoped_lock lock{mutex};
        return destroyed[kind];
    }

    void Log(std::string_view line) {
        std::scoped_lock lock{mutex};
        lines.emplace_back(line);
    }
    std::string LogText() {
        std::scoped_lock lock{mutex};
        std::string text;
        for (const auto& line : lines) {
            text += line + "\n";
        }
        return text;
    }
    bool Logged(std::string_view text) { return LogText().find(text) != std::string::npos; }

    // The driver's side of the entry points.
    u64 New(Kind kind) {
        std::scoped_lock lock{mutex};
        return NewLocked(kind);
    }
    void Gone(Kind kind, u64 handle) {
        std::scoped_lock lock{mutex};
        if (!handle) {
            return;
        }
        if (!live.erase(handle)) {
            misuse.push_back(std::string("double destruction of a ") + kKindNames[kind]);
            return;
        }
        ++destroyed[kind];
        if (users[handle] || merging.contains(handle)) {
            misuse.push_back(std::string("destruction in use of a ") + kKindNames[kind]);
        }
    }
    VkResult Refusal(Kind kind) {
        std::function<VkResult(Kind)> answer;
        {
            std::scoped_lock lock{mutex};
            answer = object;
        }
        return answer ? answer(kind) : VK_SUCCESS;
    }
    VkResult Create(u64 cache, const std::vector<u64>& uses, Compile call, VkPipeline* out) {
        std::function<Answer(const Compile&)> answer;
        {
            std::unique_lock lock{mutex};
            for (const u64 handle : uses) {
                if (!live.contains(handle)) {
                    misuse.push_back("a pipeline creation used a destroyed object");
                }
            }
            if (cache && !live.contains(cache)) {
                misuse.push_back("a pipeline creation used a destroyed pipeline cache");
            }
            if (cache && merging.contains(cache)) {
                misuse.push_back("a pipeline cache was used while it was the destination of a merge");
            }
            users[cache] += cache != 0;
            call.with_cache = cache != 0;
            call.on_test_thread = std::this_thread::get_id() == test_thread;
            call.others = running++;
            call.attempt = ++attempts[call.id];
            most_running = std::max(most_running, running);
            compiles.push_back(call);
            if (hold && hold(call)) {
                ++held;
                changed.notify_all();
                if (!changed.wait_for(lock, kPatience, [&] { return !hold || allowed.contains(call.id); })) {
                    misuse.push_back("a held creation was never released");
                }
                --held;
            }
            answer = compile;
        }
        const Answer given = answer ? answer(call) : Answer{};
        std::scoped_lock lock{mutex};
        --running;
        users[cache] -= cache != 0;
        u64 handle = 0;
        if (given.result == VK_SUCCESS && given.handle == Answer::Valid) {
            handle = NewLocked(kPipeline);
            ids[handle] = call.id;
        } else {
            ++refused;
            handle = given.handle == Answer::Stale ? ++next : 0;
        }
        *out = reinterpret_cast<VkPipeline>(handle);
        changed.notify_all();
        return given.result;
    }
    VkResult MergeCaches(u64 destination, std::vector<u64> sources) {
        std::function<VkResult(const Merge&)> answer;
        Merge call{destination, std::move(sources)};
        {
            std::scoped_lock lock{mutex};
            if (!live.contains(destination) || !std::ranges::all_of(call.sources, [&](u64 source) { return live.contains(source); })) {
                misuse.push_back("a merge used a destroyed pipeline cache");
            }
            if (users[destination] || !merging.insert(destination).second) {
                misuse.push_back("the destination of a merge was in use");
            }
            call.source_in_use = std::ranges::any_of(call.sources, [&](u64 source) { return users[source] > 0; });
            call.ordinal = u32(merges.size()) + 1;
            merges.push_back(call);
            answer = merge;
        }
        const VkResult result = answer ? answer(call) : VK_SUCCESS;
        std::scoped_lock lock{mutex};
        merging.erase(destination);
        if (result != VK_SUCCESS) {
            failed_destinations.insert(destination);
        }
        return result;
    }
    u32 IdOf(u64 handle) {
        std::scoped_lock lock{mutex};
        return ids[handle];
    }
    void Identify(u64 handle, u32 id) {
        std::scoped_lock lock{mutex};
        ids[handle] = id;
    }

    std::vector<Merge> merges;
    std::vector<Compile> compiles;
    std::vector<std::string> misuse;
    std::set<u64> failed_destinations;
    u32 running = 0, most_running = 0, held = 0, refused = 0;

private:
    bool Until(const std::function<bool()>& reached) {
        std::unique_lock lock{mutex};
        return changed.wait_for(lock, kPatience, reached);
    }
    u64 NewLocked(Kind kind) {
        live[++next] = kind;
        ++created[kind];
        changed.notify_all();
        return next;
    }

    std::mutex mutex;
    std::condition_variable changed;
    std::function<bool(const Compile&)> hold;
    std::set<u32> allowed;
    std::map<u32, u32> attempts;
    std::map<u64, Kind> live;
    std::map<u64, u32> ids;
    std::map<u64, u32> users;
    std::set<u64> merging;
    std::array<u32, kKinds> created{}, destroyed{};
    std::vector<std::string> lines;
    std::thread::id test_thread;
    u64 next = 0x1000; // never reused
};
Driver driver;

class Store;
class Session;
// What the first failed check of a scenario prints: the state as it is then, read and not changed.
struct Evidence {
    const Store* store = nullptr;
    const Session* session = nullptr;
    std::string last_store, last_session, last_draw, last_wait; // once they are gone
    u32 errors_before = 0; // when the scenario began
};
Evidence evidence;
std::string DescribeEvidence();
u32 ErrorsSince(u32 total, u32 before) { return total - before; }

void CheckIs(long long received, long long expected, const std::string& what, int line) {
    const bool same = received == expected;
    fixture::Check(same, line, same ? what : fmt::format("{}: received {}, expected {}", what, received, expected));
}
// Never the path's text: it can hold the player's name.
std::string PathShape(const fs::path& path) {
    const auto utf8 = path.generic_u8string();
    const std::string_view text(reinterpret_cast<const char*>(utf8.data()), utf8.size());
    const char* root = text.starts_with("//?/UNC/") ? "extended network" : text.starts_with("//?/") ? "extended" : text.starts_with("//./") ? "device"
                       : text.starts_with("//") ? "network" : path.is_absolute() ? "absolute" : "relative";
    const auto& native = path.native();
    return fmt::format("{} of {} units, {} '\\' and {} '/'", root, native.size(), std::ranges::count(native, fs::path::value_type('\\')),
                       std::ranges::count(native, fs::path::value_type('/')));
}
void CheckSamePath(const fs::path& received, const fs::path& expected, int line) {
    const auto &left = received.native(), &right = expected.native();
    if (received == expected && left == right) {
        fixture::Check(true, line, "the same path");
        return;
    }
    const size_t at = std::ranges::mismatch(left, right).in1 - left.begin();
    std::error_code error;
    const bool there = fs::exists(expected, error);
    fixture::Check(false, line,
                   fmt::format("another path: received {}, expected {}; first difference at unit {} (code {:#x}, expected {:#x}); normalised {}; expected file {}; LongPath of the received one {}",
                               PathShape(received), PathShape(expected), at, at < left.size() ? u32(left[at]) : 0u, at < right.size() ? u32(right[at]) : 0u,
                               received.lexically_normal() == received ? "unchanged" : "changes it", there ? "exists" : "does not exist",
                               PipelineCacheFiles::LongPath(received) == received ? "keeps it" : "changes it"));
}
#define CHECK_SAME_PATH(received, expected) CheckSamePath(received, expected, __LINE__)

#define CHECK_IS(received, expected) CheckIs(static_cast<long long>(received), static_cast<long long>(expected), #received, __LINE__)

template <Kind kind, typename Info, typename Handle>
VKAPI_ATTR VkResult VKAPI_CALL CreateObject(VkDevice, const Info*, const VkAllocationCallbacks*, Handle* out) {
    const VkResult result = driver.Refusal(kind);
    *out = result == VK_SUCCESS ? reinterpret_cast<Handle>(driver.New(kind)) : Handle{};
    return result;
}
template <Kind kind, typename Handle>
VKAPI_ATTR void VKAPI_CALL DestroyObject(VkDevice, Handle handle, const VkAllocationCallbacks*) {
    driver.Gone(kind, Number(handle));
}
VKAPI_ATTR VkResult VKAPI_CALL Nothing() { return VK_SUCCESS; }

VKAPI_ATTR VkResult VKAPI_CALL EnumerateInstanceVersion(uint32_t* version) {
    *version = VK_MAKE_API_VERSION(0, 1, 3, 260);
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL EnumerateInstanceLayers(uint32_t* count, VkLayerProperties*) {
    *count = 0;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL EnumerateInstanceExtensions(const char*, uint32_t* count, VkExtensionProperties*) {
    *count = 0;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL EnumerateTools(VkPhysicalDevice, uint32_t* count, VkPhysicalDeviceToolProperties*) {
    *count = 0;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance* out) {
    *out = reinterpret_cast<VkInstance>(driver.New(kOther));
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
                                   VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME};
    if (driver.gpu.dynamic_inputs) {
        names.push_back(VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME);
    }
    if (driver.gpu.binaries) {
        names.insert(names.end(), {VK_KHR_MAINTENANCE_5_EXTENSION_NAME, VK_KHR_PIPELINE_BINARY_EXTENSION_NAME});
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
    out->driverVersion = driver.gpu.version;
    out->vendorID = driver.gpu.vendor;
    out->deviceID = driver.gpu.device;
    out->deviceType = driver.gpu.integrated ? VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU : VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    std::snprintf(out->deviceName, sizeof(out->deviceName), "%s", driver.gpu.name);
    out->limits.bufferImageGranularity = out->limits.nonCoherentAtomSize = 1;
    out->limits.minStorageBufferOffsetAlignment = 4;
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
            auto* properties = reinterpret_cast<VkPhysicalDeviceDriverProperties*>(item);
            properties->driverID = driver.gpu.driver;
            std::snprintf(properties->driverName, sizeof(properties->driverName), "simulated driver");
        } else if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES) {
            reinterpret_cast<VkPhysicalDeviceVulkan11Properties*>(item)->subgroupSize = 64;
        } else if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES) {
            reinterpret_cast<VkPhysicalDeviceVulkan13Properties*>(item)->maxSubgroupSize = 64;
        } else if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR) {
            reinterpret_cast<VkPhysicalDevicePushDescriptorPropertiesKHR*>(item)->maxPushDescriptors = 32;
        }
    });
}
VKAPI_ATTR void VKAPI_CALL GetFeatures2(VkPhysicalDevice, VkPhysicalDeviceFeatures2* out) {
    EachNext(out->pNext, [](VkBaseOutStructure* item) {
        if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT) {
            auto* features = reinterpret_cast<VkPhysicalDeviceRobustness2FeaturesEXT*>(item);
            features->robustBufferAccess2 = features->robustImageAccess2 = features->nullDescriptor = VK_TRUE;
        } else if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) {
            reinterpret_cast<VkPhysicalDeviceVulkan13Features*>(item)->subgroupSizeControl = VK_TRUE;
        } else if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR) {
            reinterpret_cast<VkPhysicalDeviceMaintenance5FeaturesKHR*>(item)->maintenance5 = driver.gpu.binaries;
        } else if (item->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_BINARY_FEATURES_KHR) {
            reinterpret_cast<VkPhysicalDevicePipelineBinaryFeaturesKHR*>(item)->pipelineBinaries = driver.gpu.binaries;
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
    *out = reinterpret_cast<VkDevice>(driver.New(kOther));
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL GetQueue(VkDevice, uint32_t, uint32_t, VkQueue* out) { *out = reinterpret_cast<VkQueue>(u64{0x20}); }
VKAPI_ATTR VkResult VKAPI_CALL AllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo* info, VkCommandBuffer* out) {
    for (uint32_t i = 0; i < info->commandBufferCount; ++i) {
        out[i] = reinterpret_cast<VkCommandBuffer>(driver.New(kOther));
    }
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL GetSemaphoreValue(VkDevice, VkSemaphore, uint64_t* value) {
    *value = u64{1} << 40;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL MergeCaches(VkDevice, VkPipelineCache destination, uint32_t count, const VkPipelineCache* sources) {
    std::vector<u64> numbers;
    for (uint32_t i = 0; i < count; ++i) {
        numbers.push_back(Number(sources[i]));
    }
    return driver.MergeCaches(Number(destination), std::move(numbers));
}
VKAPI_ATTR VkResult VKAPI_CALL CreateGraphics(VkDevice, VkPipelineCache cache, uint32_t, const VkGraphicsPipelineCreateInfo* info, const VkAllocationCallbacks*, VkPipeline* out) {
    std::vector<u64> uses;
    for (uint32_t i = 0; i < info->stageCount; ++i) {
        uses.push_back(Number(info->pStages[i].module));
    }
    if (info->layout) {
        uses.push_back(Number(info->layout));
    }
    Compile call{.id = info->pTessellationState->patchControlPoints};
    const auto* next = static_cast<const VkBaseInStructure*>(info->pNext);
    call.restored = next && next->sType == VK_STRUCTURE_TYPE_PIPELINE_BINARY_INFO_KHR;
    if (const auto* input = info->pVertexInputState) {
        call.static_inputs = true;
        call.attributes = input->vertexAttributeDescriptionCount;
        call.bindings = input->vertexBindingDescriptionCount;
    }
    return driver.Create(Number(cache), uses, call, out);
}
VKAPI_ATTR VkResult VKAPI_CALL CreateCompute(VkDevice, VkPipelineCache cache, uint32_t, const VkComputePipelineCreateInfo* info, const VkAllocationCallbacks*, VkPipeline* out) {
    return driver.Create(Number(cache), {Number(info->stage.module), Number(info->layout)}, {.compute = true}, out);
}
void SetKey(VkPipelineBinaryKeyKHR* key, u32 id) {
    key->keySize = sizeof(id);
    std::memcpy(key->key, &id, sizeof(id));
}
VKAPI_ATTR VkResult VKAPI_CALL GetPipelineKey(VkDevice, const VkPipelineCreateInfoKHR* info, VkPipelineBinaryKeyKHR* key) {
    const auto* graphics = info ? static_cast<const VkGraphicsPipelineCreateInfo*>(info->pNext) : nullptr;
    SetKey(key, graphics ? graphics->pTessellationState->patchControlPoints : driver.gpu.version);
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL CreateBinaries(VkDevice, const VkPipelineBinaryCreateInfoKHR* info, const VkAllocationCallbacks*, VkPipelineBinaryHandlesInfoKHR* out) {
    const auto* stored = info->pKeysAndDataInfo;
    const uint32_t count = stored ? stored->binaryCount : 1;
    for (uint32_t i = 0; out->pPipelineBinaries && i < count; ++i) {
        const u64 handle = driver.New(kBinary);
        u32 id = driver.IdOf(Number(info->pipeline));
        if (stored) {
            std::memcpy(&id, stored->pPipelineBinaryData[i].pData, sizeof(id));
        }
        driver.Identify(handle, id);
        out->pPipelineBinaries[i] = reinterpret_cast<VkPipelineBinaryKHR>(handle);
    }
    out->pipelineBinaryCount = count;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL GetBinaryData(VkDevice, const VkPipelineBinaryDataInfoKHR* info, VkPipelineBinaryKeyKHR* key, size_t* size, void* data) {
    const u32 id = driver.IdOf(Number(info->pipelineBinary));
    SetKey(key, id);
    if (data) {
        std::memcpy(data, &id, sizeof(id));
    }
    *size = sizeof(id);
    return VK_SUCCESS;
}

PFN_vkVoidFunction Find(std::string_view name);
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProc(VkInstance, const char* name) { return Find(name); }
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProc(VkDevice, const char* name) { return Find(name); }

PFN_vkVoidFunction Find(std::string_view name) {
#define ENTRY(vulkan_name, ...) {vulkan_name, reinterpret_cast<PFN_vkVoidFunction>(&__VA_ARGS__)}
    static const std::map<std::string_view, PFN_vkVoidFunction> entries{
        ENTRY("vkGetInstanceProcAddr", GetInstanceProc),
        ENTRY("vkGetDeviceProcAddr", GetDeviceProc),
        ENTRY("vkEnumerateInstanceVersion", EnumerateInstanceVersion),
        ENTRY("vkEnumerateInstanceLayerProperties", EnumerateInstanceLayers),
        ENTRY("vkEnumerateInstanceExtensionProperties", EnumerateInstanceExtensions),
        ENTRY("vkGetPhysicalDeviceToolProperties", EnumerateTools),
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
        ENTRY("vkCreatePipelineCache", CreateObject<kCache, VkPipelineCacheCreateInfo, VkPipelineCache>),
        ENTRY("vkDestroyPipelineCache", DestroyObject<kCache, VkPipelineCache>),
        ENTRY("vkMergePipelineCaches", MergeCaches),
        ENTRY("vkCreateDescriptorSetLayout", CreateObject<kSetLayout, VkDescriptorSetLayoutCreateInfo, VkDescriptorSetLayout>),
        ENTRY("vkDestroyDescriptorSetLayout", DestroyObject<kSetLayout, VkDescriptorSetLayout>),
        ENTRY("vkCreatePipelineLayout", CreateObject<kPipelineLayout, VkPipelineLayoutCreateInfo, VkPipelineLayout>),
        ENTRY("vkDestroyPipelineLayout", DestroyObject<kPipelineLayout, VkPipelineLayout>),
        ENTRY("vkCreateShaderModule", CreateObject<kShaderModule, VkShaderModuleCreateInfo, VkShaderModule>),
        ENTRY("vkDestroyShaderModule", DestroyObject<kShaderModule, VkShaderModule>),
        ENTRY("vkCreateCommandPool", CreateObject<kOther, VkCommandPoolCreateInfo, VkCommandPool>),
        ENTRY("vkCreateDescriptorPool", CreateObject<kOther, VkDescriptorPoolCreateInfo, VkDescriptorPool>),
        ENTRY("vkCreateSemaphore", CreateObject<kOther, VkSemaphoreCreateInfo, VkSemaphore>),
        ENTRY("vkCreateGraphicsPipelines", CreateGraphics),
        ENTRY("vkCreateComputePipelines", CreateCompute),
        ENTRY("vkDestroyPipeline", DestroyObject<kPipeline, VkPipeline>),
        ENTRY("vkGetPipelineKeyKHR", GetPipelineKey),
        ENTRY("vkCreatePipelineBinariesKHR", CreateBinaries),
        ENTRY("vkGetPipelineBinaryDataKHR", GetBinaryData),
        ENTRY("vkDestroyPipelineBinaryKHR", DestroyObject<kBinary, VkPipelineBinaryKHR>),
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

// --------------------------------------------------------- made-up pipelines ---

constexpr std::array<u32, 16> kUserData{};
constexpr std::array<u32, 8> kCode{};
constexpr u64 kComputeHash = 0xC0000001;

struct Entry {
    u32 id = 0;
    u32 attributes = 0;         // of the vertex shader
    bool static_inputs = false; // stored by a GPU without dynamic vertex input
};
std::vector<Entry> Ids(u32 first, u32 last) {
    std::vector<Entry> entries;
    for (u32 id = first; id <= last; ++id) {
        entries.push_back({.id = id});
    }
    return entries;
}

u64 VertexHash(const Entry& entry) { return 0xA0000000 + entry.attributes * 0x100 + entry.id % 8; }
u64 FragmentHash(const Entry& entry) { return 0xF0000000 + entry.id % 8; }

Vulkan::GraphicsPipelineKey Key(const Entry& entry) {
    Vulkan::GraphicsPipelineKey key;
    key.patch_control_points = entry.id;
    key.prim_type = AmdGpu::PrimitiveType::TriangleList;
    key.polygon_mode = AmdGpu::PolygonMode::Fill;
    key.logic_op = AmdGpu::ColorControl::LogicOp::Copy;
    key.num_samples = key.depth_samples = 1;
    key.stage_hashes[u32(Shader::SwStage::Vertex)] = HashCombine(VertexHash(entry), u64{0});
    key.stage_hashes[u32(Shader::SwStage::Fragment)] = HashCombine(FragmentHash(entry), u64{0});
    for (u32 i = 0; entry.static_inputs && i < entry.attributes; ++i) {
        key.vertex_buffer_formats[i] = vk::Format::eR32G32B32A32Sfloat;
    }
    return key;
}
Vulkan::GraphicsPipelineKey Key(u32 id) { return Key(Entry{.id = id}); }
u64 KeyHash(const Entry& entry) { return std::hash<Vulkan::GraphicsPipelineKey>{}(Key(entry)); }

Shader::Info MakeInfo(Shader::HwStage hw, Shader::SwStage sw, u64 hash) {
    return Shader::Info(hw, sw, Shader::ShaderParams{.user_data = kUserData, .code = kCode, .hash = hash});
}

void StoreShader(Shader::HwStage hw, Shader::SwStage sw, u64 hash, u32 attributes, size_t permutation = 0) {
    const auto info = MakeInfo(hw, sw, hash);
    Shader::StageSpecialization spec{};
    spec.info = &info;
    spec.runtime_info.Initialize(hw, sw);
    spec.runtime_info.props.num_input_vgprs = u32(permutation); // tells permutations apart
    if (attributes) {
        spec.fetch_shader_data.emplace();
        for (u32 i = 0; i < attributes; ++i) {
            spec.fetch_shader_data->attributes.push_back({.semantic = u8(i), .dest_vgpr = 0, .num_elements = 4, .sgpr_base = 0, .dword_offset = 0, .instance_data = 0, .inst_offset = 0});
        }
    }
    Vulkan::RegisterShaderMeta(info, spec.fetch_shader_data, spec, HashCombine(hash, u64(permutation)), permutation);
    Vulkan::RegisterShaderBinary({0x07230203, 0x00010600, 0, 1, 0, (1u << 16) | 56}, hash, permutation);
}

// The cache folder of one installed build.
class Store {
public:
    explicit Store(std::string serial = "CUSA19610", const std::string& version = "01.00", const fs::path& inside = {}, bool extended = false)
        : cache_folder_(inside.empty() ? root_.path() : root_.path() / inside), outer_(std::exchange(evidence.store, this)) {
        fs::create_directories(fixture::Long(cache_folder_));
        if (extended) {
            cache_folder_ = fixture::Long(cache_folder_);
        }
        Use(std::move(serial), version);
    }
    ~Store() {
        evidence.last_store = Describe();
        evidence.store = outer_;
    }
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    void Use(std::string serial, const std::string& version) {
        serial_ = std::move(serial);
        version_ = version;
        Common::FS::SetUserPath(Common::FS::PathType::CacheDir, cache_folder_);
        Core::Emulator::IdentifyForTest(serial_, version);
    }
    fs::path Folder() const { return fixture::Long(cache_folder_ / serial_); }
    fs::path File(const std::string& name) const { return Folder() / name; }
    fs::path KeyFile(const Entry& entry) const { return File(fmt::format("g_{:#018x}.key", KeyHash(entry))); }
    fs::path MetaFile(u64 hash) const { return File(fmt::format("{:#018x}.meta", HashCombine(hash, u64{0}))); }
    fs::path SpirvFile(u64 hash) const { return File(fmt::format("{:#018x}_0.spv", hash)); }
    fs::path Profile() const { return File("profile.bin"); }
    u32 Count(std::string_view extension) const {
        u32 count = 0;
        std::error_code error;
        for (fs::directory_iterator it{Folder(), error}, end; !error && it != end; it.increment(error)) {
            count += it->path().extension() == extension;
        }
        return count;
    }

    void Knows(const Entry& entry) const { known_.insert_or_assign(entry.id, entry); }
    Entry Known(u32 id) const {
        const auto found = known_.find(id);
        return found == known_.end() ? Entry{.id = id} : found->second;
    }
    std::string Describe() const {
        const auto errors = Storage::DataBase::GetFileErrors();
        const u32 here = ErrorsSince(errors.count, evidence.errors_before);
        return fmt::format("store: {} {}, {} .key, {} .meta, {} .spv, {} .tmp; {} operations pending; {} file errors in this scenario, {} in earlier ones{}\n", serial_,
                           version_, Count(".key"), Count(".meta"), Count(".spv"), Count(".tmp"), Storage::DataBase::Instance().PendingRequests(), here,
                           errors.count - here, here ? ", the last: " + errors.last : "");
    }

private:
    fixture::TempFolder root_;
    fs::path cache_folder_;
    const Store* outer_;
    std::string serial_, version_;
    mutable std::map<u32, Entry> known_; // what Fill left here
};

// Windows refuses to describe a file while it is being removed: until that ends, it is not gone.
bool InPlace(const fs::path& file) {
    std::error_code error;
    return fs::status(file, error).type() != fs::file_type::not_found;
}

bool WaitFor(const std::function<bool()>& reached, std::string_view what = "a condition", std::chrono::nanoseconds patience = kPatience) {
    const auto deadline = std::chrono::steady_clock::now() + patience;
    while (!reached()) {
        if (std::chrono::steady_clock::now() > deadline) {
            evidence.last_wait = fmt::format("gave up after {:.3f} s waiting for {}; {} operations pending\n", std::chrono::duration<double>(patience).count(),
                                             what, Storage::DataBase::Instance().PendingRequests());
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

// The process would have ended with the renderer's exit code.
struct Stopped : std::runtime_error {
    Stopped() : std::runtime_error("the renderer stopped the game") {}
};

// Leaves something in the stack memory the next call will use: a copy that misses bytes then keeps it, on every platform.
u64 leftovers = 0x00007ffb'a5a5a5a5;
[[gnu::noinline]] void DirtyStack() {
    volatile u64 memory[4096];
    for (auto& word : memory) {
        word = leftovers;
    }
}

// The renderer's pipeline cache from start-up to exit.
class Session {
public:
    explicit Session(const Gpu& gpu = kRx580) : outer_(std::exchange(evidence.session, this)) {
        driver.Reset(gpu);
        DriverActivity::device_lost = DriverActivity::warming_up = false;
        DriverActivity::failures = DriverActivity::recoveries = DriverActivity::creating = 0;
        RecoveryLog::Instance().Redirect([](std::string_view line) { driver.Log(line); }, [] { throw Stopped{}; });
        instance_ = new Vulkan::Instance(0, false); // its destructor ends Dear ImGui, which never started here
        scheduler_ = std::make_unique<Vulkan::Scheduler>(*instance_, false);
        cache_ = std::make_unique<Vulkan::PipelineCache>(*instance_, *scheduler_, NoGpuQueue(), 16);
    }
    ~Session() {
        End();
        evidence.session = outer_;
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    void End() {
        if (!cache_) {
            return;
        }
        driver.Release();
        cache_->Sync();
        evidence.last_session = Describe();
        cache_.reset();
        scheduler_.reset();
    }

    void Start(u32 threads = 2) { REQUIRE(cache_->StartBackgroundWarmUp(threads)); }
    void ReadAll() {
        REQUIRE(WaitFor([&] { return !Counts().reading; }, "the warm-up to read the store"));
    }
    void Pump() {
        DirtyStack();
        Probe::Pump(*cache_);
    }
    void Finish() {
        REQUIRE(WaitFor([&] {
            Pump();
            return Counts().finished;
        }, "the end of the warm-up"));
    }
    // Reads the store, hands over the first batch and waits until `threads` of its pipelines are in the driver.
    void HoldFirstBatch(u32 threads) {
        driver.Hold([](const Compile& call) { return !call.on_test_thread; });
        Start(threads);
        ReadAll();
        Pump();
        REQUIRE(driver.WaitHeld(threads));
    }

    vk::Pipeline Draw(u32 id) {
        if (!module_) {
            module_ = vk::ShaderModule{reinterpret_cast<VkShaderModule>(driver.New(kShaderModule))};
        }
        const auto key = Key(id);
        const auto stored = Probe::KeyOf(*cache_, id);
        const u32 before = driver.Compiles();
        std::string reason = "it was published";
        if (!stored) {
            reason = "no pipeline of this id was published";
        } else if (!(*stored == key)) {
            reason = "the published key differs at " + Difference(*stored, key);
        }
        evidence.last_draw = fmt::format("last draw: pipeline {}, key {:#x}, {}; it did not return\n", id, KeyHash({.id = id}), reason);
        const auto* pipeline = Probe::Draw(*cache_, key, vertex_, fragment_, module_);
        evidence.last_draw = fmt::format("last draw: pipeline {}, key {:#x}, {}; driver compilations {} before, {} after; {}\n", id, KeyHash({.id = id}), reason,
                                         before, driver.Compiles(), pipeline ? "drawn" : "not drawn");
        return pipeline ? pipeline->Handle() : vk::Pipeline{};
    }
    // True: drawn with a live pipeline. False: the game was stopped. Anything else is a failed check.
    bool Draws(u32 id) {
        try {
            const auto pipeline = Draw(id);
            CHECK(driver.IsLive(Number(static_cast<VkPipeline>(pipeline))));
            return true;
        } catch (const Stopped&) {
            return false;
        }
    }
    bool Dispatches(u64 key) {
        const auto module = vk::ShaderModule{reinterpret_cast<VkShaderModule>(driver.New(kShaderModule))};
        const auto* pipeline = Probe::Dispatch(*cache_, {key}, compute_, module);
        return pipeline && driver.IsLive(Number(static_cast<VkPipeline>(pipeline->Handle())));
    }

    Vulkan::WarmUpCounts Counts() const { return Probe::Counts(*cache_); }
    Vulkan::PipelineCache& Cache() { return *cache_; }
    const Vulkan::Instance& Device() const { return *instance_; }

    std::string Describe() const {
        if (!cache_) {
            return evidence.last_session;
        }
        const auto counts = Counts();
        const Gpu& gpu = driver.gpu;
        auto text = fmt::format("session: {} ({:04x}:{:04x}, driver {:#x}), vertex inputs {}, pipeline binaries {}, {} builds\n", gpu.name, gpu.vendor, gpu.device, gpu.version,
                                gpu.dynamic_inputs ? "dynamic" : "static", gpu.binaries ? "on" : "off", Probe::Serial(*cache_) ? "serial" : "parallel");
        text += fmt::format("warm-up: {} of {} read, {} rejected, {} submitted, {} completed, {} refused, {} published{}{}\n", counts.read, counts.total, counts.rejected, counts.submitted,
                            counts.completed, counts.failed, counts.loaded, counts.reading ? ", still reading" : "", counts.finished ? ", finished" : "");
        text += fmt::format("pipelines: {} published, {} alive, {} created, {} destroyed; {} driver compilations, {} running, {} held\n", Probe::Published(*cache_), driver.Live(kPipeline),
                            driver.Created(kPipeline), driver.Destroyed(kPipeline), driver.Compiles(), driver.Read(&Driver::running), driver.Read(&Driver::held));
        const auto compiles = driver.Read(&Driver::compiles);
        std::set<u32> listed;
        for (auto call = compiles.rbegin(); call != compiles.rend() && listed.size() < 6; ++call) {
            if (!call->compute && listed.insert(call->id).second) {
                text += DescribePipeline(*call);
            }
        }
        return text;
    }

private:
    static std::string Difference(const Vulkan::GraphicsPipelineKey& received, const Vulkan::GraphicsPipelineKey& expected) {
        const auto* left = reinterpret_cast<const u8*>(&received);
        const auto* right = reinterpret_cast<const u8*>(&expected);
        std::string text;
        for (size_t at = 0; at < sizeof(received); ++at) {
            if (left[at] != right[at]) {
                text += fmt::format("{}byte {} ({:02x}, expected {:02x})", text.empty() ? "" : ", ", at, left[at], right[at]);
            }
        }
        return text.empty() ? "no byte" : text;
    }
    std::string DescribePipeline(const Compile& call) const {
        const Entry entry = evidence.store ? evidence.store->Known(call.id) : Entry{.id = call.id};
        const auto key = Key(entry);
        const auto published = Probe::KeyOf(*cache_, call.id);
        return fmt::format("  pipeline {}: {}, attempt {}{}; key {:#x}, {}; its file {}\n", call.id, call.on_test_thread ? "for a draw" : "for the warm-up", call.attempt,
                           call.with_cache ? " with the pipeline cache" : "", KeyHash(entry),
                           !published ? "not published" : *published == key ? "published" : "published under another key, " + Difference(*published, key),
                           !evidence.store ? "unknown" : fs::exists(evidence.store->KeyFile(entry)) ? "exists" : "does not exist");
    }
    static AmdGpu::Liverpool* NoGpuQueue() {
        alignas(AmdGpu::Liverpool) static std::byte storage[sizeof(AmdGpu::Liverpool)];
        return reinterpret_cast<AmdGpu::Liverpool*>(storage);
    }

    Vulkan::Instance* instance_ = nullptr;
    std::unique_ptr<Vulkan::Scheduler> scheduler_;
    std::unique_ptr<Vulkan::PipelineCache> cache_;
    Shader::Info vertex_ = MakeInfo(Shader::HwStage::Vertex, Shader::SwStage::Vertex, 0xA1);
    Shader::Info fragment_ = MakeInfo(Shader::HwStage::Fragment, Shader::SwStage::Fragment, 0xF1);
    Shader::Info compute_ = MakeInfo(Shader::HwStage::Compute, Shader::SwStage::Compute, 0xC1);
    vk::ShaderModule module_;
    const Session* outer_;
};

std::string DescribeEvidence() {
#ifdef _WIN32
    std::string text = "platform: Windows\n";
#else
    std::string text = "platform: Linux\n";
#endif
    text += evidence.store ? evidence.store->Describe() : evidence.last_store;
    text += evidence.session ? evidence.session->Describe() : evidence.last_session;
    text += evidence.last_draw + evidence.last_wait;
    const auto log = driver.LogText();
    size_t from = log.size();
    for (int line = 0; line < 5 && from; ++line) {
        from = log.rfind('\n', from - 1);
        from = from == std::string::npos ? 0 : from;
    }
    return text + (log.empty() ? "" : "diagnostics of the renderer, the last lines:\n" + log.substr(from));
}
template <void (*run)()> void Evident() {
    evidence = {};
    evidence.errors_before = Storage::DataBase::GetFileErrors().count;
    leftovers = 0x00007ffb'a5a5a5a5;
    const fixture::About about("the simulated driver", DescribeEvidence);
    run();
}

// Draws a pipeline that takes `compiled` driver compilations.
void CheckDraw(Session& session, u32 id, u32 compiled, int line) {
    const u32 before = driver.Compiles();
    fixture::Check(session.Draws(id), line, fmt::format("pipeline {} is drawn", id));
    CheckIs(driver.Compiles() - before, compiled, fmt::format("driver compilations for pipeline {}", id), line);
    fixture::Check(Probe::Holds(session.Cache(), Key(id)), line, fmt::format("pipeline {} is published under its own key", id));
}
#define CHECK_REUSED(session, id) CheckDraw(session, id, 0, __LINE__)
#define CHECK_COMPILED(session, id) CheckDraw(session, id, 1, __LINE__)

// An earlier session that left `entries` in the store, through the renderer's own writers.
void Fill(const Store& store, const Gpu& gpu, const std::vector<Entry>& entries, bool compute = false) {
    Session session(gpu);
    session.Start();
    std::vector<fs::path> files{store.Profile()};
    std::set<u64> shaders;
    const auto shader = [&](Shader::HwStage hw, Shader::SwStage sw, u64 hash, u32 attributes) {
        if (shaders.insert(hash).second) {
            StoreShader(hw, sw, hash, attributes);
            files.insert(files.end(), {store.MetaFile(hash), store.SpirvFile(hash)});
        }
    };
    for (const Entry& entry : entries) {
        shader(Shader::HwStage::Vertex, Shader::SwStage::Vertex, VertexHash(entry), entry.attributes);
        shader(Shader::HwStage::Fragment, Shader::SwStage::Fragment, FragmentHash(entry), 0);
        Vulkan::GraphicsPipeline::SerializationSupport data{};
        data.multisampling.rasterizationSamples = vk::SampleCountFlagBits::e1;
        for (u32 i = 0; entry.static_inputs && i < entry.attributes; ++i) {
            data.vertex_attributes.push_back({.location = i, .binding = i, .format = vk::Format::eR32G32B32A32Sfloat});
            data.vertex_bindings.push_back({.binding = i, .stride = 16});
        }
        Vulkan::RegisterPipelineData(Key(entry), KeyHash(entry), data);
        files.push_back(store.KeyFile(entry));
        store.Knows(entry);
    }
    if (compute) {
        shader(Shader::HwStage::Compute, Shader::SwStage::Compute, kComputeHash, 0);
        Vulkan::ComputePipeline::SerializationSupport data{};
        const Vulkan::ComputePipelineKey key{HashCombine(kComputeHash, u64{0})};
        Vulkan::RegisterPipelineData(key, data);
        files.push_back(store.File(fmt::format("c_{:#018x}.key", key.value)));
    }
    REQUIRE(WaitFor([&] { return std::ranges::all_of(files, [](const fs::path& file) { return InPlace(file); }); }, "the files of a new store"));
}

Answer Refuse(VkResult result) { return {result, Answer::Null}; }
std::function<Answer(const Compile&)> RefuseId(u32 id, VkResult result = VK_ERROR_UNKNOWN) {
    return [=](const Compile& call) { return call.id == id ? Refuse(result) : Answer{}; };
}
// Refused while another one runs, with and without the cache.
Answer RefuseInParallel(const Compile& call) { return call.others ? Refuse(VK_ERROR_UNKNOWN) : Answer{}; }

#define CHECK_CLEAN() fixture::Check(driver.Read(&Driver::misuse).empty(), __LINE__, "Vulkan objects used as the specification allows: " + Joined(driver.Read(&Driver::misuse)))
std::string Joined(const std::vector<std::string>& texts) {
    std::string joined;
    for (const auto& text : texts) {
        joined += (joined.empty() ? "" : "; ") + text;
    }
    return joined.empty() ? "nothing" : joined;
}
// After a session: everything it made is gone, once.
void CheckNothingLeft(int line) {
    for (const Kind kind : {kPipeline, kCache, kSetLayout, kPipelineLayout, kBinary}) {
        fixture::Check(driver.Live(kind) == 0 && driver.Created(kind) == driver.Destroyed(kind), line, std::string("every ") + kKindNames[kind] + " destroyed once");
    }
    CHECK_CLEAN();
    CHECK(DriverActivity::creating == 0);
}
#define CHECK_NOTHING_LEFT() CheckNothingLeft(__LINE__)

// -------------------------------------------------------------- the checkers ---
// Each names what is wrong with an implementation. The renderer's own must have no fault; a counterproof's has the one it is about.

using Faults = std::vector<std::string>;
void CheckFaultless(const Faults& faults, int line) { fixture::Check(faults.empty(), line, "no fault: " + Joined(faults)); }
void CheckNames(const Faults& faults, const std::string& fault, int line) {
    fixture::Check(std::ranges::count(faults, fault) > 0, line, "the defect is named (" + fault + "); found: " + Joined(faults));
}
#define CHECK_FAULTLESS(faults) CheckFaultless(faults, __LINE__)
#define CHECK_NAMES(faults, fault) CheckNames(faults, fault, __LINE__)

constexpr u32 kWorkers = 6;
struct Seeded {
    std::vector<vk::PipelineCache> in_use;
    std::shared_ptr<void> owner;
};
using SeedWay = std::function<Seeded(vk::Device, vk::PipelineCache main)>;

Seeded SeedLikeTheRenderer(vk::Device device, vk::PipelineCache main) {
    auto caches = std::make_shared<Vulkan::WorkerCaches>();
    caches->Create(device, kWorkers);
    caches->Seed(main);
    Seeded seeded{.in_use = {}, .owner = caches};
    for (u32 i = 0; i < caches->Count(); ++i) {
        seeded.in_use.push_back(caches->Get(i));
    }
    return seeded;
}
// Seeds one after the other; `failed` says what to do with a refused one.
SeedWay SeedWith(std::function<void(vk::Result)> failed) {
    return [=](vk::Device device, vk::PipelineCache main) {
        auto caches = std::make_shared<std::vector<vk::UniquePipelineCache>>();
        Seeded seeded{.in_use = {}, .owner = caches};
        for (u32 i = 0; i < kWorkers; ++i) {
            caches->push_back(device.createPipelineCacheUnique({}).value);
            if (const auto result = device.mergePipelineCaches(*caches->back(), main); result != vk::Result::eSuccess) {
                failed(result);
            }
            seeded.in_use.push_back(*caches->back());
        }
        return seeded;
    };
}

Faults SeedFaults(const SeedWay& seed, const std::set<u32>& refused, VkResult result = VK_ERROR_UNKNOWN) {
    const Store store;
    Session session;
    driver.merge = [&](const Merge& call) { return refused.contains(call.ordinal) ? result : VK_SUCCESS; };
    const auto main = Probe::Main(session.Cache());
    Faults faults;
    Seeded seeded;
    try {
        seeded = seed(session.Device().GetDevice(), main);
    } catch (const Stopped&) {
        faults.push_back("the game stops on a recoverable failure");
    }
    for (const auto cache : seeded.in_use) {
        if (driver.Read(&Driver::failed_destinations).contains(Number(static_cast<VkPipelineCache>(cache)))) {
            faults.push_back("a cache whose merge failed stays in use");
            break;
        }
    }
    if (!driver.IsLive(Number(static_cast<VkPipelineCache>(main))) || driver.Read(&Driver::failed_destinations).contains(Number(static_cast<VkPipelineCache>(main)))) {
        faults.push_back("the main cache is lost");
    }
    if (!refused.empty() && !driver.Logged(ResultText(vk::Result(result)))) {
        faults.push_back("the VkResult is not in the diagnostics");
    }
    for (const u32 worker : refused) {
        if (!driver.Logged(fmt::format("worker {} of {}", worker, kWorkers))) {
            faults.push_back("the worker is not in the diagnostics");
            break;
        }
    }
    seeded = {};
    const auto misuse = driver.Read(&Driver::misuse);
    faults.insert(faults.end(), misuse.begin(), misuse.end());
    return faults;
}

using DrawWay = std::function<vk::Pipeline(Session&, u32 id)>;
constexpr u32 kDrawn = 7, kMostAttempts = 4;
struct Endless {};

vk::Pipeline DrawLikeTheRenderer(Session& session, u32 id) { return session.Draw(id); }
std::pair<vk::Result, vk::Pipeline> CreateRaw(Session& session, u32 id, vk::PipelineCache cache) {
    const vk::PipelineTessellationStateCreateInfo tessellation{.patchControlPoints = id};
    const vk::GraphicsPipelineCreateInfo info{.pTessellationState = &tessellation};
    vk::Pipeline pipeline;
    const auto result = session.Device().GetDevice().createGraphicsPipelines(cache, 1, &info, nullptr, &pipeline);
    return {result, pipeline};
}

// `possible`: a pipeline can still be had after the driver's `result`; otherwise the game has to stop and say why.
Faults DrawFaults(const DrawWay& draw, const std::function<Answer(const Compile&)>& answers, bool possible, VkResult result = VK_ERROR_UNKNOWN) {
    const Store store;
    Session session;
    driver.compile = answers;
    Faults faults;
    vk::Pipeline pipeline;
    bool stopped = false;
    try {
        pipeline = draw(session, kDrawn);
    } catch (const Stopped&) {
        stopped = true;
    } catch (const Endless&) {
        faults.push_back("the creation is repeated without end");
    }
    const u64 handle = Number(static_cast<VkPipeline>(pipeline));
    if (!stopped && !handle) {
        faults.push_back("a null pipeline is published");
    }
    if (!stopped && handle && !driver.IsLive(handle)) {
        faults.push_back("a pipeline the driver refused is published");
    }
    if (possible && stopped) {
        faults.push_back("a recoverable failure stops the game");
    }
    if (!possible && !stopped) {
        faults.push_back("a mandatory pipeline fails without stopping");
    }
    if (!driver.Logged(ResultText(vk::Result(result)))) {
        faults.push_back("the VkResult is not in the diagnostics");
    }
    if (!possible && driver.Logged("created")) {
        faults.push_back("a recovery that did not happen is reported");
    }
    if (result == VK_ERROR_DEVICE_LOST && driver.Attempts(kDrawn) > 1) {
        faults.push_back("a lost device is tried again");
    }
    if (driver.Attempts(kDrawn) > kMostAttempts) {
        faults.push_back("too many attempts");
    }
    if (Probe::Nulls(session.Cache())) {
        faults.push_back("a null pipeline is published");
    }
    return faults;
}

// A store with three good entries, one the driver refuses, one of a GPU with other vertex inputs and a cut one.
Faults StoreFaults(const std::function<void(Session&)>& warm_up) {
    const Store store;
    constexpr Entry foreign{.id = 5, .attributes = 2};
    auto entries = Ids(1, 4);
    entries.push_back(foreign);
    entries.push_back({.id = 6});
    Fill(store, kRadeon5900HS, entries);
    fs::resize_file(store.KeyFile({.id = 6}), 40);
    {
        Session session(kRx580);
        driver.compile = RefuseId(2);
        warm_up(session);
    }
    Faults faults;
    if (driver.Attempts(foreign.id)) {
        faults.push_back("an entry that does not fit this GPU is compiled");
    }
    for (const u32 id : {1, 3, 4}) {
        if (!fs::exists(store.KeyFile({.id = id}))) {
            faults.push_back("a valid entry is discarded");
            break;
        }
    }
    if (!fs::exists(store.KeyFile(foreign))) {
        faults.push_back("an entry of another GPU is discarded");
    }
    if (fs::exists(store.KeyFile({.id = 2}))) {
        faults.push_back("a refused entry stays");
    }
    return faults;
}
void WarmUpLikeTheRenderer(Session& session) {
    session.Start();
    session.Finish();
}

// ------------------------------------------------------------------- caches ---

void EmptyStore() {
    const Store store;
    {
        Session session;
        session.Start();
        CHECK(session.Counts().total == 0 && session.Counts().submitted == 0);
        CHECK(session.Draws(1) && session.Draws(2));
        CHECK(Probe::Published(session.Cache()) == 2);
    }
    CHECK(fs::exists(store.Profile()) && store.Count(".key") == 2);
    CHECK_NOTHING_LEFT();
}
void ValidStore() {
    const Store store;
    Fill(store, kRx580, Ids(1, 4), true);
    Session session;
    session.Start();
    session.Finish();
    CHECK_IS(session.Counts().loaded, 5);
    CHECK_IS(session.Counts().rejected, 0);
    CHECK_IS(session.Counts().failed, 0);
    CHECK_REUSED(session, 1);
    CHECK_REUSED(session, 4);
}
void PopulatedStore() {
    const Store store;
    Fill(store, kRx580, Ids(1, 120));
    Session session;
    session.Start(4);
    session.Finish();
    CHECK(session.Counts().read == 120 && session.Counts().loaded == 120);
    CHECK(Probe::Published(session.Cache()) == 120 && Probe::Nulls(session.Cache()) == 0);
}
void SeedSuccess() { CHECK_FAULTLESS(SeedFaults(SeedLikeTheRenderer, {})); }
void FirstWorkerFails() { CHECK_FAULTLESS(SeedFaults(SeedLikeTheRenderer, {1})); }
void LastWorkerFails() { CHECK_FAULTLESS(SeedFaults(SeedLikeTheRenderer, {kWorkers})); }
void MiddleWorkerFails() { CHECK_FAULTLESS(SeedFaults(SeedLikeTheRenderer, {3})); }
void EveryWorkerFails() { CHECK_FAULTLESS(SeedFaults(SeedLikeTheRenderer, {1, 2, 3, 4, 5, 6}, VK_ERROR_OUT_OF_HOST_MEMORY)); }

void MainCacheKept() {
    const Store store;
    Session session;
    driver.merge = [](const Merge&) { return VK_ERROR_UNKNOWN; };
    const auto main = Probe::Main(session.Cache());
    Vulkan::WorkerCaches caches;
    caches.Create(session.Device().GetDevice(), kWorkers);
    CHECK(caches.Seed(main));
    for (const Merge& merge : driver.Read(&Driver::merges)) {
        CHECK(merge.destination != Number(static_cast<VkPipelineCache>(main)));
    }
    CHECK(driver.IsLive(Number(static_cast<VkPipelineCache>(main))));
    CHECK(session.Draws(1));
    CHECK(driver.Read(&Driver::compiles).back().with_cache);
}
void WorkerWithoutCache() {
    const Store store;
    Session session;
    Vulkan::WorkerCaches caches;
    caches.Create(session.Device().GetDevice(), 2);
    driver.merge = [](const Merge& call) { return call.ordinal == 1 ? VK_ERROR_UNKNOWN : VK_SUCCESS; };
    driver.object = [](Kind kind) { return kind == kCache ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS; };
    CHECK(caches.Seed(Probe::Main(session.Cache())));
    CHECK(!caches.Get(0) && caches.Get(1));
    CHECK(driver.Logged("the worker compiles without a cache"));
    CHECK(CreateRaw(session, 1, caches.Get(0)).first == vk::Result::eSuccess);
    CHECK(caches.MergeInto(Probe::Main(session.Cache())));
    CHECK(driver.Read(&Driver::merges).back().sources.size() == 1);
    CHECK_CLEAN();
}
// The first report: draws and the exit reach the seed and the final merge while the warm-up fills the main cache.
void NoMergeWithoutAsync() {
    const Store store;
    Fill(store, kRadeon5900HS, Ids(1, 40));
    {
        Session session(kRadeon5900HS);
        driver.merge = [](const Merge&) { return VK_ERROR_UNKNOWN; };
        session.HoldFirstBatch(2);
        bool stopped = false;
        try {
            Probe::Seed(session.Cache());
        } catch (const Stopped&) {
            stopped = true;
        }
        CHECK(!stopped);
        CHECK(session.Draws(100));
        CHECK(driver.Created(kCache) == 1);
        driver.Release();
        session.Finish();
        CHECK(session.Counts().loaded == 40);
    }
    CHECK(driver.Read(&Driver::merges).empty());
    CHECK_NOTHING_LEFT();
}
// The compiler threads as they would run with asynchronous compilation: seeded before, merged after.
void WithAsync() {
    const Store store;
    Session session(kGeForce);
    const auto main = Probe::Main(session.Cache());
    Vulkan::WorkerCaches caches;
    caches.Create(session.Device().GetDevice(), kWorkers);
    REQUIRE(caches.Seed(main));
    std::atomic<u32> made{0};
    Vulkan::AsyncCompiler compiler(kWorkers);
    for (u32 id = 1; id <= 48; ++id) {
        REQUIRE(compiler.Submit([&, id] { made += CreateRaw(session, id, caches.Get(Vulkan::AsyncCompiler::WorkerIndex())).first == vk::Result::eSuccess; }));
    }
    compiler.Stop();
    CHECK(made == 48);
    CHECK(caches.MergeInto(main));
    const auto merges = driver.Read(&Driver::merges);
    CHECK(merges.size() == kWorkers + 1 && merges.back().sources.size() == kWorkers);
    CHECK_CLEAN();
}
void SeedOnlyOnce() {
    const Store store;
    Session session;
    Vulkan::WorkerCaches caches;
    caches.Create(session.Device().GetDevice(), kWorkers);
    for (int call = 0; call < 10; ++call) {
        CHECK(caches.Seed(Probe::Main(session.Cache())));
        Probe::Seed(session.Cache());
    }
    CHECK(driver.Read(&Driver::merges).size() == kWorkers);
}
void NoRepeatedSeed() {
    const Store store;
    Session session;
    driver.merge = [](const Merge&) { return VK_ERROR_UNKNOWN; };
    Vulkan::WorkerCaches caches;
    caches.Create(session.Device().GetDevice(), kWorkers);
    for (int call = 0; call < 100; ++call) {
        caches.Seed(Probe::Main(session.Cache()));
    }
    CHECK(driver.Read(&Driver::merges).size() == kWorkers);
    CHECK(DriverActivity::failures == kWorkers);
}
void FinalMergeAfterJobs() {
    const Store store;
    Session session;
    const auto main = Probe::Main(session.Cache());
    Vulkan::WorkerCaches caches;
    caches.Create(session.Device().GetDevice(), 2);
    driver.Hold([](const Compile& call) { return !call.on_test_thread; });
    Vulkan::AsyncCompiler compiler(2);
    for (u32 id = 1; id <= 8; ++id) {
        REQUIRE(compiler.Submit([&, id] { CreateRaw(session, id, caches.Get(Vulkan::AsyncCompiler::WorkerIndex())); }));
    }
    REQUIRE(driver.WaitHeld(2));
    CHECK(driver.Read(&Driver::merges).empty());
    driver.Release();
    compiler.Stop(); // the order PipelineCache::FinishCompilations keeps
    CHECK(caches.MergeInto(main));
    CHECK(driver.Created(kPipeline) == 8);
    CHECK(!driver.Read(&Driver::merges).back().source_in_use);
    driver.merge = [](const Merge&) { return VK_ERROR_UNKNOWN; };
    CHECK(caches.MergeInto(main));
    CHECK(driver.Logged("final, 2 worker caches into the main one"));
    CHECK_CLEAN();
}
void ExitDuringWarmUp() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    Session session;
    session.HoldFirstBatch(2);
    std::jthread exit([&] { session.End(); });
    driver.Release();
    exit.join();
    CHECK(driver.Compiles() <= 32);
    CHECK(!DriverActivity::warming_up);
    CHECK_NOTHING_LEFT();
}
void ExitAfterPartialFailure() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    {
        Session session;
        driver.compile = [](const Compile& call) { return call.id % 2 ? Answer{} : Refuse(VK_ERROR_UNKNOWN); };
        session.Start();
        session.ReadAll();
        session.Pump();
        REQUIRE(WaitFor([&] { return session.Counts().failed > 0; }));
    }
    CHECK_NOTHING_LEFT();
}
void StartAgainAfterFailure() {
    const Store store;
    Fill(store, kRx580, Ids(1, 8));
    {
        Session session;
        driver.compile = RefuseId(3);
        session.Start();
        session.Finish();
        CHECK_IS(session.Counts().loaded, 7);
        CHECK_IS(session.Counts().failed, 1);
    }
    CHECK(!fs::exists(store.KeyFile({.id = 3})));
    Session session;
    session.Start();
    session.Finish();
    CHECK_IS(session.Counts().read, 7);
    CHECK_IS(session.Counts().loaded, 7);
    CHECK_IS(session.Counts().failed, 0);
    CHECK_COMPILED(session, 3);
}
void DestructionOrder() {
    const Store store;
    Fill(store, kGeForce, Ids(1, 10), true);
    {
        Session session(kGeForce);
        session.Start();
        session.Finish();
        CHECK(session.Draws(50));
        CHECK(session.Dispatches(0x77));
    }
    CHECK(driver.Destroyed(kPipeline) == driver.Created(kPipeline) && driver.Created(kPipeline) >= 13);
    CHECK_NOTHING_LEFT();
}
void NoInvalidCachePublished() {
    const Store store;
    Session session;
    u32 made = 0;
    driver.object = [&](Kind kind) { return kind == kCache && ++made == 3 ? VK_ERROR_OUT_OF_DEVICE_MEMORY : VK_SUCCESS; };
    driver.merge = [](const Merge& call) { return call.ordinal == 2 ? VK_ERROR_UNKNOWN : VK_SUCCESS; };
    Vulkan::WorkerCaches caches;
    caches.Create(session.Device().GetDevice(), kWorkers);
    CHECK(caches.Seed(Probe::Main(session.Cache())));
    CHECK(caches.Count() == kWorkers && !caches.Get(2) && !caches.Get(kWorkers));
    for (u32 worker = 0; worker < kWorkers; ++worker) {
        const u64 cache = Number(static_cast<VkPipelineCache>(caches.Get(worker)));
        CHECK(!cache || (driver.IsLive(cache) && !driver.Read(&Driver::failed_destinations).contains(cache)));
    }
    CHECK_CLEAN();
}

// -------------------------------------------------------------- concurrency ---

void WarmUpWith(u32 threads) {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    {
        Session session;
        session.HoldFirstBatch(threads);
        CHECK(driver.Read(&Driver::running) == threads);
        CHECK(DriverActivity::warming_up);
        driver.Release();
        session.Finish();
        CHECK(session.Counts().loaded == 40);
        CHECK(driver.Read(&Driver::most_running) == threads);
    }
    CHECK_NOTHING_LEFT();
}
void OneThread() { WarmUpWith(1); }
void TwoThreads() { WarmUpWith(2); }
void SixThreads() { WarmUpWith(6); }
void FirstBatchOf32() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    Session session;
    session.HoldFirstBatch(2);
    CHECK(session.Counts().read == 40 && session.Counts().submitted == 32 && session.Counts().completed == 0);
    driver.Release();
    session.Finish();
    CHECK(session.Counts().submitted == 40);
}
// The state the logs of the two reports show: everything read, 32 handed over, none done, six threads in the driver.
void ReportedState(const Gpu& gpu, u32 entries, const std::function<Answer(const Compile&)>& answers) {
    const Store store;
    Fill(store, gpu, Ids(1, entries));
    {
        Session session(gpu);
        driver.merge = [](const Merge&) { return VK_ERROR_UNKNOWN; };
        driver.compile = answers;
        session.HoldFirstBatch(6);
        const auto counts = session.Counts();
        CHECK(counts.total == entries && counts.read == entries && counts.submitted == 32 && counts.completed == 0);
        bool stopped = false;
        try {
            Probe::Seed(session.Cache());
            driver.Release();
            session.Finish();
        } catch (const Stopped&) {
            stopped = true;
        }
        CHECK(!stopped);
        CHECK(session.Counts().loaded == entries);
        CHECK(session.Draws(1) && session.Draws(entries + 1));
    }
    CHECK(driver.Read(&Driver::merges).empty());
    CHECK_NOTHING_LEFT();
}
void Reported216() { ReportedState(kRadeon5900HS, 216, {}); }
void Reported234() {
    ReportedState(kRx580, 234, [](const Compile& call) { return call.others && call.with_cache && call.attempt == 1 && !call.on_test_thread ? Refuse(VK_ERROR_UNKNOWN) : Answer{}; });
    CHECK(DriverActivity::recoveries > 0);
}
void SimultaneousCreations() {
    const Store store;
    Fill(store, kRx580, Ids(1, 6));
    Session session;
    session.HoldFirstBatch(6);
    for (const Compile& call : driver.Read(&Driver::compiles)) {
        CHECK(call.with_cache); // all through the one internally synchronized cache
    }
    driver.Release();
    session.Finish();
    CHECK(session.Counts().loaded == 6);
    CHECK_CLEAN();
}
void MergeDuringJobs() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    Session session;
    session.HoldFirstBatch(6);
    driver.merge = [](const Merge&) { return VK_ERROR_UNKNOWN; };
    Vulkan::WorkerCaches caches;
    caches.Create(session.Device().GetDevice(), 2);
    CHECK(caches.Seed(Probe::Main(session.Cache())));
    CHECK(driver.Read(&Driver::merges).size() == 2 && driver.Read(&Driver::merges).front().source_in_use);
    CHECK(driver.Logged("warm-up active, 6 driver compilations running"));
    CHECK(driver.Logged("the worker starts with an empty cache"));
    driver.Release();
    session.Finish();
    CHECK(session.Counts().loaded == 40);
    CHECK_CLEAN();
}
void DrawDuringWarmUp() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    Session session;
    session.HoldFirstBatch(2);
    const u32 warming = driver.Read(&Driver::compiles).front().id;
    CHECK(session.Draws(500));
    CHECK(session.Draws(warming)); // the game does not wait for the warm-up's
    CHECK(driver.Read(&Driver::held) == 2);
    driver.Release();
    session.Finish();
    CHECK_IS(Probe::Published(session.Cache()), 41);
    CHECK_IS(driver.Created(kPipeline), 42);
    CHECK_IS(driver.Live(kPipeline), 41); // the second one of the same key is gone
    CHECK_CLEAN();
}
void ExitWithUntakenResults() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    {
        Session session;
        session.Start();
        session.ReadAll();
        session.Pump();
        REQUIRE(driver.WaitCreated(32));
        CHECK(Probe::Published(session.Cache()) == 0);
    }
    CHECK_NOTHING_LEFT();
}
void WorkerFailure() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    Session session;
    driver.compile = RefuseId(5);
    session.Start(4);
    session.Finish();
    CHECK(session.Counts().loaded == 39 && session.Counts().failed == 1);
    CHECK(Probe::Nulls(session.Cache()) == 0);
}
void SimultaneousStart() {
    BuildGate gate;
    std::barrier both{2};
    std::array<bool, 2> overlapped{};
    const auto build = [&](size_t index) {
        both.arrive_and_wait();
        const BuildGate::Slot slot{gate, BuildGate::Kind::Warmup};
        both.arrive_and_wait();
        overlapped[index] = slot.Overlapped();
        both.arrive_and_wait();
    };
    {
        std::jthread first(build, 0), second(build, 1);
    }
    CHECK(overlapped[0] && overlapped[1]);
    CHECK(gate.EnableSerial() && !gate.EnableSerial());
    std::atomic<u32> inside{0}, most{0};
    {
        std::vector<std::jthread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&, i] {
                for (int turn = 0; turn < 50; ++turn) {
                    const BuildGate::Slot slot{gate, i ? BuildGate::Kind::Warmup : BuildGate::Kind::Game};
                    const u32 now = ++inside;
                    most = std::max(most.load(), now);
                    --inside;
                }
            });
        }
    }
    CHECK(most == 1 && gate.Running() == 0);
}
void ReadsDuringWrites() {
    const Store store;
    Session session;
    session.Start();
    auto& db = Storage::DataBase::Instance();
    REQUIRE(db.IsOpened());
    constexpr size_t kBytes = 20000;
    std::atomic<bool> writing{true};
    u32 torn = 0, whole = 0;
    std::jthread writer([&] {
        for (int version = 0; version < 200; ++version) {
            db.Save(Storage::BlobType::ShaderMeta, "shared", std::vector<u8>(kBytes, u8(version)));
        }
        writing = false;
    });
    std::vector<u8> bytes;
    while (writing || !whole) {
        const auto state = db.Load(Storage::BlobType::ShaderMeta, "shared", bytes);
        if (state == Storage::LoadState::Loaded) {
            ++whole;
            torn += bytes.size() != kBytes || std::ranges::count(bytes, bytes.front()) != std::ptrdiff_t(kBytes);
        }
        torn += state == Storage::LoadState::Corrupt;
    }
    CHECK(whole > 0 && torn == 0);
}
void ReverseCompletion() {
    const Store store;
    Fill(store, kRx580, Ids(1, 6));
    Session session;
    session.HoldFirstBatch(6);
    const auto calls = driver.Read(&Driver::compiles);
    REQUIRE(calls.size() == 6);
    u32 done = 0;
    for (auto call = calls.rbegin(); call != calls.rend(); ++call) {
        driver.Allow(call->id);
        REQUIRE(driver.WaitCreated(++done));
    }
    session.Finish();
    CHECK(session.Counts().loaded == 6);
    CHECK(Probe::Nulls(session.Cache()) == 0);
    CHECK_CLEAN();
}
// A draw refused beside the warm-up waits for it to leave the driver, then goes alone.
void NoDeadlock() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    Session session;
    session.HoldFirstBatch(4);
    driver.compile = [](const Compile& call) { return call.on_test_thread ? RefuseInParallel(call) : Answer{}; };
    std::jthread release([] {
        driver.WaitRefused(2);
        driver.Release();
    });
    CHECK(session.Draws(500));
    release.join();
    session.Finish();
    CHECK(session.Counts().loaded == 40);
    CHECK(Probe::Serial(session.Cache()));
    CHECK(driver.Logged("the pipeline was created alone"));
}
void NoUseAfterFree() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40), true);
    for (int round = 0; round < 3; ++round) {
        Session session;
        driver.compile = [](const Compile& call) { return call.attempt == 1 && call.id % 3 == 0 ? Refuse(VK_ERROR_UNKNOWN) : Answer{}; };
        session.HoldFirstBatch(4);
        CHECK(session.Draws(600 + round));
        std::jthread exit([&] { session.End(); });
        driver.Release();
        exit.join();
        CHECK_CLEAN();
    }
}
void NoDoubleDestruction() {
    const Store store;
    Fill(store, kRx580, Ids(1, 12));
    {
        Session session;
        driver.compile = RefuseId(4);
        session.HoldFirstBatch(2);
        for (u32 id = 1; id <= 3; ++id) {
            CHECK(session.Draws(id)); // some of them twice, by the warm-up too
        }
        driver.Release();
        session.Finish();
    }
    CHECK_NOTHING_LEFT();
}
void ConsistentAfterFailure() {
    const Store store;
    Fill(store, kRx580, Ids(1, 12));
    Session session;
    driver.compile = RefuseId(4);
    session.Start(4);
    session.Finish();
    CHECK(Probe::Running(session.Cache()) == 0 && DriverActivity::creating == 0);
    CHECK(!Probe::Holds(session.Cache(), Key(4)) && Probe::Nulls(session.Cache()) == 0);
    driver.compile = {};
    CHECK(session.Draws(4) && session.Draws(700));
}

// ------------------------------------------------------- graphics pipelines ---

void NormalPipeline() {
    const Store store;
    {
        Session session;
        session.Start();
        CHECK(session.Draws(1) && session.Dispatches(0x55));
        CHECK(Probe::Holds(session.Cache(), Key(1)));
        CHECK(driver.Attempts(1) == 1 && DriverActivity::failures == 0);
    }
    CHECK(fs::exists(store.KeyFile({.id = 1})));
}
Answer RefuseFirst(const Compile& call) { return call.attempt == 1 ? Refuse(VK_ERROR_UNKNOWN) : Answer{}; }
Answer RefuseWithCache(const Compile& call) { return call.with_cache ? Refuse(VK_ERROR_UNKNOWN) : Answer{}; }
Answer RefuseAlways(const Compile&) { return Refuse(VK_ERROR_UNKNOWN); }

void ErrorUnknown() {
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, RefuseFirst, true));
    CHECK(driver.Logged("ErrorUnknown (-13)"));
}
// One entry of a warmed-up store fails with `answers`; returns the store's state afterwards.
struct Warmed {
    u32 loaded, failed, attempts;
    bool stored, stopped;
};
Warmed WarmUpFailure(const std::function<Answer(const Compile&)>& answers, const std::function<void(Session&)>& then = {}) {
    const Store store;
    Fill(store, kRx580, Ids(1, 4));
    Warmed warmed{};
    {
        Session session;
        driver.compile = [=](const Compile& call) { return call.id == 2 ? answers(call) : Answer{}; };
        try {
            session.Start(1);
            session.Finish();
        } catch (const Stopped&) {
            warmed.stopped = true;
        }
        warmed.loaded = session.Counts().loaded;
        warmed.failed = session.Counts().failed;
        warmed.attempts = driver.Attempts(2);
        if (then) {
            REQUIRE(WaitFor([&] { return !InPlace(store.KeyFile({.id = 2})); }, "the removal of the refused entry"));
            then(session);
        }
    }
    warmed.stored = fs::exists(store.KeyFile({.id = 2}));
    return warmed;
}
void WarmUpFailureIsNotFatal() {
    const auto warmed = WarmUpFailure(RefuseAlways);
    CHECK(!warmed.stopped);
    CHECK_IS(warmed.loaded, 3);
    CHECK_IS(warmed.failed, 1);
    CHECK(driver.Logged("the game compiles it when it draws with it"));
}
void FirstDrawFailure() {
    const Store store;
    Session session;
    driver.compile = RefuseFirst;
    CHECK(session.Draws(1));
    CHECK(driver.Logged("(on demand)"));
}
void FailureWithCache() {
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, RefuseWithCache, true));
    const auto calls = driver.Read(&Driver::compiles);
    CHECK(calls.size() == 2 && calls[0].with_cache && !calls[1].with_cache);
}
void RecoveryWithoutCache() {
    const Store store;
    Session session;
    driver.compile = RefuseWithCache;
    CHECK(session.Draws(1) && session.Draws(2));
    CHECK(driver.Attempts(1) == 2 && driver.Attempts(2) == 2);
    CHECK(!Probe::Serial(session.Cache()));
    CHECK(driver.Logged("trying without the pipeline cache"));
}
void RecoverySucceeds() {
    const Store store;
    {
        Session session;
        session.Start();
        driver.compile = RefuseWithCache;
        CHECK(session.Draws(1));
        CHECK(DriverActivity::failures == 1 && DriverActivity::recoveries == 1);
        CHECK(Probe::Holds(session.Cache(), Key(1)));
    }
    CHECK(fs::exists(store.KeyFile({.id = 1})));
}
void RecoveryAlsoFails() {
    const auto warmed = WarmUpFailure(RefuseAlways);
    CHECK_IS(warmed.attempts, 2);
    CHECK_IS(DriverActivity::recoveries, 0);
    CHECK(!warmed.stored);
}
void MandatoryPipelineImpossible() {
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, RefuseAlways, false));
    CHECK(driver.Attempts(kDrawn) == kMostAttempts);
    CHECK(driver.Logged("Pipeline recovery failed: creation of graphics pipeline"));
}
void WarmUpEntryRejected() {
    const auto warmed = WarmUpFailure(RefuseAlways);
    CHECK(!warmed.stored);
    CHECK_IS(warmed.loaded, 3);
    CHECK(driver.Logged("stored entry dropped"));
}
void CompiledOnDemandLater() {
    const auto warmed = WarmUpFailure([](const Compile& call) { return call.on_test_thread ? Answer{} : Refuse(VK_ERROR_UNKNOWN); }, [](Session& session) {
        CHECK(!Probe::Holds(session.Cache(), Key(2)));
        CHECK(session.Draws(2));
        CHECK(Probe::Holds(session.Cache(), Key(2)));
    });
    CHECK(warmed.stored); // the game's own replaces the dropped entry
}
void SuccessWithNullHandle() {
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, [](const Compile& call) { return Answer{VK_SUCCESS, call.attempt == 1 ? Answer::Null : Answer::Valid}; }, true));
    CHECK(driver.Logged("[null handle]"));
}
void InvalidPipelineNotPublished() {
    const Store store;
    Session session;
    driver.compile = RefuseAlways;
    CHECK(!session.Draws(1));
    CHECK(!Probe::Holds(session.Cache(), Key(1)) && Probe::Published(session.Cache()) == 0);
    driver.compile = {};
    CHECK(session.Draws(1));
}
void DuplicateEntry() {
    const Store store;
    Fill(store, kRx580, Ids(1, 2));
    fs::copy_file(store.KeyFile({.id = 1}), store.File("g_copy.key"));
    {
        Session session;
        session.Start();
        session.Finish();
        CHECK_IS(session.Counts().read, 3);
        CHECK_IS(session.Counts().loaded, 2);
        CHECK_IS(Probe::Published(session.Cache()), 2);
        CHECK_IS(driver.Live(kPipeline), 2);
    }
    CHECK_NOTHING_LEFT();
}
void LayoutFailure() {
    for (const auto& [kind, part] : {std::pair{kPipelineLayout, "pipeline layout of graphics pipeline"}, std::pair{kSetLayout, "descriptor set layout of graphics pipeline"}}) {
        const Store store;
        Fill(store, kRx580, Ids(1, 3));
        Session session;
        driver.object = [kind](Kind asked) { return asked == kind ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS; };
        session.Start();
        session.Finish();
        CHECK(session.Counts().failed == 3 && driver.Compiles() == 0);
        CHECK(!session.Draws(9));
        CHECK(driver.Logged(part) && driver.Logged("ErrorOutOfHostMemory (-1)"));
        driver.object = {};
        CHECK(session.Draws(9));
    }
}
void InvalidShader() {
    const Store store;
    Fill(store, kRx580, Ids(1, 3));
    fs::resize_file(store.SpirvFile(VertexHash({.id = 1})), 5 * sizeof(u32)); // the header only
    {
        Session session;
        session.Start();
        session.Finish();
        CHECK(session.Counts().loaded == 2 && session.Counts().rejected == 1 && driver.Attempts(1) == 0);
    }
    Session session;
    driver.object = [](Kind kind) { return kind == kShaderModule ? VK_ERROR_INVALID_SHADER_NV : VK_SUCCESS; };
    session.Start();
    session.Finish();
    CHECK(session.Counts().rejected == 3 && driver.Compiles() == 0);
    CHECK(driver.Logged("stored shader module refused: ErrorInvalidShaderNV"));
    CHECK(session.Draws(1));
}
void IncompatibleState() { CHECK_FAULTLESS(StoreFaults(WarmUpLikeTheRenderer)); }
void DeviceLost() {
    const auto lost = [](const Compile&) { return Refuse(VK_ERROR_DEVICE_LOST); };
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, lost, false, VK_ERROR_DEVICE_LOST));
    CHECK(driver.Attempts(kDrawn) == 1);
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    {
        Session session;
        driver.compile = lost;
        session.Start(1);
        session.Finish();
        CHECK(driver.Compiles() == 1 && session.Counts().loaded == 0);
    }
    CHECK(store.Count(".key") == 40); // a lost device says nothing about the entries
}
void OutOfMemory(VkResult result) {
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, [=](const Compile& call) { return call.attempt == 1 ? Refuse(result) : Answer{}; }, true, result));
    CHECK(driver.Attempts(kDrawn) == 2);
    CHECK(!driver.Logged("trying without the pipeline cache"));
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, [=](const Compile&) { return Refuse(result); }, false, result));
    const auto warmed = WarmUpFailure([=](const Compile&) { return Refuse(result); });
    CHECK(warmed.stored && warmed.failed == 1 && warmed.attempts == 1);
}
void OutOfDeviceMemory() { OutOfMemory(VK_ERROR_OUT_OF_DEVICE_MEMORY); }
void OutOfHostMemory() { OutOfMemory(VK_ERROR_OUT_OF_HOST_MEMORY); }
void NoEndlessRetry() {
    const Store store;
    Fill(store, kRx580, Ids(1, 20));
    Session session;
    driver.compile = RefuseAlways;
    session.Start(4);
    session.Finish();
    CHECK(session.Counts().failed == 20);
    for (u32 id = 1; id <= 20; ++id) {
        CHECK(driver.Attempts(id) >= 2 && driver.Attempts(id) <= kMostAttempts);
    }
}
void NoDrawDropped() {
    for (const VkResult result : {VK_ERROR_UNKNOWN, VK_ERROR_INITIALIZATION_FAILED, VK_ERROR_INVALID_SHADER_NV, VK_ERROR_FRAGMENTATION,
                                  VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_PIPELINE_COMPILE_REQUIRED, VK_ERROR_DEVICE_LOST}) {
        const fixture::About about(ResultText(vk::Result(result)));
        const bool lost = result == VK_ERROR_DEVICE_LOST;
        CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, [=](const Compile& call) { return call.attempt == 1 ? Refuse(result) : Answer{}; }, !lost, result));
        CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, [=](const Compile&) { return Refuse(result); }, false, result));
    }
}

// ------------------------------------------------------------ compatibility ---

// Two sessions on one simulated GPU: what the first left is loaded, new pipelines compile, nothing is merged.
void Everyday(const Store& store, const Gpu& gpu, u32 unseen = 900) {
    const fixture::About about(gpu.name);
    Fill(store, gpu, Ids(1, 12), true);
    {
        Session session(gpu);
        CHECK(session.Device().GetDriverID() == vk::DriverId(gpu.driver));
        CHECK(session.Device().IsVertexInputDynamicState() == gpu.dynamic_inputs);
        CHECK((session.Device().GetPipelineBinaryGlobalKey().keySize != 0) == gpu.binaries);
        session.Start();
        session.Finish();
        CHECK(session.Counts().total >= 13);
        CHECK_IS(session.Counts().loaded, session.Counts().total);
        CHECK_REUSED(session, 1);
        CHECK_COMPILED(session, unseen);
    }
    CHECK(driver.Read(&Driver::merges).empty() && DriverActivity::failures == 0);
    CHECK_NOTHING_LEFT();
}
void OnGpu(const Gpu& gpu) {
    const Store store;
    Everyday(store, gpu);
}
void AmdIntegrated() { OnGpu(kRadeon5900HS); }
void AmdRx580() { OnGpu(kRx580); }
void Nvidia() { OnGpu(kGeForce); }
void Intel() { OnGpu(kIntel); }
void Mesa() { OnGpu(kMesa); }
void SteamDeck() { OnGpu(kSteamDeck); }
void WithoutMaintenance5() {
    const Store store;
    Session session(kRx580);
    CHECK(session.Device().GetPipelineBinaryGlobalKey().keySize == 0);
    CHECK(session.Draws(1));
    const auto calls = driver.Read(&Driver::compiles);
    CHECK(calls.size() == 1 && calls[0].with_cache && !calls[0].restored);
    CHECK(!fs::exists(store.File("pipeline-binaries")));
}
void StaticVertexInputs() {
    const Store store;
    constexpr Entry entry{.id = 1, .attributes = 3, .static_inputs = true};
    Fill(store, kRx580, {entry, {.id = 2}});
    {
        Session session(kRx580);
        session.Start();
        session.Finish();
        CHECK(session.Counts().loaded == 2);
    }
    std::optional<Shader::Gcn::FetchShaderData> fetch{std::in_place};
    fetch->attributes.resize(3);
    Vulkan::GraphicsPipeline::SerializationSupport data{};
    for (u32 i = 0; i < 3; ++i) {
        fetch->attributes[i].semantic = u8(i);
        data.vertex_attributes.push_back({.location = i, .binding = i, .format = vk::Format::eR32G32B32A32Sfloat});
        data.vertex_bindings.push_back({.binding = i, .stride = 16});
    }
    CHECK(Vulkan::StoredInputsFit(fetch, false, Key(entry), data));
    CHECK(!Vulkan::StoredInputsFit(fetch, true, Key(entry), data));
    data.vertex_attributes[1].format = vk::Format::eR8G8B8A8Unorm;
    CHECK(!Vulkan::StoredInputsFit(fetch, false, Key(entry), data));
    data.vertex_attributes.pop_back();
    CHECK(!Vulkan::StoredInputsFit(fetch, false, Key(entry), data));
}
void BinariesUnavailable() {
    const Store store;
    Session session(kIntel);
    driver.compile = RefuseWithCache;
    CHECK(session.Draws(1));
    CHECK(driver.Logged("pipeline binaries off") && driver.Restored() == 0);
}
void BinariesAvailable() {
    const Store store;
    Fill(store, kGeForce, Ids(1, 3));
    {
        Session session(kGeForce);
        session.Start();
        session.Finish();
        CHECK(session.Counts().loaded == 3 && driver.Restored() == 0);
    }
    {
        Session session(kGeForce);
        session.Start();
        session.Finish();
        CHECK(session.Counts().loaded == 3 && driver.Restored() == 3 && driver.Compiles() == 3);
    }
    Session session(kGeForce);
    driver.compile = [](const Compile& call) { return call.restored ? Refuse(VK_ERROR_UNKNOWN) : Answer{}; };
    session.Start();
    session.Finish();
    CHECK(session.Counts().loaded == 3 && session.Counts().failed == 0 && driver.Compiles() == 6);
}
void StoreOfAnotherGpu() {
    const Store store;
    constexpr Entry dynamic{.id = 5, .attributes = 2};
    auto entries = Ids(1, 4);
    entries.push_back(dynamic);
    Fill(store, kRadeon5900HS, entries);
    {
        Session session(kRx580);
        session.Start();
        session.Finish();
        CHECK(session.Counts().loaded == 4 && session.Counts().rejected == 1 && driver.Attempts(5) == 0);
    }
    {
        Session session(kRadeon5900HS);
        session.Start();
        session.Finish();
        CHECK(session.Counts().loaded == 5);
    }
    Session session(kGeForce); // its shaders are compiled for another profile
    session.Start();
    CHECK(session.Counts().total == 0);
    CHECK(store.Count(".key") == 0 && session.Draws(1));
}
void StoreOfAnotherDriver() {
    const Store store;
    Fill(store, kRx580, Ids(1, 12));
    const fs::path record = store.File("serial-builds.bin");
    {
        Session session(kRx580);
        session.HoldFirstBatch(4);
        const u32 victim = driver.Read(&Driver::compiles).back().id;
        driver.compile = [=](const Compile& call) { return call.id == victim && call.attempt <= 2 ? Refuse(VK_ERROR_UNKNOWN) : Answer{}; };
        driver.Release();
        session.Finish();
        CHECK(session.Counts().loaded == 12 && Probe::Serial(session.Cache()));
        REQUIRE(WaitFor([&] { return InPlace(record); }));
    }
    {
        Session session(kRx580);
        session.Start(4);
        CHECK(Probe::Serial(session.Cache()));
        session.Finish();
        CHECK(session.Counts().loaded == 12 && driver.Read(&Driver::most_running) == 1);
    }
    Gpu updated = kRx580;
    updated.version = 0x800118;
    Session session(updated);
    session.Start(4);
    CHECK(!Probe::Serial(session.Cache()));
    session.Finish();
    CHECK(session.Counts().loaded == 12);
    CHECK(WaitFor([&] { return !InPlace(record); }));
}
void CutFiles() {
    const Store store;
    Fill(store, kRx580, Ids(1, 8));
    const auto cut = [](const fs::path& file, const std::function<uintmax_t(uintmax_t payload)>& size) {
        fs::resize_file(file, size(fs::file_size(file) - PipelineCachePolicy::SealSize));
    };
    cut(store.KeyFile({.id = 1}), [](uintmax_t) { return 0; });
    cut(store.KeyFile({.id = 2}), [](uintmax_t) { return 1; });
    cut(store.KeyFile({.id = 3}), [](uintmax_t) { return 40; });
    cut(store.KeyFile({.id = 4}), [](uintmax_t payload) { return payload - 1; });
    cut(store.MetaFile(VertexHash({.id = 5})), [](uintmax_t payload) { return payload / 2; });
    cut(store.SpirvFile(FragmentHash({.id = 6})), [](uintmax_t payload) { return payload - 4; });
    Session session;
    session.Start();
    session.Finish();
    CHECK(session.Counts().read == 8 && session.Counts().loaded == 2 && session.Counts().rejected == 6);
    for (u32 id = 1; id <= 8; ++id) {
        CHECK(session.Draws(id));
    }
}
void FlipByte(const fs::path& file) {
    auto bytes = fixture::Read(file);
    bytes[bytes.size() / 3] ^= 0x40;
    fixture::Write(file, bytes);
}
void CorruptFiles() {
    const Store store;
    Fill(store, kRx580, Ids(1, 6));
    const fs::path key = store.KeyFile({.id = 1}), meta = store.MetaFile(VertexHash({.id = 2})), spirv = store.SpirvFile(VertexHash({.id = 3}));
    for (const auto& file : {key, meta, spirv}) {
        FlipByte(file);
    }
    Session session;
    session.Start();
    session.Finish();
    CHECK(session.Counts().loaded == 3 && session.Counts().rejected == 3);
    CHECK(driver.Attempts(1) == 0 && driver.Attempts(2) == 0 && driver.Attempts(3) == 0);
    CHECK(WaitFor([&] { return !InPlace(key) && !InPlace(meta) && !InPlace(spirv); }));
    CHECK(store.Count(".key") == 5);
}
void OldFormat() {
    const Store store;
    Fill(store, kRx580, Ids(1, 6));
    std::vector<fs::path> files;
    for (const auto& file : fs::directory_iterator(store.Folder())) {
        files.push_back(file.path());
    }
    for (const auto& file : files) { // as 0.1.0 wrote them: without a seal
        fs::resize_file(file, fs::file_size(file) - PipelineCachePolicy::SealSize);
    }
    auto other_version = fixture::Read(store.KeyFile({.id = 6}));
    other_version[0] ^= 0x7f;
    fixture::Write(store.KeyFile({.id = 6}), other_version);
    Session session;
    session.Start();
    session.Finish();
    CHECK(session.Counts().loaded == 5 && session.Counts().rejected == 1 && driver.Attempts(6) == 0);
}
void ReadFailure() {
    const Store store;
    Fill(store, kRx580, Ids(1, 6));
    const auto profile = fixture::Read(store.Profile());
    fs::remove(store.Profile());
    fs::create_directory(store.Profile()); // it is there and cannot be read
    {
        Session session;
        session.Start();
        CHECK(session.Counts().total == 0);
        CHECK(session.Draws(1) && session.Draws(50));
    }
    CHECK(store.Count(".key") == 6 && !fs::exists(store.KeyFile({.id = 50})));
    fs::remove(store.Profile());
    fixture::Write(store.Profile(), profile);
    fs::create_directory(store.File("g_unreadable.key"));
    Session session;
    session.Start();
    session.Finish();
    CHECK(session.Counts().loaded == 6 && session.Counts().rejected == 1);
}
void WriteFailure() {
    const Store store;
    fs::create_directories(store.KeyFile({.id = 1}) / "in the way");
    {
        Session session;
        session.Start();
        CHECK(session.Draws(1) && session.Draws(2));
    }
    CHECK(fs::exists(store.KeyFile({.id = 1}) / "in the way") && fs::exists(store.KeyFile({.id = 2})));
    CHECK(store.Count(".tmp") == 0);
    const Store no_folder;
    fixture::Write(no_folder.Folder(), "a file where the folder should be");
    Session session;
    session.Start();
    CHECK(session.Draws(1) && session.Draws(2));
}
void ValidEntriesKept() { CHECK_FAULTLESS(StoreFaults(WarmUpLikeTheRenderer)); }
void ConsecutiveSessions() {
    const Store store;
    Fill(store, kRx580, Ids(1, 20), true);
    const u32 files = store.Count(".key") + store.Count(".meta") + store.Count(".spv");
    for (int round = 0; round < 3; ++round) {
        Session session;
        session.Start();
        session.Finish();
        CHECK_IS(session.Counts().loaded, 21);
        CHECK_IS(session.Counts().rejected, 0);
        for (u32 id = 1; id <= 20; ++id) {
            CHECK_REUSED(session, id);
        }
    }
    CHECK(store.Count(".key") + store.Count(".meta") + store.Count(".spv") == files);

    constexpr u64 kShader = 0xB0000001;
    {
        Session session;
        session.Start();
        for (size_t permutation = 0; permutation < 3; ++permutation) {
            StoreShader(Shader::HwStage::Vertex, Shader::SwStage::Vertex, kShader, 0, permutation);
        }
        REQUIRE(WaitFor([&] { return InPlace(store.File(fmt::format("{:#018x}_2.spv", kShader))); }));
    }
    Session session;
    session.Start();
    CHECK(Probe::Restore(session.Cache(), kShader)); // so that the next permutation of this shader is the fourth
    CHECK(Probe::Permutations(session.Cache(), kShader) == 3);
    CHECK(!Probe::Restore(session.Cache(), 0xB0000002));
}
constexpr std::pair<const char*, const char*> kNine[] = {{"CUSA19610", "01.00"}, {"CUSA19610", "01.01"}, {"CUSA19610", "01.02"},
                                                         {"CUSA19620", "01.00"}, {"CUSA19620", "01.01"}, {"CUSA10602", "01.00"},
                                                         {"CUSA10602", "01.03"}, {"CUSA10602", "01.04"}, {"CUSA18093", "01.00"}};
void NineBuilds() {
    Store store;
    std::set<std::string> folders;
    u32 unseen = 900;
    for (const auto& [serial, version] : kNine) {
        const fixture::About about(std::string(serial) + " " + version);
        store.Use(serial, version);
        Everyday(store, kRx580, unseen++);
        CHECK(store.Count(".key") >= 13); // the builds of one title share what they compiled
        folders.insert(store.Folder().string());
        {
            Session session(kRadeon5900HS);
            driver.merge = [](const Merge&) { return VK_ERROR_UNKNOWN; };
            driver.compile = RefuseFirst;
            session.Start();
            Probe::Seed(session.Cache());
            session.Finish();
            CHECK(session.Counts().failed == 0 && session.Draws(950));
        }
        CHECK(driver.Read(&Driver::merges).empty());
        CHECK_NOTHING_LEFT();
    }
    CHECK(folders.size() == 4);
}

// -------------------------------------------------------------- diagnostics ---

void ResultInLog() {
    for (const VkResult result : {VK_ERROR_UNKNOWN, VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_DEVICE_LOST, VK_ERROR_INITIALIZATION_FAILED}) {
        const Store store;
        Session session;
        driver.compile = [=](const Compile&) { return Refuse(result); };
        CHECK(!session.Draws(1));
        CHECK(driver.Logged(fmt::format("{} ({})", vk::to_string(vk::Result(result)), int(result))));
    }
}
void WorkerInLog() {
    CHECK_FAULTLESS(SeedFaults(SeedLikeTheRenderer, {4}));
    CHECK(driver.Logged("seed, main cache into worker 4 of 6"));
}
void OriginInLog() {
    WarmUpFailure(RefuseAlways);
    CHECK(driver.Logged("(warm-up)") && !driver.Logged("(on demand)"));
    DrawFaults(DrawLikeTheRenderer, RefuseAlways, false);
    CHECK(driver.Logged("(on demand)") && !driver.Logged("(warm-up)"));
}
void KeyInLog() {
    DrawFaults(DrawLikeTheRenderer, RefuseAlways, false);
    CHECK(driver.Logged(fmt::format("graphics pipeline {:#x}", KeyHash({.id = kDrawn}))));
    const Store store;
    Session session;
    driver.compile = RefuseFirst;
    CHECK(session.Dispatches(0xABCD));
    CHECK(driver.Logged("compute pipeline 0xabcd"));
}
void ShadersInLog() {
    WarmUpFailure(RefuseAlways);
    const Entry entry{.id = 2};
    CHECK(driver.Logged(Vulkan::PipelineCache::GetShaderName(Shader::HwStage::Vertex, VertexHash(entry))));
    CHECK(driver.Logged(Vulkan::PipelineCache::GetShaderName(Shader::HwStage::Fragment, FragmentHash(entry))));
    CHECK(driver.Logged("topology 4, samples 1, vertex input static (0 attributes), pipeline binaries off"));
    CHECK(driver.Logged("device 1002:6fdf, driver AmdProprietary 2.0.279 (0x800117), Vulkan 1.3.260"));
}
void WarmUpStateInLog() {
    WarmUpFailure(RefuseAlways);
    CHECK(driver.Logged("warm-up active, 1 driver compilations running"));
    DrawFaults(DrawLikeTheRenderer, RefuseAlways, false);
    CHECK(driver.Logged("warm-up inactive, 1 driver compilations running"));
}
void RecoveryInLog() {
    DrawFaults(DrawLikeTheRenderer, RefuseWithCache, true);
    CHECK(driver.Logged(fmt::format("graphics pipeline {:#x} created without the pipeline cache", KeyHash({.id = kDrawn}))));
    DrawFaults(DrawLikeTheRenderer, RefuseAlways, false);
    CHECK(driver.Logged("one more try, with no other pipeline building") && driver.Logged("Pipeline recovery failed"));
}
void NoFlood() {
    const Store store;
    Fill(store, kRx580, Ids(1, 100));
    Session session;
    driver.compile = RefuseAlways;
    session.Start(4);
    session.Finish();
    const auto text = driver.LogText();
    CHECK(std::ranges::count(text, '\n') == RecoveryLog::MostNotes + 1);
    CHECK(text.ends_with("further failures of this session are not listed\n"));
    CHECK(!session.Draws(500)); // the last word is never left out
    CHECK(driver.LogText().find("Pipeline recovery failed") != std::string::npos);
}
void LastWordKept() {
    const Store store;
    Session session;
    bool logged_before_retry = false;
    driver.compile = [&](const Compile& call) {
        if (call.attempt == 2) {
            logged_before_retry = driver.Logged("ErrorUnknown (-13)"); // a crash in this call would leave the line
        }
        return Refuse(VK_ERROR_UNKNOWN);
    };
    CHECK(!session.Draws(1));
    CHECK(logged_before_retry);
    const auto text = driver.LogText();
    const auto last = text.rfind('\n', text.size() - 2) + 1;
    CHECK(text.substr(last).starts_with("Pipeline recovery failed: creation of graphics pipeline"));
    CHECK(text.substr(last).find("ErrorUnknown (-13)") != std::string::npos);
}
void SanitizedReport() {
    DrawFaults(DrawLikeTheRenderer, RefuseAlways, false);
    const auto diagnostics = driver.LogText();
    std::string log;
    while (log.size() < 700 * 1024) {
        log += "Loading C:\\Users\\Jogador\\Games\\13S\\user\\cache on PC-DO-JOGADOR\n";
    }
    log += diagnostics;
    const tsr::PrivateFacts facts{.user_names = {"Jogador"}, .machine_names = {"PC-DO-JOGADOR"}, .profile_folders = {"C:\\Users\\Jogador"}, .install_folders = {}};
    const auto sent = tsr::LastBytes(tsr::ScrubText(log, facts), tsr::kMostLogBytes);
    CHECK(sent.size() <= tsr::kMostLogBytes);
    CHECK(sent.find("Jogador") == std::string::npos && sent.find("JOGADOR") == std::string::npos);
    CHECK(sent.ends_with(diagnostics)); // word for word: result, key, shaders, state, device and driver
}

// ------------------------------------------------------------ counterproofs ---
// The renderer's own way passes the same checker first.

void FatalAssertReturns() {
    CHECK_FAULTLESS(SeedFaults(SeedLikeTheRenderer, {2}));
    CHECK_NAMES(SeedFaults(SeedWith([](vk::Result) { RecoveryLog::Instance().Fatal("Failed to seed compiler pipeline cache"); }), {2}), "the game stops on a recoverable failure");
}
void MergeFailureIgnored() {
    CHECK_FAULTLESS(SeedFaults(SeedLikeTheRenderer, {2}));
    CHECK_NAMES(SeedFaults(SeedWith([](vk::Result) {}), {2}), "the VkResult is not in the diagnostics");
}
void InvalidCachePublished() {
    CHECK_FAULTLESS(SeedFaults(SeedLikeTheRenderer, {2}));
    const auto keep = SeedWith([](vk::Result result) { RecoveryLog::Instance().Note(fmt::format("{}; worker 2 of 6", ResultText(result))); });
    CHECK_NAMES(SeedFaults(keep, {2}), "a cache whose merge failed stays in use");
}
Faults AfterExit(const std::function<void(Session&)>& defect) {
    const Store store;
    {
        Session session;
        CHECK(session.Draws(1));
        defect(session);
    }
    return driver.Read(&Driver::misuse);
}
void UseAfterDestruction() {
    CHECK_FAULTLESS(AfterExit([](Session&) {}));
    CHECK_NAMES(AfterExit([](Session& session) {
        auto cache = session.Device().GetDevice().createPipelineCacheUnique({}).value;
        const vk::PipelineCache kept = *cache;
        cache.reset();
        CreateRaw(session, 2, kept);
    }), "a pipeline creation used a destroyed pipeline cache");
}
void DoubleDestruction() {
    CHECK_FAULTLESS(AfterExit([](Session&) {}));
    CHECK_NAMES(AfterExit([](Session& session) {
        const auto device = session.Device().GetDevice();
        const auto pipeline = CreateRaw(session, 2, {}).second;
        device.destroyPipeline(pipeline);
        device.destroyPipeline(pipeline);
    }), "double destruction of a pipeline");
}
// Tries again while `again` says so.
DrawWay Retrying(std::function<bool(vk::Result, u32 attempt)> again) {
    return [=](Session& session, u32 id) {
        for (u32 attempt = 1;; ++attempt) {
            const auto [result, pipeline] = CreateRaw(session, id, {});
            RecoveryLog::Instance().Note(ResultText(result));
            if (result == vk::Result::eSuccess) {
                return pipeline;
            }
            if (attempt == 64) {
                throw Endless{};
            }
            if (!again(result, attempt)) {
                RecoveryLog::Instance().Fatal("the pipeline is impossible");
            }
        }
    };
}
void EndlessRetry() {
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, RefuseAlways, false));
    CHECK_NAMES(DrawFaults(Retrying([](vk::Result, u32) { return true; }), RefuseAlways, false), "the creation is repeated without end");
}
void LostDeviceRetried() {
    const auto lost = [](const Compile&) { return Refuse(VK_ERROR_DEVICE_LOST); };
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, lost, false, VK_ERROR_DEVICE_LOST));
    CHECK_NAMES(DrawFaults(Retrying([](vk::Result, u32 attempt) { return attempt < 3; }), lost, false, VK_ERROR_DEVICE_LOST), "a lost device is tried again");
}
void NullPipelinePublished() {
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, RefuseAlways, false));
    CHECK_NAMES(DrawFaults([](Session& session, u32 id) {
        const auto [result, pipeline] = CreateRaw(session, id, {});
        RecoveryLog::Instance().Note(ResultText(result));
        return pipeline;
    }, RefuseAlways, false), "a null pipeline is published");
}
void CreationResultIgnored() {
    const auto stale = [](const Compile&) { return Answer{VK_ERROR_UNKNOWN, Answer::Stale}; };
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, stale, false));
    CHECK_NAMES(DrawFaults([](Session& session, u32 id) { return CreateRaw(session, id, {}).second; }, stale, false), "a pipeline the driver refused is published");
}
void SilentDrawFailure() {
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, RefuseAlways, false));
    const auto faults = DrawFaults([](Session& session, u32 id) {
        CreateRaw(session, id, {});
        return vk::Pipeline{};
    }, RefuseAlways, false);
    CHECK_NAMES(faults, "a mandatory pipeline fails without stopping");
    CHECK_NAMES(faults, "the VkResult is not in the diagnostics");
}
void IncompatibleAccepted() {
    CHECK_FAULTLESS(StoreFaults(WarmUpLikeTheRenderer));
    CHECK_NAMES(StoreFaults([](Session& session) {
        WarmUpLikeTheRenderer(session);
        CreateRaw(session, 5, {});
    }), "an entry that does not fit this GPU is compiled");
}
void ValidStoreDiscarded() {
    CHECK_FAULTLESS(StoreFaults(WarmUpLikeTheRenderer));
    CHECK_NAMES(StoreFaults([](Session& session) {
        WarmUpLikeTheRenderer(session);
        Storage::DataBase::Instance().Clear();
    }), "a valid entry is discarded");
}
Faults MergeBesideWarmUp(bool into_the_main_cache) {
    const Store store;
    Fill(store, kRx580, Ids(1, 6));
    Session session;
    session.HoldFirstBatch(2);
    const auto device = session.Device().GetDevice();
    const auto worker = device.createPipelineCacheUnique({}).value;
    const auto main = Probe::Main(session.Cache());
    const auto result = into_the_main_cache ? device.mergePipelineCaches(main, *worker) : device.mergePipelineCaches(*worker, main);
    CHECK(result == vk::Result::eSuccess);
    driver.Release();
    session.Finish();
    return driver.Read(&Driver::misuse);
}
void SynchronizationLost() {
    CHECK_FAULTLESS(MergeBesideWarmUp(false));
    CHECK_NAMES(MergeBesideWarmUp(true), "the destination of a merge was in use");
}
void ResultLost() {
    CHECK_FAULTLESS(SeedFaults(SeedLikeTheRenderer, {3}, VK_ERROR_OUT_OF_DEVICE_MEMORY));
    const auto vague = SeedWith([](vk::Result) { RecoveryLog::Instance().Note("Pipeline cache merge failed; worker 3 of 6"); });
    CHECK_NAMES(SeedFaults(vague, {3}, VK_ERROR_OUT_OF_DEVICE_MEMORY), "the VkResult is not in the diagnostics");
}
void FalseRecovery() {
    CHECK_FAULTLESS(DrawFaults(DrawLikeTheRenderer, RefuseAlways, false));
    CHECK_NAMES(DrawFaults([](Session& session, u32 id) {
        RecoveryLog::Instance().Note(ResultText(CreateRaw(session, id, {}).first));
        RecoveryLog::Instance().Note("graphics pipeline created without the pipeline cache");
        RecoveryLog::Instance().Fatal("no pipeline");
        return vk::Pipeline{};
    }, RefuseAlways, false), "a recovery that did not happen is reported");
}

// --------------------------------------------------- files, order and identity ---

using Vulkan::GraphicsPipelineKey;
using Bytes = std::vector<u8>;

Bytes Payload(size_t size, u8 value) { return Bytes(size, value); }
Bytes Contents(const fs::path& file) {
    const auto text = fixture::Read(file);
    return Bytes(text.begin(), text.end());
}
std::map<std::string, Bytes> Snapshot(const Store& store) {
    std::map<std::string, Bytes> files;
    for (const auto& file : fs::directory_iterator(store.Folder())) {
        if (file.is_regular_file()) {
            files.emplace(file.path().filename().string(), Contents(file.path()));
        }
    }
    return files;
}

// A file kept open the way the renderer's own reader opens it.
class OpenReader {
public:
#ifdef _WIN32
    explicit OpenReader(const fs::path& file) : handle_(file, GENERIC_READ, OPEN_EXISTING) { REQUIRE(static_cast<bool>(handle_)); }
    Bytes Rest() {
        Bytes bytes(1 << 20);
        DWORD read = 0;
        CHECK(ReadFile(handle_.Get(), bytes.data(), DWORD(bytes.size()), &read, nullptr));
        bytes.resize(read);
        return bytes;
    }

private:
    PipelineCacheFiles::Handle handle_;
#else
    explicit OpenReader(const fs::path& file) : stream_(file, std::ios::binary) { REQUIRE(stream_.is_open()); }
    Bytes Rest() { return Bytes(std::istreambuf_iterator<char>(stream_), std::istreambuf_iterator<char>()); }

private:
    std::ifstream stream_;
#endif
};

// While it lives the system refuses to replace `file`: another program has it open for itself (Windows), or nothing more may
// be written (Linux).
class Obstacle {
public:
#ifdef _WIN32
    explicit Obstacle(const fs::path& file) : handle_(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)) {
        REQUIRE(handle_ != INVALID_HANDLE_VALUE);
    }
    ~Obstacle() { CloseHandle(handle_); }

private:
    HANDLE handle_;
#else
    explicit Obstacle(const fs::path&) : handler_(std::signal(SIGXFSZ, SIG_IGN)) {
        REQUIRE(getrlimit(RLIMIT_FSIZE, &own_) == 0);
        rlimit none = own_;
        none.rlim_cur = 1;
        REQUIRE(setrlimit(RLIMIT_FSIZE, &none) == 0);
    }
    ~Obstacle() {
        setrlimit(RLIMIT_FSIZE, &own_);
        std::signal(SIGXFSZ, handler_);
    }

private:
    rlimit own_{};
    void (*handler_)(int);
#endif
public:
    Obstacle(const Obstacle&) = delete;
    Obstacle& operator=(const Obstacle&) = delete;
};

void RefuseInWarmUp(u32 id, u32 threads = 2) {
    Session session;
    driver.compile = RefuseId(id);
    session.Start(threads);
    session.Finish();
    CHECK_IS(session.Counts().failed, 1);
    CHECK(!Probe::Holds(session.Cache(), Key(id)));
    CHECK(driver.Logged("stored entry dropped"));
}

void RemovedAfterReaders() {
    const Store store;
    Fill(store, kRx580, Ids(1, 4));
    const auto file = store.KeyFile({.id = 2});
    { CHECK(!OpenReader(file).Rest().empty()); }
    RefuseInWarmUp(2);
    CHECK(!fs::exists(file));
    CHECK_IS(store.Count(".key"), 3);
}
void RemovedWithReader() {
    const Store store;
    Fill(store, kRx580, Ids(1, 4));
    const auto file = store.KeyFile({.id = 2});
    const auto before = Contents(file);
    OpenReader reader(file);
    RefuseInWarmUp(2);
    CHECK(!fs::exists(file));
    CHECK(reader.Rest() == before); // the reader keeps what it opened
}
void InvalidEntryStaysAway() {
    const Store store;
    Fill(store, kRx580, Ids(1, 4));
    RefuseInWarmUp(2);
    for (int round = 0; round < 3; ++round) {
        Session session;
        session.Start();
        session.Finish();
        CHECK_IS(session.Counts().read, 3);
        CHECK_IS(session.Counts().loaded, 3);
        CHECK_IS(driver.Attempts(2), 0);
        CHECK(!fs::exists(store.KeyFile({.id = 2})));
    }
}

using OrderWay = std::function<void(Storage::DataBase&, const std::string& name, const Bytes&)>;
void SaveThenInvalidate(Storage::DataBase& db, const std::string& name, const Bytes& bytes) {
    db.Save(Storage::BlobType::PipelineKey, name, Bytes(bytes));
    db.Remove(Storage::BlobType::PipelineKey, name);
}
Faults OrderFaults(const OrderWay& way) {
    const Store store;
    {
        Session session;
        session.Start();
        for (int entry = 0; entry < 40; ++entry) {
            way(Storage::DataBase::Instance(), fmt::format("g_order_{}", entry), Payload(20000, u8(entry)));
        }
    }
    Faults faults;
    if (store.Count(".key")) {
        faults.push_back("an invalidated entry is back");
    }
    if (store.Count(".tmp")) {
        faults.push_back("a temporary file is left behind");
    }
    return faults;
}
void LateWrite() {
    CHECK_FAULTLESS(OrderFaults(SaveThenInvalidate));
    const Store store;
    {
        Session session;
        session.Start();
        auto& db = Storage::DataBase::Instance();
        db.Remove(Storage::BlobType::PipelineKey, "g_again");
        db.Save(Storage::BlobType::PipelineKey, "g_again", Payload(100, 1));
    }
    CHECK(fs::exists(store.File("g_again.key"))); // what the game compiles after the removal is kept
}
void EndWithPendingWrites() {
    const Store store;
    const u32 errors = Storage::DataBase::GetFileErrors().count;
    {
        Session session;
        session.Start();
        for (int entry = 0; entry < 100; ++entry) {
            CHECK(Storage::DataBase::Instance().Save(Storage::BlobType::PipelineKey, fmt::format("g_pending_{}", entry), Payload(30000, u8(entry))));
        }
    }
    CHECK_IS(Storage::DataBase::Instance().PendingRequests(), 0);
    CHECK_IS(store.Count(".key"), 100);
    CHECK_IS(store.Count(".tmp"), 0);
    CHECK_IS(Storage::DataBase::GetFileErrors().count, errors);
    u32 whole = 0;
    for (int entry = 0; entry < 100; ++entry) {
        auto bytes = Contents(store.File(fmt::format("g_pending_{}.key", entry)));
        whole += PipelineCachePolicy::Unseal(bytes) == PipelineCachePolicy::BlobState::Intact && bytes == Payload(30000, u8(entry));
    }
    CHECK_IS(whole, 100);
}
void SessionAfterEnd() {
    const Store store;
    Fill(store, kRx580, Ids(1, 8));
    {
        Session session;
        session.Start();
        session.Finish();
        for (u32 id = 101; id <= 120; ++id) {
            CHECK_COMPILED(session, id);
        }
    }
    Session session; // right after the other one, with nothing to wait for
    session.Start();
    session.Finish();
    CHECK_IS(session.Counts().read, 28);
    CHECK_IS(session.Counts().loaded, 28);
    CHECK_REUSED(session, 101);
    CHECK_REUSED(session, 120);
}
void ReplaceExistingFile() {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key";
    for (const size_t size : {size_t(100), size_t(50000), size_t(0), size_t(7)}) {
        CHECK_IS(PipelineCacheFiles::WriteFileAtomically(file, Payload(size, u8(size))).value(), 0);
        CHECK(Contents(file) == Payload(size, u8(size)));
    }
    CHECK_IS(std::distance(fs::directory_iterator(folder.path()), fs::directory_iterator()), 1);
}
void FailedReplacementKeepsFile() {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key";
    const auto valid = Payload(20000, 7);
    CHECK_IS(PipelineCacheFiles::WriteFileAtomically(file, valid).value(), 0);
    std::error_code error;
    {
        const Obstacle obstacle(file);
        error = PipelineCacheFiles::WriteFileAtomically(file, Payload(30000, 8));
    }
    CHECK(static_cast<bool>(error));
    CHECK(Contents(file) == valid);
    CHECK_IS(std::distance(fs::directory_iterator(folder.path()), fs::directory_iterator()), 1);
    CHECK_IS(PipelineCacheFiles::WriteFileAtomically(file, Payload(30000, 8)).value(), 0);
}
void ReadsDuringPublication() {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key";
    constexpr size_t kBytes = 20000;
    REQUIRE(!PipelineCacheFiles::WriteFileAtomically(file, Payload(kBytes, 0)));
    std::atomic<bool> writing{true};
    std::atomic<u32> whole{0}, torn{0}, unreadable{0};
    std::atomic<int> read_error{0}, write_error{0};
    {
        std::vector<std::jthread> readers;
        for (int reader = 0; reader < 3; ++reader) {
            readers.emplace_back([&] {
                Bytes bytes;
                do {
                    if (const auto error = PipelineCacheFiles::ReadWholeFile(file, bytes)) {
                        ++unreadable;
                        read_error = error.value();
                    } else {
                        const bool good = bytes.size() == kBytes && std::ranges::count(bytes, bytes.front()) == std::ptrdiff_t(kBytes);
                        ++(good ? whole : torn);
                    }
                } while (writing);
            });
        }
        for (int version = 1; version <= 300; ++version) {
            if (const auto error = PipelineCacheFiles::WriteFileAtomically(file, Payload(kBytes, u8(version)))) {
                write_error = error.value();
            }
        }
        writing = false;
    }
    CHECK_IS(torn, 0);
    CHECK_IS(unreadable, 0);
    CHECK_IS(read_error, 0);
    CHECK_IS(write_error, 0); // a reader does not cost a write
    CHECK(whole > 0);
    CHECK(Contents(file) == Payload(kBytes, u8(300)));
}
void WritersOfOneKey() {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key";
    std::atomic<int> error{0};
    {
        std::vector<std::jthread> writers;
        for (int writer = 0; writer < 4; ++writer) {
            writers.emplace_back([&, writer] {
                for (int turn = 0; turn < 60; ++turn) {
                    if (const auto failed = PipelineCacheFiles::WriteFileAtomically(file, Payload(20000, u8(writer + 1)))) {
                        error = failed.value();
                    }
                }
            });
        }
    }
    CHECK_IS(error, 0);
    const auto bytes = Contents(file);
    REQUIRE(bytes.size() == 20000);
    CHECK(bytes.front() >= 1 && bytes.front() <= 4 && bytes == Payload(20000, bytes.front()));
    CHECK_IS(std::distance(fs::directory_iterator(folder.path()), fs::directory_iterator()), 1);
}
#ifdef _WIN32
constexpr bool kRefuses = true;
constexpr unsigned long kDenied = ERROR_ACCESS_DENIED;
#else
constexpr bool kRefuses = false; // a rename replaces any file here
constexpr unsigned long kDenied = 5;
#endif
// Refuses to put anything in the place of an existing `file`, as Windows does while it still works on that file.
struct RefusedReplacement {
    explicit RefusedReplacement(const fs::path& file) {
        refusing::answer = [this, file](const fs::path& to) { return to == file && fs::exists(file) ? (++refused, kDenied) : 0ul; };
    }
    ~RefusedReplacement() { refusing::answer = nullptr; }
    std::atomic<u32> refused{0};
};
size_t FilesIn(const fixture::TempFolder& folder) { return size_t(std::distance(fs::directory_iterator(folder.path()), fs::directory_iterator())); }
void RefusedReplacementWritten() {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key";
    REQUIRE(!refusing::Write(file, Payload(20000, 1)));
    const RefusedReplacement refusal(file);
    for (u8 version = 2; version < 6; ++version) {
        CHECK_IS(refusing::Write(file, Payload(20000 + version, version)).value(), 0);
        CHECK(Contents(file) == Payload(20000 + version, version));
        CHECK_IS(FilesIn(folder), 1);
    }
    CHECK_IS(refusal.refused.load(), kRefuses ? 4 : 0);
}
void RefusedForGoodKeepsFile() {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key";
    const auto valid = Payload(20000, 1);
    REQUIRE(!refusing::Write(file, valid));
    if (kRefuses) {
        refusing::answer = [&](const fs::path&) { return kDenied; }; // nor may the old file be renamed
        CHECK_IS(refusing::Write(file, Payload(30000, 2)).value(), int(kDenied));
        CHECK(Contents(file) == valid && FilesIn(folder) == 1);
        u32 placed = 0;
        refusing::answer = [&](const fs::path& to) { return to == file && (++placed == 1 || placed % 2 == 0) ? kDenied : 0ul; }; // only the old file may come back
        CHECK_IS(refusing::Write(file, Payload(30000, 2)).value(), int(kDenied));
        CHECK_IS(placed, 7); // three turns, each of which gives the old file its name back
        CHECK(Contents(file) == valid && FilesIn(folder) == 1);
        refusing::answer = nullptr;
#ifdef _WIN32
        REQUIRE(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY));
        CHECK_IS(refusing::Write(file, Payload(30000, 2)).value(), ERROR_ACCESS_DENIED); // someone chose that
        REQUIRE(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL));
        CHECK(Contents(file) == valid && FilesIn(folder) == 1);
#endif
    }
    const auto in_the_way = folder.path() / "folder.key";
    fs::create_directories(in_the_way / "content");
    CHECK(static_cast<bool>(refusing::Write(in_the_way, valid)));
    CHECK(fs::is_directory(in_the_way / "content") && FilesIn(folder) == 2);
}
void ReadersDuringRefusals() {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key";
    REQUIRE(!refusing::Write(file, Payload(20000, 1)));
    std::atomic<u32> reads{0};
    std::atomic<int> read_error{0};
    std::atomic<bool> torn{false}, writing{true};
    const RefusedReplacement refusal(file);
    {
        std::vector<std::jthread> readers;
        for (int reader = 0; reader < 3; ++reader) {
            readers.emplace_back([&] {
                Bytes bytes;
                do {
                    if (const auto error = refusing::Read(file, bytes)) {
                        read_error = error.value();
                    } else if (bytes.size() != 20000 || std::ranges::count(bytes, bytes.front()) != 20000) {
                        torn = true;
                    }
                    ++reads;
                } while (writing);
            });
        }
        for (u32 version = 0; version < 200; ++version) {
            CHECK_IS(refusing::Write(file, Payload(20000, u8(version))).value(), 0);
        }
        writing = false;
    }
    CHECK_IS(read_error, 0);
    CHECK(!torn && reads > 0);
    CHECK_IS(refusal.refused.load(), kRefuses ? 200 : 0);
}
void OnlyItsReadersWait() {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key";
    const auto valid = Payload(20000, 2);
    REQUIRE(!refusing::Write(file, Payload(20000, 1)));
    const auto read = [](const fs::path& path) {
        Bytes bytes;
        const auto error = refusing::Read(path, bytes);
        return std::pair{error.value(), bytes};
    };
    std::future<std::pair<int, Bytes>> other, own;
    bool other_waited = false, own_waited = false;
    refusing::answer = [&](const fs::path& to) {
        if (to != file) {
            return 0ul;
        }
        if (fs::exists(file)) {
            other = std::async(std::launch::async, read, folder.path() / "missing.key");
            other_waited = other.wait_for(std::chrono::seconds{10}) != std::future_status::ready;
            return kDenied;
        }
        own = std::async(std::launch::async, read, file); // it has no name now
        own_waited = own.wait_for(std::chrono::milliseconds{50}) != std::future_status::ready;
        return 0ul;
    };
    CHECK_IS(refusing::Write(file, valid).value(), 0);
    refusing::answer = nullptr;
    CHECK(Contents(file) == valid);
    CHECK_IS(other.valid(), kRefuses);
    CHECK_IS(own.valid(), kRefuses);
    if (kRefuses) {
        CHECK(!other_waited);
        CHECK(own_waited);
        CHECK(other.get().first != 0);
        CHECK(own.get() == (std::pair{0, valid}));
    }
}
void RefusalLosesTheEntry() {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key";
    const auto entry_kept = [&](auto write, u8 version) {
        REQUIRE(!refusing::Write(file, Payload(100, 1)));
        const RefusedReplacement refusal(file);
        return !write(file, Payload(200, version)) && Contents(file) == Payload(200, version);
    };
    CHECK(entry_kept(refusing::Write, 2));
    CHECK_IS(entry_kept(refusing::WriteWithoutSettingAside, 3), !kRefuses);
    CHECK(entry_kept(refusing::Write, 4));
}
void FileFailureReported() {
    const Store store;
    const auto blocked = store.KeyFile({.id = 1});
    fs::create_directories(blocked / "in the way");
    const auto name = blocked.stem().string();
    const u32 before = Storage::DataBase::GetFileErrors().count;
    std::string on_write, on_removal;
    {
        Session session;
        session.Start();
        CHECK_COMPILED(session, 1); // its file cannot be written; the game goes on
        REQUIRE(WaitFor([&] { return Storage::DataBase::GetFileErrors().count == before + 1; }, "the failed write"));
        on_write = Storage::DataBase::GetFileErrors().last;
        Storage::DataBase::Instance().Remove(Storage::BlobType::PipelineKey, name);
        REQUIRE(WaitFor([&] { return Storage::DataBase::GetFileErrors().count == before + 2; }, "the failed removal"));
        on_removal = Storage::DataBase::GetFileErrors().last;
        CHECK_COMPILED(session, 2);
    }
    CHECK(on_write.starts_with("could not write " + name + ".key: error "));
    CHECK(on_removal.starts_with("could not remove " + name + ".key: error "));
    for (const auto& text : {on_write, on_removal}) {
        CHECK(std::atoi(text.c_str() + text.find("error ") + 6) > 0);
        CHECK(text.find(store.Folder().parent_path().filename().string()) == std::string::npos); // no folder of the player
    }
    CHECK(fs::exists(blocked / "in the way") && fs::exists(store.KeyFile({.id = 2})));
}

// A store in `inside`: filled, refused, replaced and read again, with the driver's pipeline binaries beside it.
void StoreWorksIn(const fs::path& inside, bool extended = false) {
    const Store store("CUSA19610", "01.00", inside, extended);
    Fill(store, kGeForce, Ids(1, 6), true);
    const u32 errors = Storage::DataBase::GetFileErrors().count;
    {
        Session session(kGeForce);
        driver.compile = RefuseId(2);
        session.Start();
        session.Finish();
        CHECK_IS(session.Counts().loaded, 6);
        CHECK_IS(session.Counts().failed, 1);
    }
    CHECK(!fs::exists(store.KeyFile({.id = 2})));
    Session session(kGeForce);
    session.Start();
    session.Finish();
    CHECK_IS(session.Counts().loaded, 6);
    CHECK_IS(driver.Restored(), 5); // the compute pipeline has no binary
    CHECK_REUSED(session, 1);
    CHECK_COMPILED(session, 2);
    CHECK_IS(Storage::DataBase::GetFileErrors().count, errors);
}
void SpacesAndUnicode() { StoreWorksIn(fs::path(u8"pasta do jogador") / fs::path(u8"configura\u00e7\u00f5es \u65e5\u672c\u8a9e")); }
void LongPaths() {
    const fixture::TempFolder probe;
    const size_t used = probe.path().native().size() + 4;
    REQUIRE(used < 130); // the names below have to fit
    const fs::path inside = fs::path(std::string(100, 'a')) / std::string(236 - used - 101, 'b');
    StoreWorksIn(inside);
    const auto file = PipelineCacheFiles::LongPath(probe.path() / std::string(120, 'c') / std::string(120, 'd') / "entry.key");
    fs::create_directories(file.parent_path());
    CHECK(file.native().size() > 260);
    Bytes back;
    CHECK_IS(PipelineCacheFiles::WriteFileAtomically(file, Payload(500, 3)).value(), 0);
    CHECK_IS(PipelineCacheFiles::ReadWholeFile(file, back).value(), 0);
    CHECK(back == Payload(500, 3));
    CHECK_IS(PipelineCacheFiles::RemoveFile(file).value(), 0);
    CHECK(!fs::exists(file));
    CHECK_SAME_PATH(PipelineCacheFiles::LongPath(file), file);
}
void IndependentFolders() {
    Store first;
    Fill(first, kRx580, Ids(1, 3));
    const auto before = Snapshot(first);
    const Store second;
    CHECK(first.Folder() != second.Folder());
    Fill(second, kRx580, Ids(4, 8));
    CHECK_IS(second.Count(".key"), 5);
    CHECK(Snapshot(first) == before);
    first.Use("CUSA19610", "01.00");
    Session session;
    session.Start();
    session.Finish();
    CHECK_IS(session.Counts().loaded, 3);
}
void ReusedAfterRestart() {
    const Store store;
    Fill(store, kRx580, Ids(1, 8));
    {
        Session session;
        session.Start();
        session.Finish();
        CHECK_COMPILED(session, 200);
    }
    CHECK(fs::exists(store.KeyFile({.id = 200})));
    for (int round = 0; round < 2; ++round) {
        Session session;
        session.Start();
        session.Finish();
        CHECK_IS(session.Counts().loaded, 9);
        CHECK_IS(driver.Attempts(200), 1);
        CHECK_REUSED(session, 200);
    }
}

struct Field {
    const char* name;
    void (*change)(GraphicsPipelineKey&);
};
constexpr Field kFields[] = {
    {"stage_hashes", [](GraphicsPipelineKey& key) { key.stage_hashes.back() ^= 1; }},
    {"vertex_buffer_formats", [](GraphicsPipelineKey& key) { key.vertex_buffer_formats.back() = vk::Format::eR8Unorm; }},
    {"patch_control_points", [](GraphicsPipelineKey& key) { key.patch_control_points += 1; }},
    {"num_color_attachments", [](GraphicsPipelineKey& key) { key.num_color_attachments = 2; }},
    {"color_buffers", [](GraphicsPipelineKey& key) { key.color_buffers.back().swizzle.a = AmdGpu::CompSwizzle::Red; }},
    {"blend_controls", [](GraphicsPipelineKey& key) { key.blend_controls.back().enable = 1; }},
    {"write_masks", [](GraphicsPipelineKey& key) { key.write_masks.back() = vk::ColorComponentFlagBits::eR; }},
    {"cb_shader_mask", [](GraphicsPipelineKey& key) { key.cb_shader_mask.raw = 0xf; }},
    {"logic_op", [](GraphicsPipelineKey& key) { key.logic_op = AmdGpu::ColorControl::LogicOp::Xor; }},
    {"num_samples", [](GraphicsPipelineKey& key) { key.num_samples = 4; }},
    {"depth_samples", [](GraphicsPipelineKey& key) { key.depth_samples = 4; }},
    {"color_samples", [](GraphicsPipelineKey& key) { key.color_samples.back() = 4; }},
    {"mrt_mask", [](GraphicsPipelineKey& key) { key.mrt_mask = 2; }},
    {"motion_vectors", [](GraphicsPipelineKey& key) { key.motion_vectors = 1; }},
    {"z_format", [](GraphicsPipelineKey& key) { key.z_format = AmdGpu::DepthBuffer::ZFormat::Z32Float; }},
    {"stencil_format", [](GraphicsPipelineKey& key) { key.stencil_format = AmdGpu::DepthBuffer::StencilFormat::Stencil8; }},
    {"depth_clamp_enable", [](GraphicsPipelineKey& key) { key.depth_clamp_enable = 1; }},
    {"prim_type", [](GraphicsPipelineKey& key) { key.prim_type = AmdGpu::PrimitiveType::LineList; }},
    {"polygon_mode", [](GraphicsPipelineKey& key) { key.polygon_mode = AmdGpu::PolygonMode::Line; }},
    {"clip_space", [](GraphicsPipelineKey& key) { key.clip_space = AmdGpu::ClipSpace::ZeroToW; }},
    {"provoking_vtx_last", [](GraphicsPipelineKey& key) { key.provoking_vtx_last = AmdGpu::ProvokingVtxLast::Last; }},
    {"depth_clip_enable", [](GraphicsPipelineKey& key) { key.depth_clip_enable = 1; }},
};
size_t HashOf(const GraphicsPipelineKey& key) { return std::hash<GraphicsPipelineKey>{}(key); }

using KeyWay = std::function<GraphicsPipelineKey(const GraphicsPipelineKey&)>;
GraphicsPipelineKey StoreAndRestore(const GraphicsPipelineKey& key) {
    Serialization::Archive written;
    key.Serialize(written);
    Serialization::Archive read{written.TakeOff()};
    GraphicsPipelineKey back;
    std::memset(static_cast<void*>(&back), 0xA5, sizeof(back));
    back.Deserialize(read);
    return back;
}
Faults RoundTripFaults(const KeyWay& way) {
    GraphicsPipelineKey everything = Key(1);
    Faults faults;
    for (const Field& field : kFields) {
        GraphicsPipelineKey one = Key(1);
        field.change(one);
        field.change(everything);
        for (const auto& key : {one, everything}) {
            const auto back = way(key);
            if (!(back == key) || HashOf(back) != HashOf(key)) {
                faults.push_back("the key is another one after it was stored");
                return faults;
            }
        }
    }
    return faults;
}
void IdentityAfterStorage() {
    CHECK_FAULTLESS(RoundTripFaults(StoreAndRestore));
    CHECK_IS(sizeof(GraphicsPipelineKey), 352); // the size in the files of earlier versions
    const Store store;
    Fill(store, kRx580, Ids(1, 3));
    Session session;
    session.Start();
    session.Finish();
    for (u32 id = 1; id <= 3; ++id) {
        const auto published = Probe::KeyOf(session.Cache(), id);
        REQUIRE(published.has_value());
        const GraphicsPipelineKey drawn = Key(id);
        CHECK_IS(std::memcmp(&*published, &drawn, sizeof(drawn)), 0);
        CHECK(store.File(fmt::format("g_{:#018x}.key", HashOf(*published))) == store.KeyFile({.id = id}));
    }
}

// How the warm-up hands a key on: captured beside other values.
struct Carrier {
    bool compute = false;
    GraphicsPipelineKey key;
    u64 after = 0;
};
template <typename T> [[gnu::noinline]] const T& CopyInto(std::byte* memory, const T& value) { return *new (memory) T(value); }
[[gnu::noinline]] void Assign(GraphicsPipelineKey& to, const GraphicsPipelineKey& from) { to = from; }

using CopyWay = std::function<void(std::byte* memory, const GraphicsPipelineKey&)>;
void CopyLikeTheRenderer(std::byte* memory, const GraphicsPipelineKey& key) { CopyInto(memory, key); }
Faults CopyFaults(const CopyWay& copy) {
    GraphicsPipelineKey key = Key(1);
    for (const Field& field : kFields) {
        field.change(key);
    }
    Faults faults;
    tsl::robin_map<GraphicsPipelineKey, u32> published;
    for (const int leftover : {0x00, 0xA5, 0xFF}) {
        alignas(GraphicsPipelineKey) std::array<std::byte, sizeof(GraphicsPipelineKey)> memory;
        std::memset(memory.data(), leftover, memory.size());
        copy(memory.data(), key);
        ++published[*std::launder(reinterpret_cast<const GraphicsPipelineKey*>(memory.data()))];
    }
    if (published.size() != 1) {
        faults.push_back("one pipeline is published more than once");
    }
    return faults;
}
void CopiesInUsedMemory() {
    CHECK_FAULTLESS(CopyFaults(CopyLikeTheRenderer));
    CHECK_FAULTLESS(CopyFaults([](std::byte* memory, const GraphicsPipelineKey& key) { Assign(*std::launder(reinterpret_cast<GraphicsPipelineKey*>(memory)), key); }));
    CHECK_FAULTLESS(CopyFaults([](std::byte* memory, const GraphicsPipelineKey& key) {
        alignas(Carrier) std::array<std::byte, sizeof(Carrier)> carried;
        std::memset(carried.data(), 0x3C, carried.size());
        CopyInto(memory, CopyInto(carried.data(), Carrier{true, key, 1}).key);
    }));
    CHECK_FAULTLESS(CopyFaults([](std::byte* memory, const GraphicsPipelineKey& key) {
        DirtyStack();
        const std::function<GraphicsPipelineKey()> job = [key] { return key; };
        CopyInto(memory, job());
    }));
}

const Compile* CompileOf(const std::vector<Compile>& calls, u32 id) {
    const auto found = std::ranges::find(calls, id, &Compile::id);
    return found == calls.end() ? nullptr : &*found;
}
void RestoredVertexInputs() {
    const Store store;
    std::vector<Entry> entries;
    for (u32 attributes = 1; attributes <= 5; ++attributes) {
        entries.push_back({.id = attributes, .attributes = attributes, .static_inputs = true});
    }
    Fill(store, kRx580, entries);
    Session session(kRx580);
    session.Start();
    session.Finish();
    CHECK_IS(session.Counts().loaded, 5);
    const auto calls = driver.Read(&Driver::compiles);
    for (const Entry& entry : entries) {
        const auto* call = CompileOf(calls, entry.id);
        REQUIRE(call != nullptr);
        CHECK(call->static_inputs);
        CHECK_IS(call->attributes, entry.attributes);
        CHECK_IS(call->bindings, entry.attributes);
        const auto published = Probe::KeyOf(session.Cache(), entry.id);
        CHECK(published && *published == Key(entry));
    }
}
void DynamicVertexInputs() {
    const Store store;
    const std::vector<Entry> entries{{.id = 1, .attributes = 2}, {.id = 2, .attributes = 4}};
    Fill(store, kRadeon5900HS, entries);
    Session session(kRadeon5900HS);
    session.Start();
    session.Finish();
    CHECK_IS(session.Counts().loaded, 2);
    for (const Compile& call : driver.Read(&Driver::compiles)) {
        CHECK(!call.static_inputs);
    }
    CHECK(Probe::Holds(session.Cache(), Key(entries[0])) && Probe::Holds(session.Cache(), Key(entries[1])));
}
void NoDynamicVertexInputs() {
    const Store store;
    constexpr Entry fits{.id = 1, .attributes = 2, .static_inputs = true}, foreign{.id = 2, .attributes = 3};
    Fill(store, kRx580, {fits, foreign});
    {
        Session session(kRx580);
        session.Start();
        session.Finish();
        CHECK_IS(session.Counts().loaded, 1);
        CHECK_IS(session.Counts().rejected, 1);
        CHECK_IS(driver.Attempts(foreign.id), 0);
        CHECK(Probe::Holds(session.Cache(), Key(fits)));
    }
    CHECK(fs::exists(store.KeyFile(foreign)));
}
void FirstDrawAfterWarmUp() {
    for (const Gpu& gpu : {kRadeon5900HS, kRx580, kGeForce, kIntel, kMesa, kSteamDeck}) {
        const fixture::About about(gpu.name);
        const Store store;
        Fill(store, gpu, Ids(1, 40));
        Session session(gpu);
        session.Start(4);
        session.Finish();
        CHECK_IS(session.Counts().loaded, 40);
        for (u32 id = 1; id <= 40; ++id) {
            CHECK_REUSED(session, id);
        }
    }
}
void UnseenCompiledOnce() {
    const Store store;
    Fill(store, kRx580, Ids(1, 8));
    {
        Session session;
        session.Start();
        session.Finish();
        CHECK_COMPILED(session, 900);
        CHECK_REUSED(session, 900);
        CHECK_REUSED(session, 900);
        CHECK_IS(driver.Attempts(900), 1);
        CHECK_IS(Probe::Published(session.Cache()), 9);
    }
    CHECK_IS(store.Count(".key"), 9);
}
void DrawOfAWarmingKey() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    u32 victim = 0;
    {
        Session session;
        session.HoldFirstBatch(2);
        victim = driver.Read(&Driver::compiles).front().id;
        driver.compile = [victim](const Compile& call) { return call.id == victim && !call.on_test_thread ? Refuse(VK_ERROR_UNKNOWN) : Answer{}; };
        CHECK_COMPILED(session, victim); // the game's own
        driver.Release();
        session.Finish();
        CHECK_IS(session.Counts().failed, 1);
        CHECK_IS(Probe::Published(session.Cache()), 40);
        CHECK_IS(driver.Live(kPipeline), 40);
        CHECK(driver.Logged("the game has compiled it itself"));
        CHECK_REUSED(session, victim);
    }
    CHECK(fs::exists(store.KeyFile({.id = victim}))); // a refusal of the warm-up's does not undo it
    Session session;
    session.HoldFirstBatch(2);
    const u32 warming = driver.Read(&Driver::compiles).front().id;
    CHECK_COMPILED(session, warming);
    driver.Release();
    session.Finish();
    CHECK_IS(Probe::Published(session.Cache()), 40);
    CHECK_IS(driver.Created(kPipeline), 41);
    CHECK_IS(driver.Destroyed(kPipeline), 1);
    CHECK_CLEAN();
}
void DrawOfAnotherKey() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    Session session;
    session.HoldFirstBatch(2);
    CHECK_COMPILED(session, 500);
    CHECK_IS(driver.Read(&Driver::held), 2);
    driver.Release();
    session.Finish();
    CHECK_IS(session.Counts().loaded, 40);
    CHECK_IS(Probe::Published(session.Cache()), 41);
    CHECK_IS(driver.Created(kPipeline), 41);
    CHECK_IS(driver.Live(kPipeline), 41);
    CHECK_REUSED(session, 500);
}
void HandlesCounted() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40), true);
    fs::copy_file(store.KeyFile({.id = 1}), store.File("g_copy.key"));
    {
        Session session;
        driver.compile = RefuseId(7);
        session.Start(4);
        session.Finish();
        CHECK_COMPILED(session, 600);
        CHECK_IS(session.Counts().read, 42);
        CHECK_IS(session.Counts().loaded, 40);
        CHECK_IS(Probe::Published(session.Cache()), 41);
        CHECK_IS(driver.Live(kPipeline), 41);
        CHECK_IS(driver.Created(kPipeline) - driver.Destroyed(kPipeline), 41);
    }
    CHECK_NOTHING_LEFT();
}
void RepeatedValidSessions() {
    const Store store;
    Fill(store, kRx580, Ids(1, 12), true);
    const auto before = Snapshot(store);
    for (int round = 0; round < 5; ++round) {
        Session session;
        session.Start();
        session.Finish();
        CHECK_IS(session.Counts().loaded, 13);
        CHECK_IS(session.Counts().rejected, 0);
        CHECK_REUSED(session, 1 + round);
    }
    CHECK(Snapshot(store) == before);
}
void RepeatedRefusedSessions() {
    const Store store;
    Fill(store, kRx580, Ids(1, 4));
    for (int round = 0; round < 3; ++round) {
        {
            Session session;
            driver.compile = [](const Compile& call) { return call.id == 2 && !call.on_test_thread ? Refuse(VK_ERROR_UNKNOWN) : Answer{}; };
            session.Start();
            session.Finish();
            CHECK_IS(session.Counts().read, 4);
            CHECK_IS(session.Counts().loaded, 3);
            CHECK_IS(session.Counts().failed, 1);
            CHECK(driver.Attempts(2) <= kMostAttempts);
            CHECK_COMPILED(session, 2); // the game's own is stored again
        }
        CHECK_IS(store.Count(".key"), 4);
        CHECK(fs::exists(store.KeyFile({.id = 2})));
    }
}
void NeighboursKept() {
    const Store store;
    Fill(store, kRx580, Ids(1, 12), true);
    auto expected = Snapshot(store);
    CHECK_IS(expected.erase(store.KeyFile({.id = 5}).filename().string()), 1);
    RefuseInWarmUp(5);
    CHECK(Snapshot(store) == expected);
}
void NineBuildsOn(const Gpu& gpu) {
    u32 builds = 0;
    for (const auto& [serial, version] : kNine) {
        const fixture::About about(std::string(serial) + " " + version);
        const Store store(serial, version);
        Everyday(store, gpu);
        const u32 stored = store.Count(".key");
        {
            Session session(gpu);
            driver.compile = [](const Compile& call) { return call.id == 3 && !call.on_test_thread ? Refuse(VK_ERROR_UNKNOWN) : Answer{}; };
            session.Start();
            session.Finish();
            CHECK_IS(session.Counts().read, stored);
            CHECK_IS(session.Counts().loaded, stored - 1);
            CHECK(WaitFor([&] { return !InPlace(store.KeyFile({.id = 3})); }, "the removal of the refused entry"));
            CHECK_COMPILED(session, 3);
        }
        CHECK_IS(store.Count(".key"), stored);
        CHECK_NOTHING_LEFT();
        ++builds;
    }
    CHECK_IS(builds, 9);
}
void NineBuildsRx580() { NineBuildsOn(kRx580); }
void NineBuildsRadeon() { NineBuildsOn(kRadeon5900HS); }
void NineBuildsIntel() { NineBuildsOn(kIntel); }

void ReverseOrder() {
    constexpr std::pair<const char*, void (*)()> affected[] = {
        {"102", ValidStoreDiscarded}, {"101", IncompatibleAccepted}, {"80", NineBuilds},     {"79", ConsecutiveSessions}, {"78", ValidEntriesKept},
        {"68", Intel},                {"62", AmdRx580},              {"61", AmdIntegrated},  {"55", IncompatibleState},   {"49", CompiledOnDemandLater},
        {"48", WarmUpEntryRejected},  {"46", RecoveryAlsoFails},     {"29", DrawDuringWarmUp}, {"18", StartAgainAfterFailure}};
    for (const auto& [number, scenario] : affected) {
        const fixture::About about(std::string("scenario ") + number);
        scenario();
    }
}
struct Outcome {
    u32 read, loaded, failed, published, compiles, keys;
    bool operator==(const Outcome&) const = default;
};
Outcome SameWork() {
    const Store store;
    Fill(store, kRx580, Ids(1, 12));
    Outcome outcome{};
    {
        Session session;
        driver.compile = RefuseId(4, VK_ERROR_INITIALIZATION_FAILED);
        session.Start(1);
        session.Finish();
        driver.compile = {};
        for (u32 id = 1; id <= 14; ++id) {
            CHECK(session.Draws(id));
        }
        outcome = {session.Counts().read, session.Counts().loaded, session.Counts().failed, u32(Probe::Published(session.Cache())), driver.Compiles(), 0};
    }
    outcome.keys = store.Count(".key");
    return outcome;
}
void NoEarlierState() {
    constexpr Outcome expected{12, 11, 1, 14, 16, 14}; // 13 tries of the warm-up's, then 4, 13 and 14 for the game
    for (const u64 pattern : {u64{0}, ~u64{0}, u64{0x00007ffb'00007ffb}, u64{0xA5A5A5A5'A5A5A5A5}}) {
        leftovers = pattern;
        const fixture::About about(fmt::format("stack memory of {:#018x}", pattern));
        const Outcome received = SameWork();
        CHECK_IS(received.read, expected.read);
        CHECK_IS(received.loaded, expected.loaded);
        CHECK_IS(received.failed, expected.failed);
        CHECK_IS(received.published, expected.published);
        CHECK_IS(received.compiles, expected.compiles);
        CHECK_IS(received.keys, expected.keys);
    }
}
void EndDuringRecovery() {
    const Store store;
    Fill(store, kRx580, Ids(1, 40));
    std::atomic<bool> recovering{false}, go_on{false}, ending{false}, ended{false};
    {
        Session session;
        driver.compile = [&](const Compile& call) {
            if (call.on_test_thread) {
                return Answer{};
            }
            if (call.attempt == 1) {
                return Refuse(VK_ERROR_UNKNOWN);
            }
            recovering = true;
            WaitFor([&] { return go_on.load(); }, "the retry to go on");
            return Answer{};
        };
        session.Start(4);
        REQUIRE(WaitFor([&] {
            session.Pump();
            return recovering.load();
        }, "a recovery to begin"));
        std::jthread leaving([&] {
            ending = true;
            session.End();
            ended = true;
        });
        CHECK(WaitFor([&] { return ending.load(); }, "the end to begin"));
        CHECK(!ended); // it waits for what is inside the driver
        go_on = true;
        leaving.join();
    }
    CHECK_NOTHING_LEFT();
    CHECK(!DriverActivity::warming_up);
    CHECK_IS(store.Count(".key"), 40); // every entry worked in the end or was not tried
    Session session;
    session.Start();
    session.Finish();
    CHECK_IS(session.Counts().loaded, 40);
}

using CloseWay = std::function<void(Storage::RequestQueue&)>;
struct Drained {
    size_t done = 0, undone = 0;
};
Drained CloseQueue(const CloseWay& close) {
    Storage::RequestQueue queue;
    Drained drained;
    queue.Open();
    for (int task = 0; task < 20; ++task) {
        REQUIRE(queue.Submit([&] { ++drained.done; }));
    }
    CHECK_IS(queue.Pending(), 20);
    close(queue);
    std::jthread worker([&] { drained.undone = queue.Run(); });
    worker.join();
    CHECK_IS(queue.Pending(), 0);
    CHECK(!queue.Submit([] {}));
    return drained;
}
void PendingWorkNamed() {
    const Store store;
    CHECK(!WaitFor([] { return false; }, "something that never comes", std::chrono::milliseconds(1)));
    CHECK(evidence.last_wait.find("waiting for something that never comes; 0 operations pending") != std::string::npos);
    const auto state = DescribeEvidence();
    for (const char* part : {"platform: ", "store: CUSA19610 01.00", "operations pending", "file errors", "gave up after 0.001 s"}) {
        CHECK(state.find(part) != std::string::npos);
    }
    const auto late = CloseQueue([](Storage::RequestQueue& queue) { queue.Close(std::chrono::milliseconds(0)); });
    CHECK_IS(late.done, 0);
    CHECK_IS(late.undone, 20); // and the renderer's log says how many
}

// ------------------------------------------ counterproofs: files and identity ---

using RemoveWay = std::function<std::error_code(const fs::path&)>;
Faults RemovalFaults(const RemoveWay& remove) {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key", blocked = folder.path() / "blocked.key";
    fixture::Write(file, "refused");
    fs::create_directories(blocked / "in the way");
    const OpenReader reader(file);
    Faults faults;
    if (remove(file) || fs::exists(file)) {
        faults.push_back("a refused entry stays");
    }
    if (!remove(blocked)) {
        faults.push_back("a failed removal is not reported");
    }
    if (remove(folder.path() / "never there.key")) {
        faults.push_back("an entry that was never there is an error");
    }
    return faults;
}
void RemovalIgnored() {
    CHECK_FAULTLESS(RemovalFaults(PipelineCacheFiles::RemoveFile));
    CHECK_NAMES(RemovalFaults([](const fs::path&) { return std::error_code{}; }), "a refused entry stays");
}
void OldWriteReturns() {
    CHECK_FAULTLESS(OrderFaults(SaveThenInvalidate));
    CHECK_NAMES(OrderFaults([](Storage::DataBase& db, const std::string& name, const Bytes& bytes) {
        db.Remove(Storage::BlobType::PipelineKey, name);
        db.Save(Storage::BlobType::PipelineKey, name, Bytes(bytes)); // made before the removal, queued after it
    }), "an invalidated entry is back");
}
// The bytes a copy carried while the last four had no name.
void CopyWithoutTheEnd(std::byte* memory, const GraphicsPipelineKey& key) { std::memcpy(memory, &key, offsetof(GraphicsPipelineKey, reserved_end)); }
void PublishedTwice() {
    CHECK_FAULTLESS(CopyFaults(CopyLikeTheRenderer));
    CHECK_NAMES(CopyFaults(CopyWithoutTheEnd), "one pipeline is published more than once");
}
void KeyChangedAfterStorage() {
    CHECK_FAULTLESS(RoundTripFaults(StoreAndRestore));
    CHECK_NAMES(RoundTripFaults([](const GraphicsPipelineKey& key) {
        auto back = StoreAndRestore(key);
        back.reserved_end = 0x00007ffb;
        return back;
    }), "the key is another one after it was stored");
}
struct Identity {
    std::function<bool(const GraphicsPipelineKey&, const GraphicsPipelineKey&)> equal;
    std::function<size_t(const GraphicsPipelineKey&)> hash;
};
Faults IdentityFaults(const Identity& identity) {
    const auto base = Key(1);
    Faults faults;
    for (const Field& field : kFields) {
        auto changed = base;
        field.change(changed);
        if (identity.equal(base, changed) || identity.hash(base) == identity.hash(changed)) {
            faults.push_back(std::string(field.name) + " does not tell pipelines apart");
        }
    }
    return faults;
}
void FieldLeftOut() {
    CHECK_FAULTLESS(IdentityFaults({std::equal_to<GraphicsPipelineKey>{}, HashOf}));
    const auto without = [](GraphicsPipelineKey key) {
        key.mrt_mask = 0;
        return key;
    };
    const auto faults = IdentityFaults({[=](const auto& left, const auto& right) { return without(left) == without(right); }, [=](const auto& key) { return HashOf(without(key)); }});
    CHECK_NAMES(faults, "mrt_mask does not tell pipelines apart");
    CHECK_IS(faults.size(), 1);
}
Faults HandleFaults(const std::function<void(Session&)>& defect) {
    const Store store;
    {
        Session session;
        CHECK_COMPILED(session, 1);
        defect(session);
    }
    return driver.Live(kPipeline) || driver.Created(kPipeline) != driver.Destroyed(kPipeline) ? Faults{"a pipeline is never destroyed"} : Faults{};
}
void HandleLeaked() {
    CHECK_FAULTLESS(HandleFaults([](Session&) {}));
    CHECK_NAMES(HandleFaults([](Session& session) { CreateRaw(session, 2, {}); }), "a pipeline is never destroyed");
}
void QueueNotProcessed() {
    const auto faults = [](const CloseWay& close) { return CloseQueue(close).done == 20 ? Faults{} : Faults{"a pending write is lost"}; };
    CHECK_FAULTLESS(faults([](Storage::RequestQueue& queue) { queue.Close(std::chrono::seconds(60)); }));
    CHECK_NAMES(faults([](Storage::RequestQueue& queue) { queue.Close(std::chrono::milliseconds(0)); }), "a pending write is lost");
}
Faults ReuseFaults(const std::function<void()>& between, const DrawWay& draw) {
    const Store store;
    Fill(store, kRx580, Ids(1, 8));
    between();
    Session session;
    session.Start();
    session.ReadAll();
    if (session.Counts().total) {
        session.Finish();
    }
    Faults faults;
    if (session.Counts().loaded != 8) {
        faults.push_back("a valid store is not used");
    }
    const u32 before = driver.Compiles();
    std::vector<vk::Pipeline> drawn;
    for (u32 id = 1; id <= 8; ++id) {
        drawn.push_back(draw(session, id));
    }
    if (driver.Compiles() != before) {
        faults.push_back("a stored pipeline is compiled again");
    }
    return faults;
}
void ValidStoreIgnored() {
    CHECK_FAULTLESS(ReuseFaults([] {}, DrawLikeTheRenderer));
    CHECK_NAMES(ReuseFaults([] {
        auto& db = Storage::DataBase::Instance();
        db.Open();
        db.Clear();
        db.Close();
    }, DrawLikeTheRenderer), "a valid store is not used");
}
void CompiledAgain() {
    CHECK_FAULTLESS(ReuseFaults([] {}, DrawLikeTheRenderer));
    const auto faults = ReuseFaults([] {}, [](Session& session, u32 id) { return CreateRaw(session, id, {}).second; });
    CHECK_NAMES(faults, "a stored pipeline is compiled again");
    CHECK_IS(faults.size(), 1);
}
using WriteWay = std::function<std::error_code(const fs::path&, const Bytes&)>;
Faults WriteFaults(const WriteWay& write) {
    const fixture::TempFolder folder;
    const auto file = folder.path() / "entry.key";
    Faults faults;
    if (write(file, Payload(100, 1)) || Contents(file) != Payload(100, 1)) {
        faults.push_back("a write that works is reported as failed");
    }
    std::error_code error;
    {
        const Obstacle obstacle(file);
        error = write(file, Payload(30000, 2));
    }
    if (!error && Contents(file) != Payload(30000, 2)) {
        faults.push_back("a failed write is reported as done");
    }
    return faults;
}
void FileResultIgnored() {
    CHECK_FAULTLESS(WriteFaults([](const fs::path& file, const Bytes& bytes) { return PipelineCacheFiles::WriteFileAtomically(file, bytes); }));
    CHECK_NAMES(WriteFaults([](const fs::path& file, const Bytes& bytes) {
        (void)PipelineCacheFiles::WriteFileAtomically(file, bytes);
        return std::error_code{};
    }), "a failed write is reported as done");
}

// An entry as an earlier version could leave it: leftovers in the bytes that had no name, and a file name made from them.
fs::path StoreWithLeftovers(const Store& store, u32 id) {
    const auto file = store.KeyFile({.id = id});
    auto bytes = Contents(file);
    REQUIRE(PipelineCachePolicy::Unseal(bytes) == PipelineCachePolicy::BlobState::Intact);
    auto key = Key(id);
    key.reserved_samples = 0x7ffb;
    key.reserved_depth = 0x123;
    key.reserved_primitive = 0x45;
    key.reserved_end = 0x00007ffb;
    REQUIRE(bytes.size() > 2 * sizeof(u32) + sizeof(key));
    std::memcpy(bytes.data() + 2 * sizeof(u32), &key, sizeof(key)); // after the version and the kind
    PipelineCachePolicy::Seal(bytes);
    const auto named = store.File(fmt::format("g_{:#018x}.key", HashOf(key)));
    fs::remove(file);
    fixture::Write(named, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    return named;
}
void LeftoversOfEarlierVersions() {
    const Store store;
    Fill(store, kRx580, Ids(1, 4));
    const auto named = StoreWithLeftovers(store, 2);
    {
        Session session;
        session.Start();
        session.Finish();
        CHECK_IS(session.Counts().loaded, 4);
        CHECK_REUSED(session, 2);
    }
    CHECK(fs::exists(named));
    RefuseInWarmUp(2);
    CHECK(!fs::exists(named)); // the file it came from, whatever its name
    CHECK_IS(store.Count(".key"), 3);
}

// ------------------------------------------------------------- long paths ---

using PathWay = std::function<fs::path(const fs::path&)>;
using PathText = fs::path::string_type;

fs::path Preferred(fs::path path) { return path.make_preferred(); }
// What the cache has to use for the plain absolute path `plain`.
fs::path SystemForm(const fs::path& plain) {
#ifdef _WIN32
    return fs::path(PathText(LR"(\\?\)") + Preferred(plain).native());
#else
    return plain;
#endif
}
// A file below `folder` whose path has exactly `length` units.
fs::path OfLength(const fs::path& folder, size_t length, const fs::path& first = {}) {
    fs::path path = Preferred(folder);
    if (!first.empty()) {
        path /= first; // an empty part would leave a separator at the end
    }
    while (path.native().size() + 107 < length) {
        path /= std::string(100, 'a');
    }
    REQUIRE(path.native().size() + 2 < length);
    path /= std::string(length - path.native().size() - 1, 'b');
    CHECK_IS(path.native().size(), length);
    return path;
}
// The store's own operations on one file, and what the system then holds.
void UseFile(const fs::path& plain) {
    const auto file = PipelineCacheFiles::LongPath(plain);
    CHECK_SAME_PATH(file, SystemForm(plain));
    CHECK_SAME_PATH(PipelineCacheFiles::LongPath(file), file);
    fs::create_directories(PipelineCacheFiles::LongPath(plain.parent_path()));
    Bytes back;
    CHECK_IS(PipelineCacheFiles::WriteFileAtomically(file, Payload(500, 3)).value(), 0);
    CHECK_IS(PipelineCacheFiles::ReadWholeFile(file, back).value(), 0);
    CHECK(back == Payload(500, 3));
    CHECK_IS(PipelineCacheFiles::WriteFileAtomically(file, Payload(900, 4)).value(), 0);
    CHECK_IS(PipelineCacheFiles::ReadWholeFile(SystemForm(plain), back).value(), 0);
    CHECK(back == Payload(900, 4));
    CHECK(fs::equivalent(file, SystemForm(plain)));
    CHECK_IS(std::distance(fs::directory_iterator(file.parent_path()), fs::directory_iterator()), 1);
    CHECK_IS(PipelineCacheFiles::RemoveFile(file).value(), 0);
    CHECK(!fs::exists(SystemForm(plain)));
}
void UseLength(size_t length) {
    const fixture::TempFolder folder;
    REQUIRE(folder.path().native().size() < 150);
    UseFile(OfLength(folder.path(), length));
}
void ShortAbsolutePath() {
    const fixture::TempFolder folder;
    UseFile(Preferred(folder.path()) / "entry.key");
}
void Path259() { UseLength(259); }
void Path260() { UseLength(260); }
void Path261() { UseLength(261); }
void Path320() { UseLength(320); }
// Taken literally: an extended path is not normalised.
void AlreadyExtended() {
#ifdef _WIN32
    for (const wchar_t* path : {LR"(\\?\C:\folder\file)", LR"(\\?\C:\folder\.\x\..\file)", LR"(\\?\UNC\server\share\folder\file)", LR"(\\.\pipe\name)"}) {
        CHECK_SAME_PATH(PipelineCacheFiles::LongPath(path), fs::path(path));
    }
    CHECK_SAME_PATH(PipelineCacheFiles::LongPath(LR"(\\?\C:\folder/file)"), fs::path(LR"(\\?\C:\folder\file)"));
#else
    for (const char* path : {"/folder/file", "/folder/./x/../file", "relative/file"}) {
        CHECK_SAME_PATH(PipelineCacheFiles::LongPath(path), fs::path(path));
    }
#endif
}
void LongPathIdempotent() {
    const fixture::TempFolder folder;
    for (const auto& plain : {Preferred(folder.path()) / "entry.key", OfLength(folder.path(), 400), folder.path() / "a" / "." / "b" / ".." / "entry.key",
                              fs::path("relative") / "entry.key"}) {
        const auto once = PipelineCacheFiles::LongPath(plain);
        CHECK_SAME_PATH(PipelineCacheFiles::LongPath(once), once);
        CHECK_SAME_PATH(PipelineCacheFiles::LongPath(PipelineCacheFiles::LongPath(once)), once);
    }
}
void LongUnicodePath() {
    const fixture::TempFolder folder;
    UseFile(OfLength(folder.path(), 320, fs::path(u8"pasta do jogador") / fs::path(u8"configura\u00e7\u00f5es \u65e5\u672c\u8a9e")));
}
// Text only: no server is contacted.
void NetworkPaths() {
#ifdef _WIN32
    const fs::path plain = LR"(\\server\share\folder\file)", extended = LR"(\\?\UNC\server\share\folder\file)";
    CHECK_SAME_PATH(PipelineCacheFiles::LongPath(plain), extended);
    CHECK_SAME_PATH(PipelineCacheFiles::LongPath(extended), extended);
    CHECK_SAME_PATH(PipelineCacheFiles::LongPath(PipelineCacheFiles::LongPath(plain)), extended);
#else
    const fs::path plain = "//server/share/folder/file";
    CHECK_SAME_PATH(PipelineCacheFiles::LongPath(plain), plain);
#endif
}
void LongFileOperations() {
    UseLength(300);
    UseLength(600);
}
fs::path LongFolderName() {
    const fixture::TempFolder probe;
    REQUIRE(probe.path().native().size() + 4 < 130);
    return fs::path(std::string(100, 'a')) / std::string(236 - probe.path().native().size() - 4 - 101, 'b');
}
// The user folder arrives already extended: what was stored is found again, pipeline binaries too.
void ExtendedCacheFolder() {
    StoreWorksIn(LongFolderName(), true);
    StoreWorksIn("short", true);
}

Faults PathFaults(const PathWay& way) {
    const fixture::TempFolder folder;
    const auto plain = OfLength(folder.path(), 300);
    const auto expected = SystemForm(plain);
    const auto result = way(plain);
    const fs::path::value_type separator = fs::path::preferred_separator;
    const auto separators = [&](const fs::path& path) { return std::ranges::count(path.native(), separator); };
    Faults faults;
    if (result.native() != expected.native()) {
        faults.push_back("not the form the system needs");
    }
    if (separators(result) != separators(expected)) {
        faults.push_back("a separator is lost or added");
    }
    if (way(result).native() != result.native()) {
        faults.push_back("applying it again changes the path");
    }
    fs::create_directories(PipelineCacheFiles::LongPath(plain.parent_path()));
    Bytes back;
    const bool written = !PipelineCacheFiles::WriteFileAtomically(result, Payload(100, 1));
    if (!written || PipelineCacheFiles::ReadWholeFile(expected, back) || back != Payload(100, 1)) {
        faults.push_back("another file is named, or none");
    }
    return faults;
}
fs::path LikeTheRenderer(const fs::path& path) { return PipelineCacheFiles::LongPath(path); }
void PrefixTwice() {
    CHECK_FAULTLESS(PathFaults(LikeTheRenderer));
    CHECK_NAMES(PathFaults([](const fs::path& path) { return fs::path(fs::path(R"(\\?\)").native() + LikeTheRenderer(path).native()); }),
                "not the form the system needs");
}
void PrefixLeftOut() {
    CHECK_FAULTLESS(PathFaults(LikeTheRenderer));
    const auto faults = PathFaults([](const fs::path& path) { return path; });
#ifdef _WIN32
    CHECK_NAMES(faults, "not the form the system needs");
#else
    CHECK_FAULTLESS(faults); // no prefix exists here: the plain path is the right one
#endif
}
void AnotherFileNamed() {
    CHECK_FAULTLESS(PathFaults(LikeTheRenderer));
    CHECK_NAMES(PathFaults([](const fs::path& path) {
        const auto text = LikeTheRenderer(path).native();
        return fs::path(text.substr(0, text.size() - 1));
    }), "another file is named, or none");
}
void SeparatorLost() {
    CHECK_FAULTLESS(PathFaults(LikeTheRenderer));
    CHECK_NAMES(PathFaults([](const fs::path& path) {
        auto text = LikeTheRenderer(path).native();
        const auto drive = text.find(fs::path(":").native()[0]);
        text.erase(drive == PathText::npos ? text.rfind(fs::path::preferred_separator) : drive + 1, 1);
        return fs::path(text);
    }), "a separator is lost or added");
}
using CountWay = std::function<u32(u32 total, u32 before)>;
Faults AttributionFaults(const CountWay& count) {
    const Store store;
    fs::create_directories(store.File("g_blocked.key") / "in the way");
    Session session;
    session.Start();
    const auto fail = [&] {
        const u32 before = Storage::DataBase::GetFileErrors().count;
        Storage::DataBase::Instance().Remove(Storage::BlobType::PipelineKey, "g_blocked");
        REQUIRE(WaitFor([&] { return Storage::DataBase::GetFileErrors().count > before; }, "the failed removal"));
    };
    fail(); // an earlier scenario's
    const u32 before = Storage::DataBase::GetFileErrors().count;
    Faults faults;
    if (count(Storage::DataBase::GetFileErrors().count, before)) {
        faults.push_back("an earlier error is counted");
    }
    fail();
    if (count(Storage::DataBase::GetFileErrors().count, before) != 1) {
        faults.push_back("this scenario's errors are not counted");
    }
    return faults;
}
void EarlierErrorsBlamed() {
    CHECK_FAULTLESS(AttributionFaults(ErrorsSince));
    CHECK_NAMES(AttributionFaults([](u32 total, u32) { return total; }), "an earlier error is counted");
}

constexpr Scenario kScenarios[] = {
    {1, "an empty cache store", Evident<EmptyStore>},
    {2, "a valid cache store", Evident<ValidStore>},
    {3, "a populated cache store", Evident<PopulatedStore>},
    {4, "every worker cache is seeded", Evident<SeedSuccess>},
    {5, "the first worker's seed fails", Evident<FirstWorkerFails>},
    {6, "the last worker's seed fails", Evident<LastWorkerFails>},
    {7, "a middle worker's seed fails", Evident<MiddleWorkerFails>},
    {8, "every worker's seed fails", Evident<EveryWorkerFails>},
    {9, "the main cache is kept", Evident<MainCacheKept>},
    {10, "a worker left without a cache", Evident<WorkerWithoutCache>},
    {11, "asynchronous compilation off: no seed, no merge (13S-M9BG2T)", Evident<NoMergeWithoutAsync>},
    {12, "asynchronous compilation: seed, compile, merge", Evident<WithAsync>},
    {13, "the seed runs only once", Evident<SeedOnlyOnce>},
    {14, "a failed seed is not repeated", Evident<NoRepeatedSeed>},
    {15, "the final merge waits for the jobs", Evident<FinalMergeAfterJobs>},
    {16, "exit during the warm-up", Evident<ExitDuringWarmUp>},
    {17, "exit after a partial failure", Evident<ExitAfterPartialFailure>},
    {18, "a new session after a failure", Evident<StartAgainAfterFailure>},
    {19, "destruction order", Evident<DestructionOrder>},
    {20, "no invalid cache is used", Evident<NoInvalidCachePublished>},
    {21, "warm-up with one thread", Evident<OneThread>},
    {22, "warm-up with two threads", Evident<TwoThreads>},
    {23, "warm-up with six threads", Evident<SixThreads>},
    {24, "the first batch of 32", Evident<FirstBatchOf32>},
    {25, "216 entries in the state of 13S-M9BG2T", Evident<Reported216>},
    {26, "234 entries in the state of 13S-LG67LF, with ErrorUnknown", Evident<Reported234>},
    {27, "simultaneous creations", Evident<SimultaneousCreations>},
    {28, "a merge while jobs run", Evident<MergeDuringJobs>},
    {29, "a draw during the warm-up", Evident<DrawDuringWarmUp>},
    {30, "exit with results nobody took", Evident<ExitWithUntakenResults>},
    {31, "a warm-up thread's pipeline fails", Evident<WorkerFailure>},
    {32, "simultaneous starts, then one at a time", Evident<SimultaneousStart>},
    {33, "reads during writes", Evident<ReadsDuringWrites>},
    {34, "reverse completion order", Evident<ReverseCompletion>},
    {35, "no deadlock between a draw and the warm-up", Evident<NoDeadlock>},
    {36, "no use of destroyed objects", Evident<NoUseAfterFree>},
    {37, "no double destruction", Evident<NoDoubleDestruction>},
    {38, "consistent state after a failure", Evident<ConsistentAfterFailure>},
    {39, "a normal pipeline", Evident<NormalPipeline>},
    {40, "ErrorUnknown", Evident<ErrorUnknown>},
    {41, "a failure in the warm-up", Evident<WarmUpFailureIsNotFatal>},
    {42, "a failure on the first draw", Evident<FirstDrawFailure>},
    {43, "a failure with the cache", Evident<FailureWithCache>},
    {44, "recovery without the cache", Evident<RecoveryWithoutCache>},
    {45, "a recovery that works", Evident<RecoverySucceeds>},
    {46, "a recovery that fails too", Evident<RecoveryAlsoFails>},
    {47, "a mandatory pipeline that stays impossible", Evident<MandatoryPipelineImpossible>},
    {48, "a rejected warm-up entry", Evident<WarmUpEntryRejected>},
    {49, "the same pipeline compiled on demand", Evident<CompiledOnDemandLater>},
    {50, "success with a null handle", Evident<SuccessWithNullHandle>},
    {51, "an invalid pipeline is not published", Evident<InvalidPipelineNotPublished>},
    {52, "a duplicate entry", Evident<DuplicateEntry>},
    {53, "a layout that fails", Evident<LayoutFailure>},
    {54, "an invalid shader", Evident<InvalidShader>},
    {55, "a stored state that does not fit", Evident<IncompatibleState>},
    {56, "device lost", Evident<DeviceLost>},
    {57, "out of device memory", Evident<OutOfDeviceMemory>},
    {58, "out of host memory", Evident<OutOfHostMemory>},
    {59, "no endless retry", Evident<NoEndlessRetry>},
    {60, "no draw is dropped silently", Evident<NoDrawDropped>},
    {61, "simulated integrated Radeon (Ryzen 9 5900HS)", Evident<AmdIntegrated>},
    {62, "simulated RX 580 2048SP", Evident<AmdRx580>},
    {63, "without maintenance5", Evident<WithoutMaintenance5>},
    {64, "without dynamic vertex input", Evident<StaticVertexInputs>},
    {65, "without pipeline binaries", Evident<BinariesUnavailable>},
    {66, "with pipeline binaries", Evident<BinariesAvailable>},
    {67, "simulated NVIDIA", Evident<Nvidia>},
    {68, "simulated Intel", Evident<Intel>},
    {69, "simulated Mesa", Evident<Mesa>},
    {70, "simulated Steam Deck", Evident<SteamDeck>},
    {71, "a store from another GPU", Evident<StoreOfAnotherGpu>},
    {72, "a store from another driver", Evident<StoreOfAnotherDriver>},
    {73, "cut files", Evident<CutFiles>},
    {74, "corrupt files", Evident<CorruptFiles>},
    {75, "files of 0.1.0 and of another version", Evident<OldFormat>},
    {76, "files that cannot be read", Evident<ReadFailure>},
    {77, "files that cannot be written", Evident<WriteFailure>},
    {78, "valid entries are kept", Evident<ValidEntriesKept>},
    {79, "consecutive sessions", Evident<ConsecutiveSessions>},
    {80, "the nine supported builds", Evident<NineBuilds>},
    {81, "the VkResult in the log", Evident<ResultInLog>},
    {82, "the worker in the log", Evident<WorkerInLog>},
    {83, "the pipeline's origin in the log", Evident<OriginInLog>},
    {84, "the pipeline's key in the log", Evident<KeyInLog>},
    {85, "shaders, state and device in the log", Evident<ShadersInLog>},
    {86, "the warm-up's state in the log", Evident<WarmUpStateInLog>},
    {87, "the recovery's outcome in the log", Evident<RecoveryInLog>},
    {88, "no flood of lines", Evident<NoFlood>},
    {89, "the last words before a failure are kept", Evident<LastWordKept>},
    {90, "a sanitized bug report keeps the diagnostics", Evident<SanitizedReport>},
    {91, "counterproof: the fatal assertion is back", Evident<FatalAssertReturns>},
    {92, "counterproof: a merge failure is ignored", Evident<MergeFailureIgnored>},
    {93, "counterproof: an invalid cache is used", Evident<InvalidCachePublished>},
    {94, "counterproof: use after destruction", Evident<UseAfterDestruction>},
    {95, "counterproof: double destruction", Evident<DoubleDestruction>},
    {96, "counterproof: endless retry", Evident<EndlessRetry>},
    {97, "counterproof: retry after device lost", Evident<LostDeviceRetried>},
    {98, "counterproof: a null pipeline is published", Evident<NullPipelinePublished>},
    {99, "counterproof: the creation result is ignored", Evident<CreationResultIgnored>},
    {100, "counterproof: a mandatory draw fails silently", Evident<SilentDrawFailure>},
    {101, "counterproof: an incompatible entry is accepted", Evident<IncompatibleAccepted>},
    {102, "counterproof: a valid store is discarded", Evident<ValidStoreDiscarded>},
    {103, "counterproof: synchronization is lost", Evident<SynchronizationLost>},
    {104, "counterproof: the VkResult is lost", Evident<ResultLost>},
    {105, "counterproof: a recovery is reported that did not happen", Evident<FalseRecovery>},
    {106, "a refused entry is removed after its readers closed", Evident<RemovedAfterReaders>},
    {107, "a refused entry is removed while a reader has it open", Evident<RemovedWithReader>},
    {108, "an invalid entry does not come back in later sessions", Evident<InvalidEntryStaysAway>},
    {109, "a write queued before an invalidation", Evident<LateWrite>},
    {110, "the end with writes still queued", Evident<EndWithPendingWrites>},
    {111, "a new session right after an end", Evident<SessionAfterEnd>},
    {112, "an existing file is replaced", Evident<ReplaceExistingFile>},
    {113, "a failed replacement keeps the valid file", Evident<FailedReplacementKeepsFile>},
    {114, "reads while a file is published", Evident<ReadsDuringPublication>},
    {115, "several writers of one key", Evident<WritersOfOneKey>},
    {116, "a real file failure and its diagnostics", Evident<FileFailureReported>},
    {117, "folders with spaces and Unicode", Evident<SpacesAndUnicode>},
    {118, "long paths", Evident<LongPaths>},
    {119, "each store has its own folder", Evident<IndependentFolders>},
    {120, "the same pipeline is reused after a restart", Evident<ReusedAfterRestart>},
    {121, "a key before and after it is stored", Evident<IdentityAfterStorage>},
    {122, "a key copied into used memory", Evident<CopiesInUsedMemory>},
    {123, "restored vertex inputs", Evident<RestoredVertexInputs>},
    {124, "pipelines with dynamic vertex input", Evident<DynamicVertexInputs>},
    {125, "pipelines without dynamic vertex input", Evident<NoDynamicVertexInputs>},
    {126, "the first draws after the warm-up compile nothing", Evident<FirstDrawAfterWarmUp>},
    {127, "an unseen pipeline is compiled once", Evident<UnseenCompiledOnce>},
    {128, "a draw of the key the warm-up is building", Evident<DrawOfAWarmingKey>},
    {129, "a draw of another key during the warm-up", Evident<DrawOfAnotherKey>},
    {130, "pipelines published and destroyed are counted", Evident<HandlesCounted>},
    {131, "repeated sessions on a valid store", Evident<RepeatedValidSessions>},
    {132, "repeated sessions with a refused entry", Evident<RepeatedRefusedSessions>},
    {133, "an invalidation leaves its neighbours alone", Evident<NeighboursKept>},
    {134, "the nine builds on the simulated RX 580", Evident<NineBuildsRx580>},
    {135, "the nine builds on the simulated integrated Radeon", Evident<NineBuildsRadeon>},
    {136, "the nine builds on the simulated Intel", Evident<NineBuildsIntel>},
    {137, "the scenarios of run_036 in reverse order", Evident<ReverseOrder>},
    {138, "the same outcome whatever memory held before", Evident<NoEarlierState>},
    {139, "the end during a recovery", Evident<EndDuringRecovery>},
    {140, "waits given up and pending work are named", Evident<PendingWorkNamed>},
    {141, "counterproof: a removal is ignored", Evident<RemovalIgnored>},
    {142, "counterproof: an old write brings an entry back", Evident<OldWriteReturns>},
    {143, "counterproof: a pipeline is published twice", Evident<PublishedTwice>},
    {144, "counterproof: a key changes after it was stored", Evident<KeyChangedAfterStorage>},
    {145, "counterproof: a field is left out of the identity", Evident<FieldLeftOut>},
    {146, "counterproof: a pipeline is not destroyed", Evident<HandleLeaked>},
    {147, "counterproof: the end does not process the queue", Evident<QueueNotProcessed>},
    {148, "counterproof: a valid store is ignored", Evident<ValidStoreIgnored>},
    {149, "counterproof: a stored pipeline is compiled again", Evident<CompiledAgain>},
    {150, "counterproof: the result of a file operation is ignored", Evident<FileResultIgnored>},
    {151, "entries stored with leftovers by an earlier version", Evident<LeftoversOfEarlierVersions>},
    {152, "a short absolute path", Evident<ShortAbsolutePath>},
    {153, "a path of 259 units", Evident<Path259>},
    {154, "a path of 260 units", Evident<Path260>},
    {155, "a path of 261 units", Evident<Path261>},
    {156, "a path of 320 units", Evident<Path320>},
    {157, "a path that is already extended", Evident<AlreadyExtended>},
    {158, "applying the long form again changes nothing", Evident<LongPathIdempotent>},
    {159, "a long path with Unicode and spaces", Evident<LongUnicodePath>},
    {160, "network paths, without a network", Evident<NetworkPaths>},
    {161, "files in long paths are written, read, replaced and removed", Evident<LongFileOperations>},
    {162, "a cache folder given in extended form is used again", Evident<ExtendedCacheFolder>},
    {163, "counterproof: the prefix is added twice", Evident<PrefixTwice>},
    {164, "counterproof: the needed prefix is left out", Evident<PrefixLeftOut>},
    {165, "counterproof: another file is named", Evident<AnotherFileNamed>},
    {166, "counterproof: a separator is lost in the extended form", Evident<SeparatorLost>},
    {167, "counterproof: an earlier error is blamed on this scenario", Evident<EarlierErrorsBlamed>},
    {168, "a refused replacement is still written", Evident<RefusedReplacementWritten>},
    {169, "a replacement refused for good keeps the valid file", Evident<RefusedForGoodKeepsFile>},
    {170, "reads while replacements are refused", Evident<ReadersDuringRefusals>},
    {171, "counterproof: a refused replacement loses the entry", Evident<RefusalLosesTheEntry>},
    {172, "a reader waits only for the replacement of its own file", Evident<OnlyItsReadersWait>},
};

} // namespace

int main(int argc, char** argv) {
    Vulkan::vulkan_entry_point = &GetInstanceProc;
    const int code = fixture::RunAnnounced<kScenarios>("bugreports01", argc, argv);
    std::fflush(stdout);
    std::_Exit(code); // the warm-up leaves its idle threads parked
}
