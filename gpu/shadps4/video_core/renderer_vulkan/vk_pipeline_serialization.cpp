// SPDX-FileCopyrightText: Copyright 2025-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <unordered_map>
#include <limits>
#include <map>
#include "common/hash.h"
#include "common/serdes.h"
#include "common/scope_exit.h"
#include "video_core/renderer_vulkan/vk_pipeline_serialization.h"
#include "common/thread.h"
#include "tsr_overlay.h"
#include "core/emulator_settings.h"
#include "shader_recompiler/frontend/fetch_shader.h"
#include "shader_recompiler/info.h"
#include "video_core/cache_files.h"
#include "video_core/cache_storage.h"
#include "video_core/pipeline_cache_policy.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/vk_warmup_inbox.h"

namespace Serialization {
/* You should increment versions below once corresponding serialization scheme is changed. */
static constexpr u32 ShaderBinaryVersion = 7u; // tsr: interpolated integer fix (Pascal)
static constexpr u32 ShaderMetaVersion = 8u; // tsr: VsAttribSpecialization::num_conversion
static constexpr u32 ShaderMetaVersionWithoutConversions = 7u; // otherwise the same
static constexpr u32 PipelineKeyVersion = 5u; // tsr: Info layout (ImageResource::needs_native)
static constexpr size_t MaxStoredPermutations = 4096; // tsr: bounds what a damaged index can allocate
} // namespace Serialization

namespace Vulkan {

namespace PipelineBinaryCache {
bool ValidKey(const Key& key) {
    return !key.empty() && key.size() <= VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR;
}
std::vector<u8> Encode(const Key& global, const Key& pipeline, u64 graphics_hash,
                       const std::vector<Binary>& binaries) {
    if (!ValidKey(global) || !ValidKey(pipeline) || binaries.empty() ||
        binaries.size() > MaxBinaries) {
        return {};
    }
    std::vector<u8> bytes;
    const auto append = [&](const auto& value) {
        const auto* p = reinterpret_cast<const u8*>(&value);
        bytes.insert(bytes.end(), p, p + sizeof(value));
    };
    const auto blob = [&](const auto& data) {
        append(u32(data.size()));
        bytes.insert(bytes.end(), data.begin(), data.end());
    };
    append(u32{0x31425047}); // GPB1, little-endian Windows/Linux cache format.
    append(u32{1});
    append(graphics_hash);
    blob(global);
    blob(pipeline);
    append(u32(binaries.size()));
    for (const auto& binary : binaries) {
        if (!ValidKey(binary.key) || binary.data.empty() || binary.data.size() > MaxFileSize ||
            bytes.size() + binary.key.size() + binary.data.size() + 16 > MaxFileSize) {
            return {};
        }
        blob(binary.key);
        blob(binary.data);
    }
    append(u64{XXH3_64bits(bytes.data(), bytes.size())});
    return bytes;
}
std::optional<std::vector<Binary>> Decode(std::span<const u8> bytes, const Key& global,
                                          const Key& pipeline, u64 graphics_hash) {
    if (bytes.size() < 8 || bytes.size() > MaxFileSize || !ValidKey(global) ||
        !ValidKey(pipeline)) {
        return std::nullopt;
    }
    u64 checksum;
    std::memcpy(&checksum, bytes.data() + bytes.size() - 8, 8);
    bytes = bytes.first(bytes.size() - 8);
    if (checksum != XXH3_64bits(bytes.data(), bytes.size())) {
        return std::nullopt;
    }
    size_t offset = 0;
    const auto read = [&](auto& value) {
        if (sizeof(value) > bytes.size() - offset) {
            return false;
        }
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        offset += sizeof(value);
        return true;
    };
    const auto blob = [&](auto& data, size_t limit) {
        u32 size;
        if (!read(size) || !size || size > limit || size > bytes.size() - offset) {
            return false;
        }
        data.assign(bytes.begin() + offset, bytes.begin() + offset + size);
        offset += size;
        return true;
    };
    u32 magic, version, count;
    u64 stored_hash;
    Key stored_global, stored_pipeline;
    if (!read(magic) || magic != 0x31425047 || !read(version) || version != 1 ||
        !read(stored_hash) || stored_hash != graphics_hash || !blob(stored_global, 32) ||
        stored_global != global || !blob(stored_pipeline, 32) || stored_pipeline != pipeline ||
        !read(count) || !count || count > MaxBinaries) {
        return std::nullopt;
    }
    std::vector<Binary> binaries(count);
    for (auto& binary : binaries) {
        if (!blob(binary.key, 32) || !blob(binary.data, MaxFileSize)) {
            return std::nullopt;
        }
    }
    return offset == bytes.size() ? std::optional{std::move(binaries)} : std::nullopt;
}
bool Save(const std::filesystem::path& file, std::span<const u8> bytes) {
    if (bytes.empty() || bytes.size() > MaxFileSize) {
        return false;
    }
    const auto target = PipelineCacheFiles::LongPath(file);
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    // The thread that draws may be the caller: it does not wait for a file held by another program.
    return !error && !PipelineCacheFiles::WriteFileAtomically(target, bytes, std::chrono::milliseconds::zero());
}
std::optional<std::vector<Binary>> Load(const std::filesystem::path& file, const Key& global,
                                        const Key& pipeline, u64 graphics_hash) {
    std::vector<u8> bytes;
    if (PipelineCacheFiles::ReadWholeFile(PipelineCacheFiles::LongPath(file), bytes) || bytes.empty() ||
        bytes.size() > MaxFileSize) {
        return std::nullopt;
    }
    return Decode(bytes, global, pipeline, graphics_hash);
}
} // namespace PipelineBinaryCache

namespace {
std::atomic<u64> binary_hits{}, binary_misses{}, binary_rejected{}, binary_saved{}, binary_errors{};
std::atomic<u64> binary_restore_ns{}, binary_compile_ns{};
std::atomic<u64> binary_restore_calls{}, binary_compile_calls{};
std::atomic<u64> binary_key_ns{}, binary_load_ns{}, binary_handles_ns{};
u64 ElapsedNs(std::chrono::steady_clock::time_point started) {
    return u64(std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::steady_clock::now() - started).count());
}
PipelineBinaryCache::Key BinaryKey(const vk::PipelineBinaryKeyKHR& key) {
    if (!key.keySize || key.keySize > VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR) {
        return {};
    }
    return {key.key.begin(), key.key.begin() + key.keySize};
}

std::optional<std::vector<PipelineBinaryCache::Binary>> LoadLegacyBinary(
    const std::filesystem::path& directory, const std::string& name,
    const PipelineBinaryCache::Key& global, const PipelineBinaryCache::Key& pipeline) {
    using Index = std::unordered_multimap<std::string, std::pair<std::filesystem::path, u64>>;
    static std::mutex mutex;
    static std::map<std::filesystem::path, Index> indexes;
    std::vector<std::pair<std::filesystem::path, u64>> candidates;
    {
        std::scoped_lock lock{mutex};
        auto [it, inserted] = indexes.try_emplace(directory);
        if (inserted) {
            std::error_code error;
            for (std::filesystem::directory_iterator files(directory, error), end;
                 !error && files != end; files.increment(error)) {
                const auto stem = files->path().stem().string();
                if (files->path().extension() != ".bin" || stem.size() < 18 || stem[16] != '_') {
                    continue;
                }
                try {
                    size_t used = 0;
                    const auto hash = std::stoull(stem.substr(0, 16), &used, 16);
                    if (used == 16) {
                        it->second.emplace(stem.substr(17), std::pair{files->path(), hash});
                    }
                } catch (const std::exception&) {
                }
            }
        }
        const auto [first, last] = it->second.equal_range(name);
        for (auto entry = first; entry != last; ++entry) {
            candidates.push_back(entry->second);
        }
    }
    for (const auto& [file, hash] : candidates) {
        if (auto binaries = PipelineBinaryCache::Load(file, global, pipeline, hash)) {
            return binaries;
        }
    }
    return std::nullopt;
}
} // namespace

void ReportPipelineBinaryCache() {
    const auto hits = binary_hits.load();
    const auto misses = binary_misses.load();
    std::printf("Pipeline binary cache: %llu hits, %llu compiled, %llu rejected, %llu saved, "
                "%llu cache errors (restore %.3f ms, compile %.3f ms each)\n",
                static_cast<unsigned long long>(hits), static_cast<unsigned long long>(misses),
                static_cast<unsigned long long>(binary_rejected.load()),
                static_cast<unsigned long long>(binary_saved.load()),
                static_cast<unsigned long long>(binary_errors.load()),
                binary_restore_ns.load() / 1e6 / std::max(u64{1}, binary_restore_calls.load()),
                binary_compile_ns.load() / 1e6 / std::max(u64{1}, binary_compile_calls.load()));
}

vk::ResultValue<vk::UniquePipeline> CreateCachedGraphicsPipeline(
    vk::Device device, vk::PipelineCache cache, const vk::GraphicsPipelineCreateInfo& info,
    const GraphicsPipelineKey& key, const vk::PipelineBinaryKeyKHR& global_key,
    const std::filesystem::path& directory) {
    using namespace PipelineBinaryCache;
    const auto& dispatch = VULKAN_HPP_DEFAULT_DISPATCHER;
    const bool enabled = global_key.keySize && EmulatorSettings.IsPipelineCacheEnabled();
    const auto create = [&](vk::PipelineCache used_cache, const auto& used_info, bool restored) {
        const auto started = std::chrono::steady_clock::now();
        auto result = device.createGraphicsPipelineUnique(used_cache, used_info);
        const auto ns = u64(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now() - started)
                                .count());
        extern std::atomic<u64> g_tsr_pipeline_driver_ns;
        g_tsr_pipeline_driver_ns += ns;
        if (enabled) {
            (restored ? binary_restore_ns : binary_compile_ns) += ns;
            ++(restored ? binary_restore_calls : binary_compile_calls);
        }
        return result;
    };
    if (!enabled) {
        return create(cache, info, false);
    }
    SCOPE_EXIT {
        const auto count = binary_hits.load() + binary_misses.load();
        if (count && count % 256 == 0) {
            ReportPipelineBinaryCache();
        }
    };
    const auto global = BinaryKey(global_key);
    vk::PipelineCreateFlags2CreateInfoKHR flags{
        .pNext = info.pNext,
        .flags = vk::PipelineCreateFlags2{static_cast<VkPipelineCreateFlags>(info.flags)} |
                 vk::PipelineCreateFlagBits2::eCaptureDataKHR,
    };
    auto captured_info = info;
    captured_info.pNext = &flags;
    vk::PipelineCreateInfoKHR key_info{.pNext = &captured_info};
    vk::PipelineBinaryKeyKHR pipeline_key;
    const auto key_started = std::chrono::steady_clock::now();
    const auto key_result = device.getPipelineKeyKHR(&key_info, &pipeline_key);
    binary_key_ns += ElapsedNs(key_started);
    if (key_result != vk::Result::eSuccess ||
        !ValidKey(global) || !ValidKey(BinaryKey(pipeline_key))) {
        ++binary_errors;
        ++binary_misses;
        return create(cache, info, false);
    }
    const auto pipeline_id = BinaryKey(pipeline_key);
    std::string name;
    for (const auto byte : pipeline_id) {
        name += fmt::format("{:02x}", byte);
    }
    // The driver key identifies the pipeline independently of emulator draw-state keys.
    const auto file = directory / (name + ".bin");
    std::vector<VkPipelineBinaryKHR> handles;
    const auto destroy = [&] {
        for (auto handle : handles) {
            if (handle) {
                dispatch.vkDestroyPipelineBinaryKHR(device, handle, nullptr);
            }
        }
        handles.clear();
    };
    SCOPE_EXIT { destroy(); };
    try {
        const auto load_started = std::chrono::steady_clock::now();
        auto binaries = Load(file, global, pipeline_id, 0);
        if (!binaries) {
            binaries = LoadLegacyBinary(directory, name, global, pipeline_id);
            if (binaries) {
                Save(file, Encode(global, pipeline_id, 0, *binaries));
            }
        }
        binary_load_ns += ElapsedNs(load_started);
        if (binaries) {
            std::vector<VkPipelineBinaryKeyKHR> keys(binaries->size());
            std::vector<VkPipelineBinaryDataKHR> data(binaries->size());
            for (size_t i = 0; i < binaries->size(); ++i) {
                keys[i].sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR;
                keys[i].keySize = u32((*binaries)[i].key.size());
                std::ranges::copy((*binaries)[i].key, keys[i].key);
                data[i] = {(*binaries)[i].data.size(), (*binaries)[i].data.data()};
            }
            VkPipelineBinaryKeysAndDataKHR stored{u32(keys.size()), keys.data(), data.data()};
            VkPipelineBinaryCreateInfoKHR binary_info{
                VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR};
            binary_info.pKeysAndDataInfo = &stored;
            handles.resize(keys.size());
            VkPipelineBinaryHandlesInfoKHR output{
                VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR};
            output.pipelineBinaryCount = u32(handles.size());
            output.pPipelineBinaries = handles.data();
            const auto handles_started = std::chrono::steady_clock::now();
            const auto handles_result =
                dispatch.vkCreatePipelineBinariesKHR(device, &binary_info, nullptr, &output);
            binary_handles_ns += ElapsedNs(handles_started);
            if (handles_result == VK_SUCCESS) {
                VkPipelineBinaryInfoKHR restored{VK_STRUCTURE_TYPE_PIPELINE_BINARY_INFO_KHR};
                restored.pNext = &flags;
                restored.binaryCount = u32(handles.size());
                restored.pPipelineBinaries = handles.data();
                // CAPTURE_DATA is only for compilation, never for binary-backed creation.
                flags.flags =
                    vk::PipelineCreateFlags2{static_cast<VkPipelineCreateFlags>(info.flags)};
                auto restored_info = info;
                restored_info.pNext = &restored;
                auto result = create(nullptr, restored_info, true);
                if (result.result == vk::Result::eSuccess) {
                    ++binary_hits;
                    return result;
                }
                if (result.result == vk::Result::eErrorDeviceLost) {
                    return result;
                }
            }
            ++binary_rejected;
            destroy();
        }
    } catch (const std::exception&) {
        ++binary_errors;
        destroy();
    }
    ++binary_misses;
    flags.flags = vk::PipelineCreateFlags2{static_cast<VkPipelineCreateFlags>(info.flags)} |
                  vk::PipelineCreateFlagBits2::eCaptureDataKHR;
    auto result = create(nullptr, captured_info, false);
    if (result.result != vk::Result::eSuccess) {
        ++binary_errors;
        return result.result == vk::Result::eErrorDeviceLost ? std::move(result)
                                                             : create(cache, info, false);
    }
    VkReleaseCapturedPipelineDataInfoKHR release{
        VK_STRUCTURE_TYPE_RELEASE_CAPTURED_PIPELINE_DATA_INFO_KHR};
    release.pipeline = *result.value;
    SCOPE_EXIT {
        if (dispatch.vkReleaseCapturedPipelineDataKHR(device, &release, nullptr) != VK_SUCCESS) {
            ++binary_errors;
        }
    };
    try {
        VkPipelineBinaryCreateInfoKHR binary_info{
            VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR};
        binary_info.pipeline = *result.value;
        VkPipelineBinaryHandlesInfoKHR output{VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR};
        if (dispatch.vkCreatePipelineBinariesKHR(device, &binary_info, nullptr, &output) !=
                VK_SUCCESS ||
            !output.pipelineBinaryCount || output.pipelineBinaryCount > MaxBinaries) {
            ++binary_errors;
            return result;
        }
        handles.resize(output.pipelineBinaryCount);
        output.pPipelineBinaries = handles.data();
        if (dispatch.vkCreatePipelineBinariesKHR(device, &binary_info, nullptr, &output) !=
            VK_SUCCESS) {
            ++binary_errors;
            return result;
        }
        std::vector<Binary> binaries;
        size_t total_size = 0;
        for (const auto handle : handles) {
            VkPipelineBinaryDataInfoKHR data_info{VK_STRUCTURE_TYPE_PIPELINE_BINARY_DATA_INFO_KHR};
            data_info.pipelineBinary = handle;
            vk::PipelineBinaryKeyKHR binary_key;
            size_t size = 0;
            auto* raw_key = reinterpret_cast<VkPipelineBinaryKeyKHR*>(&binary_key);
            if (dispatch.vkGetPipelineBinaryDataKHR(device, &data_info, raw_key, &size, nullptr) !=
                    VK_SUCCESS ||
                !size || size > MaxFileSize || total_size + size > MaxFileSize ||
                !ValidKey(BinaryKey(binary_key))) {
                ++binary_errors;
                return result;
            }
            total_size += size;
            Binary binary{BinaryKey(binary_key), std::vector<u8>(size)};
            if (dispatch.vkGetPipelineBinaryDataKHR(device, &data_info, raw_key, &size,
                                                    binary.data.data()) != VK_SUCCESS ||
                size > binary.data.size()) {
                ++binary_errors;
                return result;
            }
            binary.key = BinaryKey(binary_key);
            binary.data.resize(size);
            binaries.push_back(std::move(binary));
        }
        const auto encoded = Encode(global, pipeline_id, 0, binaries);
        if (Save(file, encoded)) {
            ++binary_saved;
        } else {
            ++binary_errors;
        }
    } catch (const std::exception&) {
        ++binary_errors;
    }
    return result;
}

namespace {
std::string GraphicsBlobName(u64 hash) {
    return fmt::format("g_{:#018x}", hash);
}

std::string ComputeBlobName(u64 hash) {
    return fmt::format("c_{:#018x}", hash);
}

// Per-mip image bindings are sized from live sharps, which a preloaded pipeline must not read.
bool IsPreloadable(const Shader::Info& info) {
    return std::ranges::none_of(info.images, [](const auto& image) {
        return image.mip_fallback_mode == Shader::MipStorageFallbackMode::DynamicIndex;
    });
}

// Empty when the stored module is missing or cut.
std::vector<u32> LoadSpirv(u64 pgm_hash, size_t perm_idx) {
    std::vector<u32> spv;
    Storage::DataBase::Instance().Load(Storage::BlobType::ShaderBinary,
                                       fmt::format("{:#018x}_{}", pgm_hash, perm_idx), spv);
    if (!spv.empty() && !PipelineCachePolicy::IsWholeSpirv(spv)) {
        LOG_WARNING(Render, "Pipeline cache: stored shader {:#x}/{} is not a whole module", pgm_hash,
                    perm_idx);
        spv.clear();
    }
    return spv;
}

// Null when the driver refuses the stored module.
vk::ShaderModule CompileStored(std::span<const u32> spv, vk::Device device) {
    const auto [result, module] = TryCompileSPV(spv, device);
    if (result != vk::Result::eSuccess) {
        ++DriverActivity::failures;
        DriverActivity::device_lost =
            DriverActivity::device_lost || result == vk::Result::eErrorDeviceLost;
        RecoveryLog::Instance().Note(
            fmt::format("Pipeline recovery: stored shader module refused: {}; left to the game",
                        ResultText(result)));
        return {};
    }
    return module;
}
} // namespace

bool StoredInputsFit(const std::optional<Shader::Gcn::FetchShaderData>& fetch, bool dynamic_vertex_input,
                     const GraphicsPipelineKey& key, const GraphicsPipeline::SerializationSupport& sdata) {
    const size_t inputs = dynamic_vertex_input || !fetch ? 0 : fetch->attributes.size();
    if (inputs > MaxVertexBufferCount || sdata.vertex_attributes.size() != inputs ||
        sdata.vertex_bindings.size() != inputs) {
        return false;
    }
    for (size_t i = 0; i < inputs; ++i) {
        const u32 semantic = fetch->attributes[i].semantic;
        const auto& attribute = sdata.vertex_attributes[i];
        if (attribute.location != semantic || attribute.binding != semantic ||
            sdata.vertex_bindings[i].binding != semantic ||
            attribute.format != key.vertex_buffer_formats[i]) {
            return false;
        }
    }
    return std::all_of(key.vertex_buffer_formats.begin() + inputs, key.vertex_buffer_formats.end(),
                       [](vk::Format format) { return format == vk::Format::eUndefined; });
}

// tsr: the background warm-up's worker threads. The cache store is read and the shader modules
// created in order on the calling thread (program_cache and its permutation checks are not
// thread-safe); only the pipeline objects, the slow part, are built here.
struct PipelineCache::WarmupPool {
    explicit WarmupPool(u32 count, bool low_priority = false) {
        for (u32 i = 0; i < count; ++i) {
            threads.emplace_back([this, low_priority] {
                if (low_priority) {
                    Common::SetCurrentThreadName("tsr:ShaderWarmup");
                    Common::SetCurrentThreadPriority(Common::ThreadPriority::Low);
                }
                Run();
            });
        }
    }
    ~WarmupPool() {
        {
            std::scoped_lock lock{mutex};
            jobs.clear(); // only the running ones finish
            closing = true;
        }
        cv.notify_all();
        for (auto& thread : threads) {
            thread.join();
        }
    }
    void Push(std::function<bool()> job) {
        {
            std::scoped_lock lock{mutex};
            jobs.push_back(std::move(job));
        }
        cv.notify_one();
    }
    /// Waits for every job; `tick` runs on this thread meanwhile (the loading screen).
    void Wait(const std::function<void()>& tick) {
        std::unique_lock lock{mutex};
        while (!jobs.empty() || running) {
            idle.wait_for(lock, std::chrono::milliseconds(50));
            lock.unlock();
            tick();
            lock.lock();
        }
    }
    /// Drops the queued jobs and waits for the running ones; the threads stay parked.
    void Drain() {
        std::unique_lock lock{mutex};
        jobs.clear();
        idle.wait(lock, [this] { return running == 0; });
    }
    bool Idle() {
        std::scoped_lock lock{mutex};
        return jobs.empty() && !running;
    }
    std::atomic<u32> built{0};
    std::atomic<u32> failed{0};

private:
    void Run() {
        std::unique_lock lock{mutex};
        while (true) {
            cv.wait(lock, [this] { return closing || !jobs.empty(); });
            if (jobs.empty()) {
                return;
            }
            auto job = std::move(jobs.front());
            jobs.pop_front();
            ++running;
            lock.unlock();
            bool ok = false;
            try {
                ok = job();
            } catch (const std::exception& e) {
                LOG_ERROR(Render_Vulkan, "tsr: warm-up pipeline failed: {}", e.what());
            } catch (...) {
                LOG_ERROR(Render_Vulkan, "tsr: warm-up pipeline failed");
            }
            (ok ? built : failed).fetch_add(1, std::memory_order_relaxed);
            lock.lock();
            --running;
            idle.notify_all();
        }
    }

    std::mutex mutex;
    std::condition_variable cv, idle;
    std::deque<std::function<bool()>> jobs;
    std::vector<std::thread> threads;
    u32 running = 0;
    bool closing = false;
};

void RegisterPipelineData(const ComputePipelineKey& key,
                          ComputePipeline::SerializationSupport& sdata) {
    if (!Storage::DataBase::Instance().IsOpened()) {
        return;
    }

    Serialization::Archive ar{};
    Serialization::Writer pldata{ar};

    pldata.Write(Serialization::PipelineKeyVersion);
    pldata.Write(u32{1}); // compute

    key.Serialize(ar);
    sdata.Serialize(ar);

    Storage::DataBase::Instance().Save(Storage::BlobType::PipelineKey,
                                       ComputeBlobName(key.value), ar.TakeOff());
}

void RegisterPipelineData(const GraphicsPipelineKey& key, u64 hash,
                          GraphicsPipeline::SerializationSupport& sdata) {
    if (!Storage::DataBase::Instance().IsOpened()) {
        return;
    }

    Serialization::Archive ar{};
    Serialization::Writer pldata{ar};

    pldata.Write(Serialization::PipelineKeyVersion);
    pldata.Write(u32{0}); // graphics

    key.Serialize(ar);
    sdata.Serialize(ar);

    Storage::DataBase::Instance().Save(Storage::BlobType::PipelineKey,
                                       GraphicsBlobName(hash), ar.TakeOff());
}

void RegisterShaderMeta(const Shader::Info& info,
                        const std::optional<Shader::Gcn::FetchShaderData>& fetch_shader_data,
                        const Shader::StageSpecialization& spec, size_t perm_hash,
                        size_t perm_idx) {
    if (!Storage::DataBase::Instance().IsOpened()) {
        return;
    }

    Serialization::Archive ar;
    Serialization::Writer meta{ar};

    meta.Write(Serialization::ShaderMetaVersion);
    meta.Write(Serialization::ShaderBinaryVersion);

    meta.Write(perm_hash);
    meta.Write(perm_idx);

    spec.Serialize(ar);
    info.Serialize(ar);

    Storage::DataBase::Instance().Save(Storage::BlobType::ShaderMeta,
                                       fmt::format("{:#018x}", perm_hash), ar.TakeOff());
}

void RegisterShaderBinary(std::vector<u32>&& spv, u64 pgm_hash, size_t perm_idx) {
    if (!Storage::DataBase::Instance().IsOpened()) {
        return;
    }

    Storage::DataBase::Instance().Save(Storage::BlobType::ShaderBinary,
                                       fmt::format("{:#018x}_{}", pgm_hash, perm_idx),
                                       std::move(spv));
}

bool LoadShaderMeta(Serialization::Archive& ar, Shader::Info& info,
                    std::optional<Shader::Gcn::FetchShaderData>& fetch_shader_data,
                    Shader::StageSpecialization& spec, size_t& perm_idx) {
    try {
        Serialization::Reader meta{ar};

        u32 meta_version{};
        meta.Read(meta_version);
        const bool infer_conversions =
            meta_version == Serialization::ShaderMetaVersionWithoutConversions;
        if (meta_version != Serialization::ShaderMetaVersion && !infer_conversions) {
            return false;
        }

        u32 binary_version{};
        meta.Read(binary_version);
        if (binary_version != Serialization::ShaderBinaryVersion) {
            return false;
        }

        u64 perm_hash_ar{};
        meta.Read(perm_hash_ar);
        meta.Read(perm_idx);

        spec.Deserialize(ar);
        if (infer_conversions) {
            spec.InferConversions();
        }
        info.Deserialize(ar);
        if (perm_idx >= Serialization::MaxStoredPermutations) {
            throw Serialization::CorruptData{};
        }
    } catch (const Serialization::CorruptData&) {
        LOG_WARNING(Render, "Pipeline cache: skipped a corrupt shader entry");
        return false;
    }

    // Motion vertex shaders embed session-local buffer device addresses. They must be
    // recompiled for the current allocation, never loaded from a previous process.
    if (info.hw_stage == Shader::HwStage::Vertex && spec.runtime_info.hw.vs.motion_vectors) {
        return false;
    }

    if (!IsPreloadable(info)) {
        return false;
    }

    // As the draw does: a later stage without a fetch shader keeps the vertex stage's.
    if (spec.fetch_shader_data) {
        fetch_shader_data = spec.fetch_shader_data;
    }
    return true;
}

void ComputePipelineKey::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer key{ar};
    key.Write(value);
}

bool ComputePipelineKey::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader key{ar};
    key.Read(value);
    return true;
}

void ComputePipeline::SerializationSupport::Serialize(Serialization::Archive& ar) const {
    // Nothing here yet
    return;
}

bool ComputePipeline::SerializationSupport::Deserialize(Serialization::Archive& ar) {
    // Nothing here yet
    return true;
}

bool PipelineCache::LoadComputePipeline(Serialization::Archive& ar, const std::string& blob_name) {
    compute_key.Deserialize(ar);

    ComputePipeline::SerializationSupport sdata{};
    sdata.Deserialize(ar);

    std::vector<u8> meta_blob;
    Storage::DataBase::Instance().Load(Storage::BlobType::ShaderMeta,
                                       fmt::format("{:#018x}", compute_key.value), meta_blob);
    if (meta_blob.empty()) {
        return false;
    }

    Serialization::Archive meta_ar{std::move(meta_blob)};

    if (!LoadPipelineStage(meta_ar, 0)) {
        return false;
    }

    std::unique_ptr<ComputePipeline> pipeline;
    try {
        pipeline = Build(PipelineCachePolicy::BuildGate::Kind::Warmup, [&] {
            return std::make_unique<ComputePipeline>(instance, scheduler, desc_heap, profile,
                                                     *pipeline_cache, compute_key, *sel.infos[0],
                                                     sel.modules[0], sdata, true);
        });
    } catch (const PipelineCreationFailed& error) {
        OnWarmupFailure(error, blob_name);
    }

    sel.infos.fill(nullptr);
    sel.modules.fill(nullptr);
    return pipeline && PublishFirst(compute_pipelines, compute_key, std::move(pipeline));
}

void GraphicsPipelineKey::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer key{ar};

    key.Write(this, sizeof(*this));
}

bool GraphicsPipelineKey::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader key{ar};

    key.Read(this, sizeof(*this));
    // Earlier versions stored whatever the padding held.
    reserved_samples = 0;
    reserved_depth = 0;
    reserved_primitive = 0;
    reserved_end = 0;
    if (num_color_attachments > AmdGpu::NUM_COLOR_BUFFERS) {
        throw Serialization::CorruptData{};
    }
    return true;
}

void GraphicsPipeline::SerializationSupport::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer sdata{ar};

    sdata.Write(&vertex_attributes, sizeof(vertex_attributes));
    sdata.Write(&vertex_bindings, sizeof(vertex_bindings));
    sdata.Write(&divisors, sizeof(divisors));
    sdata.Write(multisampling);
    sdata.Write(tcs);
    sdata.Write(tes);
}

bool GraphicsPipeline::SerializationSupport::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader sdata{ar};

    sdata.Read(&vertex_attributes, sizeof(vertex_attributes));
    sdata.Read(&vertex_bindings, sizeof(vertex_bindings));
    sdata.Read(&divisors, sizeof(divisors));
    sdata.Read(multisampling);
    sdata.Read(tcs);
    sdata.Read(tes);
    if (vertex_attributes.size() > MaxVertexBufferCount || vertex_bindings.size() > MaxVertexBufferCount ||
        divisors.size() > MaxVertexBufferCount || multisampling.pNext || multisampling.pSampleMask) {
        throw Serialization::CorruptData{};
    }
    return true;
}

bool PipelineCache::LoadGraphicsPipeline(Serialization::Archive& ar, const std::string& blob_name) {
    sel.graphics_key.Deserialize(ar);

    GraphicsPipeline::SerializationSupport sdata{};
    sdata.Deserialize(ar);
    sel.fetch_shader.reset();

    for (int stage_idx = 0; stage_idx < MaxShaderStages; ++stage_idx) {
        const auto& hash = sel.graphics_key.stage_hashes[stage_idx];
        if (!hash) {
            continue;
        }

        std::vector<u8> meta_blob;
        Storage::DataBase::Instance().Load(Storage::BlobType::ShaderMeta,
                                           fmt::format("{:#018x}", hash), meta_blob);
        if (meta_blob.empty()) {
            return false;
        }

        Serialization::Archive meta_ar{std::move(meta_blob)};

        if (!LoadPipelineStage(meta_ar, stage_idx)) {
            return false;
        }
    }

    std::unique_ptr<GraphicsPipeline> pipeline;
    if (StoredInputsFit(sel.fetch_shader, instance.IsVertexInputDynamicState(), sel.graphics_key, sdata)) {
        try {
            pipeline = Build(PipelineCachePolicy::BuildGate::Kind::Warmup, [&] {
                return std::make_unique<GraphicsPipeline>(
                    instance, scheduler, desc_heap, profile, sel.graphics_key, *pipeline_cache,
                    sel.infos, sel.runtime_infos, sel.fetch_shader, sel.modules, sdata, true);
            });
        } catch (const PipelineCreationFailed& error) {
            OnWarmupFailure(error, blob_name);
        }
    }

    sel.infos.fill(nullptr);
    sel.modules.fill(nullptr);
    sel.fetch_shader.reset();
    return pipeline && PublishFirst(graphics_pipelines, sel.graphics_key, std::move(pipeline));
}

bool PipelineCache::LoadPipelineStage(Serialization::Archive& ar, size_t stage) {
    auto program = std::make_unique<Program>();
    Shader::StageSpecialization spec{};
    spec.info = &program->info;
    size_t perm_idx{};
    if (!LoadShaderMeta(ar, program->info, sel.fetch_shader, spec, perm_idx)) {
        return false;
    }

    const auto spv = LoadSpirv(program->info.pgm_hash, perm_idx);
    if (spv.empty()) {
        return false;
    }

    // Permutation hash depends on shader variation index. To prevent collisions, we need insert it
    // at the exact position rather than append

    vk::ShaderModule module{};

    auto it_pgm = program_cache.find(program->info.pgm_hash);
    if (it_pgm == program_cache.end()) {
        module = CompileStored(spv, instance.GetDevice());
        if (!module) {
            return false;
        }
        const u64 pgm_hash = program->info.pgm_hash;
        it_pgm = program_cache.emplace(pgm_hash, std::move(program)).first;
    } else {
        const auto& it = std::ranges::find(it_pgm.value()->modules, spec, &Program::Module::spec);
        if (it != it_pgm.value()->modules.end()) {
            // A matching permutation is valid only at its original index. A different index means
            // the store holds entries from more than one cache generation, so this pipeline is
            // left to compile at runtime.
            const auto idx = std::distance(it_pgm.value()->modules.begin(), it);
            if (perm_idx != idx) {
                LOG_WARNING(Render_Vulkan,
                            "Cached permutation {} of {}_{:x} conflicts with index {}, skipping "
                            "preload",
                            perm_idx, program->info.hw_stage, program->info.pgm_hash, idx);
                return false;
            }
            module = it->module;
        } else {
            module = CompileStored(spv, instance.GetDevice());
            if (!module) {
                return false;
            }
        }
    }
    spec.info = &it_pgm.value()->info;
    const bool usable = !spec.HasUnknownConversions();
    it_pgm.value()->InsertPermut(module, std::move(spec), perm_idx);
    if (!usable) {
        return false; // it only keeps its index
    }

    sel.infos[stage] = &it_pgm.value()->info;
    sel.modules[stage] = module;

    return true;
}

// tsr: the stored permutations of a shader come back before the game compiles one of its own, which
// would take the index, and so the file, of a stored one that other pipelines name.
bool PipelineCache::RestoreStoredProgram(u64 pgm_hash) {
    if (!store_reusable || !Storage::DataBase::Instance().ConcurrentReads()) {
        return false;
    }
    std::unique_ptr<Program> program;
    for (size_t index = 0; index < Serialization::MaxStoredPermutations; ++index) {
        std::vector<u8> meta_blob;
        Storage::DataBase::Instance().Load(
            Storage::BlobType::ShaderMeta, fmt::format("{:#018x}", HashCombine(pgm_hash, index)),
            meta_blob);
        if (meta_blob.empty()) {
            break;
        }
        auto candidate = std::make_unique<Program>();
        Shader::StageSpecialization spec{};
        spec.info = &candidate->info;
        std::optional<Shader::Gcn::FetchShaderData> fetch;
        size_t stored_index{};
        Serialization::Archive meta_ar{std::move(meta_blob)};
        if (!LoadShaderMeta(meta_ar, candidate->info, fetch, spec, stored_index) ||
            stored_index != index || candidate->info.pgm_hash != pgm_hash) {
            break;
        }
        const auto spv = LoadSpirv(pgm_hash, index);
        const auto module =
            spv.empty() ? vk::ShaderModule{} : CompileStored(spv, instance.GetDevice());
        if (!module) {
            break;
        }
        if (!program) {
            program = std::move(candidate);
        }
        spec.info = &program->info;
        program->InsertPermut(module, std::move(spec), index);
    }
    if (!program) {
        return false;
    }
    std::unique_lock lock{programs_mutex};
    program_cache.emplace(pgm_hash, std::move(program));
    return true;
}

bool PipelineCache::CheckCacheProfile() {
    store_reusable = false;
    if (!EmulatorSettings.IsPipelineCacheEnabled()) {
        return false;
    }

    auto& db = Storage::DataBase::Instance();
    db.Open();

    std::vector<u8> profile_data{};
    const auto state = db.Load(Storage::BlobType::ShaderProfile, "profile", profile_data);
    if (state == Storage::LoadState::Unreadable) {
        // The store may still be good: this session leaves it as it is.
        db.Close();
        return false;
    }
    Shader::Profile cached_profile{};
    if (profile_data.size() == sizeof(Shader::Profile)) {
        std::memcpy(&cached_profile, profile_data.data(), sizeof(cached_profile));
        store_reusable = cached_profile == profile;
    }
    if (store_reusable) {
        return true;
    }
    if (!profile_data.empty() || db.CountBlobs(Storage::BlobType::ShaderMeta)) {
        // tsr: shaders of another profile, or of an unknown one. Upstream closed the cache for the
        // session here, so it was never rewritten and every later session compiled every shader again.
        LOG_WARNING(Render, "Pipeline cache isn't compatible with current system: rebuilding it");
        db.Clear();
    }
    db.FinishPreload();
    profile_data.resize(sizeof(profile));
    std::memcpy(profile_data.data(), &profile, sizeof(profile));
    db.Save(Storage::BlobType::ShaderProfile, "profile", std::move(profile_data));
    return false;
}

namespace {
constexpr char SerialRecordName[] = "serial-builds";

PipelineCachePolicy::GpuIdentity CurrentGpu(const Instance& instance) {
    return {
        .vendor_id = instance.GetVendorID(),
        .device_id = instance.GetDeviceID(),
        .driver_id = u32(instance.GetDriverID()),
        .driver_version = instance.GetDriverVersion(),
        .api_version = instance.ApiVersion(),
    };
}
} // namespace

void PipelineCache::ChooseBuildMode() {
    auto& db = Storage::DataBase::Instance();
    std::vector<u8> record;
    db.Load(Storage::BlobType::ShaderProfile, SerialRecordName, record);
    if (record.empty()) {
        return;
    }
    if (PipelineCachePolicy::NeedsSerialBuilds(record, CurrentGpu(instance))) {
        build_gate.EnableSerial();
        std::printf("Pipeline warm-up: one pipeline at a time, this driver refused a parallel build before\n");
        return;
    }
    db.Remove(Storage::BlobType::ShaderProfile, SerialRecordName);
}

void PipelineCache::BeforeLoneRetry(const PipelineCreationFailed& error) {
    build_gate.EnableSerial();
    RecoveryLog::Instance().Note(
        fmt::format("Pipeline recovery: {}; one more try, with no other pipeline building", error.what()));
}

void PipelineCache::RememberSerialBuilds() {
    ++DriverActivity::recoveries;
    RecoveryLog::Instance().Note("Pipeline recovery: the pipeline was created alone; on this GPU and driver "
                                 "pipelines build one at a time from now on");
    Storage::DataBase::Instance().Save(Storage::BlobType::ShaderProfile, SerialRecordName,
                                       PipelineCachePolicy::EncodeSerialRecord(CurrentGpu(instance)));
}

void PipelineCache::OnWarmupFailure(const PipelineCreationFailed& error, const std::string& blob_name,
                                    bool game_made_it) {
    const bool drop = !game_made_it && PipelineCachePolicy::DropStoredEntry(error.Kind());
    if (drop) {
        Storage::DataBase::Instance().Remove(Storage::BlobType::PipelineKey, blob_name);
    }
    RecoveryLog::Instance().Note(fmt::format(
        "Pipeline recovery: {}; stored entry {} ({}), {}", error.what(), drop ? "dropped" : "kept", blob_name,
        game_made_it ? "the game has compiled it itself" : "the game compiles it when it draws with it"));
}

void PipelineCache::WarmUp(const std::function<void(u32, u32)>& progress) {
    if (!CheckCacheProfile()) {
        return;
    }
    ChooseBuildMode();

    u32 num_pipelines{};
    u32 num_total_pipelines{};
    const u32 expected =
        u32(Storage::DataBase::Instance().CountBlobs(Storage::BlobType::PipelineKey));
    const auto started = std::chrono::steady_clock::now();
    const auto report = [&] {
        if (progress) {
            progress(num_total_pipelines, std::max(expected, num_total_pipelines));
        }
    };

    Storage::DataBase::Instance().ForEachBlob(
        Storage::BlobType::PipelineKey, [&](const std::string& name, std::vector<u8>&& data) {
            ++num_total_pipelines;
            report();

            Serialization::Archive ar{std::move(data)};
            Serialization::Reader pldata{ar};
            try {
                u32 version{};
                pldata.Read(version);
                if (version != Serialization::PipelineKeyVersion) {
                    return;
                }

                u32 is_compute{};
                pldata.Read(is_compute);
                if (is_compute ? LoadComputePipeline(ar, name) : LoadGraphicsPipeline(ar, name)) {
                    ++num_pipelines;
                }
            } catch (const Serialization::CorruptData&) {
                LOG_WARNING(Render, "Pipeline cache: skipped a corrupt pipeline entry");
            }
        });

    std::printf("Pipeline warm-up: %u of %u pipelines in %.2f s\n", num_pipelines,
                num_total_pipelines,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
    LOG_INFO(Render, "Preloaded {} pipelines", num_pipelines);
    ReportPipelineBinaryCache();
    if (num_total_pipelines > num_pipelines) {
        LOG_WARNING(Render, "{} stale pipelines were found. Consider re-generating the cache",
                    num_total_pipelines - num_pipelines);
    }

    Storage::DataBase::Instance().FinishPreload();
}

void PipelineCache::StartOnDemand() {
    CheckCacheProfile();
    Storage::DataBase::Instance().FinishPreload();
    std::printf("Pipeline startup: on demand, no bulk warm-up\n");
}

// tsr: one cached shader stage read by the background warm-up, shared by every cached
// pipeline that uses it. A pool thread fills it; the GPU thread merges it into program_cache
// once (MergeWarmStage).
struct PipelineCache::WarmStage {
    vk::Device device;
    std::unique_ptr<Program> program;
    Shader::StageSpecialization spec{};
    std::optional<Shader::Gcn::FetchShaderData> fetch;
    size_t perm_idx{};
    vk::ShaderModule module{};
    // GPU thread, from the merge on.
    bool merged = false;
    bool module_kept = false;           ///< the module now belongs to a Program
    const Shader::Info* info = nullptr; ///< null: not usable (read failed or conflict)
    vk::ShaderModule result{};

    ~WarmStage() {
        if (module && !module_kept) {
            device.destroyShaderModule(module);
        }
    }
};

struct PipelineCache::WarmBuilt {
    bool is_compute = false;
    GraphicsPipelineKey graphics_key{};
    ComputePipelineKey compute_key{};
    std::string blob_name;
    std::unique_ptr<GraphicsPipeline> graphics;
    std::unique_ptr<ComputePipeline> compute;
    std::optional<PipelineCreationFailed> refusal; ///< instead of a pipeline
};

// tsr: StartBackgroundWarmUp. The pool reads the store and builds the pipelines at low
// priority; the GPU thread merges the stages and publishes the pipelines a few at a time.
struct PipelineCache::BackgroundWarmup {
    struct Entry {
        std::string blob_name;
        std::chrono::steady_clock::time_point queued;
        bool compute = false;
        GraphicsPipelineKey graphics_key{};
        ComputePipelineKey compute_key{};
        GraphicsPipeline::SerializationSupport sdata{};
        std::array<std::shared_ptr<WarmStage>, MaxShaderStages> stages{};
    };

    std::unordered_map<u64, std::shared_ptr<WarmStage>> stages; ///< read job only
    WarmupInbox<Entry> read;
    WarmupInbox<WarmBuilt> built;
    std::atomic<u32> total{0}, done{0};
    std::atomic<bool> reading{true}, stopping{false};
    std::atomic<u64> reader_ns{0}, entry_ns{0}, shader_io_ns{0}, module_ns{0};
    std::atomic<u64> read_queue_ns{0}, build_queue_ns{0}, build_ns{0};
    std::atomic<u32> entries{0}, modules{0}, submitted{0}, completed{0}, rejected{0};
    u64 pump_ns = 0, pump_max_ns = 0, pump_gap_max_ns = 0;
    u32 batches = 0;
    bool finished = false;
    u32 loaded = 0, threads = 0;
    std::chrono::steady_clock::time_point started, last_batch;
    std::chrono::steady_clock::time_point last_pump{}, last_report{};
    std::unique_ptr<WarmupPool> pool; ///< last: its jobs use the members above
};

// On the GPU thread, which knows whether the game has made the pipeline, and saved it, meanwhile.
void PipelineCache::SettleRefusal(const WarmBuilt& built) {
    const bool game_made_it =
        built.is_compute ? compute_pipelines.contains(built.compute_key) &&
                               built.blob_name == ComputeBlobName(built.compute_key.value)
                         : graphics_pipelines.contains(built.graphics_key) &&
                               built.blob_name == GraphicsBlobName(
                                                      std::hash<GraphicsPipelineKey>{}(built.graphics_key));
    OnWarmupFailure(*built.refusal, built.blob_name, game_made_it);
}

WarmUpCounts PipelineCache::CountWarmUp() const {
    if (!background) {
        return {};
    }
    const auto& warm = *background;
    return {
        .total = warm.total,
        .read = warm.entries,
        .rejected = warm.rejected,
        .submitted = warm.submitted,
        .completed = warm.completed,
        .failed = warm.pool->failed,
        .loaded = warm.loaded,
        .reading = warm.reading,
        .finished = warm.finished,
    };
}

bool PipelineCache::StartBackgroundWarmUp(u32 threads) {
    if (!Storage::DataBase::Instance().ConcurrentReads()) {
        return false;
    }
    if (!CheckCacheProfile()) {
        return true; // nothing cached yet
    }
    ChooseBuildMode();
    DriverActivity::warming_up = true;
    background = new BackgroundWarmup;
    auto& warm = *background;
    warm.started = std::chrono::steady_clock::now();
    warm.threads =
        threads ? threads : WarmupThreadCount(std::max(1u, std::thread::hardware_concurrency()));
    warm.pool = std::make_unique<WarmupPool>(warm.threads, true);
    // The first job reads the whole store; with one thread the builds queue behind it.
    warm.pool->Push([this, &warm] {
        const auto reader_started = std::chrono::steady_clock::now();
        auto& db = Storage::DataBase::Instance();
        warm.total = u32(db.CountBlobs(Storage::BlobType::PipelineKey));
        db.ForEachBlob(
            Storage::BlobType::PipelineKey,
            [&](const std::string& name, std::vector<u8>&& data) {
                ReadWarmEntry(warm, name, std::move(data));
            },
            [&] { return warm.stopping.load(std::memory_order_relaxed); });
        warm.stages.clear();
        warm.reader_ns = ElapsedNs(reader_started);
        warm.reading = false;
        return true;
    });
    std::printf("Pipeline warm-up: loading in the background (%u threads)\n", warm.threads);
    return true;
}

void PipelineCache::ReadWarmEntry(BackgroundWarmup& warm, const std::string& blob_name,
                                  std::vector<u8>&& data) {
    const auto entry_started = std::chrono::steady_clock::now();
    SCOPE_EXIT { warm.entry_ns += ElapsedNs(entry_started); ++warm.entries; };
    const auto skip = [&] {
        ++warm.rejected;
        warm.done.fetch_add(1, std::memory_order_relaxed);
    };
    Serialization::Archive ar{std::move(data)};
    Serialization::Reader pldata{ar};
    BackgroundWarmup::Entry entry{};
    entry.blob_name = blob_name;
    std::array<u64, MaxShaderStages> hashes{};
    try {
        u32 version{};
        pldata.Read(version);
        if (version != Serialization::PipelineKeyVersion) {
            return skip();
        }
        u32 is_compute{};
        pldata.Read(is_compute);

        entry.compute = is_compute != 0;
        if (entry.compute) {
            entry.compute_key.Deserialize(ar);
            ComputePipeline::SerializationSupport sdata{};
            sdata.Deserialize(ar);
            hashes[0] = entry.compute_key.value;
        } else {
            entry.graphics_key.Deserialize(ar);
            entry.sdata.Deserialize(ar);
            for (u32 i = 0; i < MaxShaderStages; ++i) {
                hashes[i] = entry.graphics_key.stage_hashes[i];
            }
        }
    } catch (const Serialization::CorruptData&) {
        LOG_WARNING(Render, "Pipeline cache: skipped a corrupt pipeline entry");
        return skip();
    }

    auto& db = Storage::DataBase::Instance();
    for (u32 i = 0; i < MaxShaderStages; ++i) {
        if (!hashes[i]) {
            continue;
        }
        auto& stage = warm.stages[hashes[i]];
        if (!stage) {
            stage = std::make_shared<WarmStage>();
            stage->device = instance.GetDevice();
            stage->program = std::make_unique<Program>();
            stage->spec.info = &stage->program->info;
            const auto io_started = std::chrono::steady_clock::now();
            u64 module_time = 0;
            std::vector<u8> meta_blob;
            db.Load(Storage::BlobType::ShaderMeta, fmt::format("{:#018x}", hashes[i]), meta_blob);
            if (!meta_blob.empty()) {
                Serialization::Archive meta_ar{std::move(meta_blob)};
                if (LoadShaderMeta(meta_ar, stage->program->info, stage->fetch, stage->spec,
                                   stage->perm_idx)) {
                    const auto spv = LoadSpirv(stage->program->info.pgm_hash, stage->perm_idx);
                    if (!spv.empty()) {
                        const auto module_started = std::chrono::steady_clock::now();
                        stage->module = CompileStored(spv, stage->device);
                        module_time = ElapsedNs(module_started);
                        warm.module_ns += module_time;
                        ++warm.modules;
                    }
                }
            }
            warm.shader_io_ns += ElapsedNs(io_started) - module_time;
            if (!stage->module) {
                stage->merged = true; // unusable: info stays null
            }
        }
        entry.stages[i] = stage;
    }
    if (!entry.compute) {
        const auto& vertex = entry.stages[u32(Shader::SwStage::Vertex)];
        if (vertex && !StoredInputsFit(vertex->fetch, instance.IsVertexInputDynamicState(),
                                       entry.graphics_key, entry.sdata)) {
            return skip(); // kept in the store: it fits the GPU it was made on
        }
    }
    entry.queued = std::chrono::steady_clock::now();
    warm.read.Push(std::move(entry));
}

bool PipelineCache::MergeWarmStage(WarmStage& stage) {
    stage.merged = true;
    const bool usable = !stage.spec.HasUnknownConversions(); // otherwise it only keeps its index
    const u64 hash = stage.program->info.pgm_hash;
    const auto it_pgm = program_cache.find(hash);
    if (it_pgm == program_cache.end()) {
        Program* program = stage.program.get();
        program->InsertPermut(stage.module, std::move(stage.spec), stage.perm_idx);
        program_cache.emplace(hash, std::move(stage.program));
        stage.module_kept = true;
        stage.result = stage.module;
        stage.info = usable ? &program->info : nullptr;
        return usable;
    }
    // The game already uses this shader: its permutations are the ones that count.
    Program& program = *it_pgm->second;
    if (program.pending) {
        return false; // the game is compiling a permutation that takes the next index
    }
    const auto it = std::ranges::find(program.modules, stage.spec, &Program::Module::spec);
    if (it != program.modules.end()) {
        if (size_t(std::distance(program.modules.begin(), it)) != stage.perm_idx) {
            return false;
        }
        stage.result = it->module;
    } else {
        if (stage.perm_idx < program.modules.size() && program.modules[stage.perm_idx].module) {
            return false;
        }
        stage.spec.info = &program.info;
        program.InsertPermut(stage.module, std::move(stage.spec), stage.perm_idx);
        stage.module_kept = true;
        stage.result = stage.module;
    }
    stage.info = usable ? &program.info : nullptr;
    return usable;
}

void PipelineCache::PumpWarmUp() {
    if (!background || background->finished) {
        return;
    }
    auto& warm = *background;
    using namespace std::chrono_literals;
    const auto pump_started = std::chrono::steady_clock::now();
    if (warm.last_pump.time_since_epoch().count()) {
        warm.pump_gap_max_ns = std::max(warm.pump_gap_max_ns,
            u64(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    pump_started - warm.last_pump).count()));
    }
    warm.last_pump = pump_started;
    SCOPE_EXIT {
        const auto ns = ElapsedNs(pump_started);
        warm.pump_ns += ns;
        warm.pump_max_ns = std::max(warm.pump_max_ns, ns);
    };

    // Built pipelines: the first one ready for a key wins (the game may have compiled it).
    for (auto& built : warm.built.Take(64)) {
        if (built.refusal) {
            SettleRefusal(built);
            continue;
        }
        const bool kept =
            built.graphics
                ? PublishFirst(graphics_pipelines, built.graphics_key, std::move(built.graphics))
                : PublishFirst(compute_pipelines, built.compute_key, std::move(built.compute));
        warm.loaded += kept;
        warm.done.fetch_add(1, std::memory_order_relaxed);
    }

    const auto now = std::chrono::steady_clock::now();
    if (now - warm.last_batch < 4ms) {
        return;
    }
    warm.last_batch = now;
    ++warm.batches;
    const u32 done = warm.done + warm.pool->failed;
    TsrOverlay::SetBackgroundLoading(done, std::max(warm.total.load(), done));

    static const std::array<Shader::RuntimeInfo, MaxShaderStages> no_runtime_infos{};
    for (auto& entry : warm.read.Take(32)) {
        warm.read_queue_ns += ElapsedNs(entry.queued);
        if (entry.compute ? compute_pipelines.contains(entry.compute_key)
                          : graphics_pipelines.contains(entry.graphics_key)) {
            warm.done.fetch_add(1, std::memory_order_relaxed); // the game compiled it first
            continue;
        }
        std::array<const Shader::Info*, MaxShaderStages> infos{};
        std::array<vk::ShaderModule, MaxShaderStages> modules{};
        std::optional<Shader::Gcn::FetchShaderData> fetch;
        bool usable = true;
        {
            std::unique_lock lock{programs_mutex};
            for (u32 i = 0; i < MaxShaderStages && usable; ++i) {
                if (!entry.stages[i]) {
                    continue;
                }
                auto& stage = *entry.stages[i];
                if (!stage.merged) {
                    MergeWarmStage(stage);
                }
                usable = stage.info != nullptr;
                infos[i] = stage.info;
                modules[i] = stage.result;
                if (stage.fetch) {
                    fetch = stage.fetch;
                }
            }
        }
        if (!usable) {
            ++warm.rejected;
            warm.done.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        ++warm.submitted;
        warm.pool->Push([this, &warm, queued = std::chrono::steady_clock::now(),
                          blob_name = std::move(entry.blob_name),
                          compute = entry.compute, graphics_key = entry.graphics_key,
                         compute_key = entry.compute_key, sdata = entry.sdata, infos, modules,
                         fetch]() mutable {
            const auto build_started = std::chrono::steady_clock::now();
            warm.build_queue_ns += ElapsedNs(queued);
            SCOPE_EXIT { warm.build_ns += ElapsedNs(build_started); ++warm.completed; };
            if (DriverActivity::device_lost) {
                return false;
            }
            using Kind = PipelineCachePolicy::BuildGate::Kind;
            WarmBuilt built{};
            built.is_compute = compute;
            built.graphics_key = graphics_key;
            built.compute_key = compute_key;
            built.blob_name = std::move(blob_name);
            try {
                if (compute) {
                    ComputePipeline::SerializationSupport compute_data{};
                    built.compute = Build(Kind::Warmup, [&] {
                        return std::make_unique<ComputePipeline>(
                            instance, scheduler, desc_heap, profile, *pipeline_cache, compute_key,
                            *infos[0], modules[0], compute_data, true);
                    });
                } else {
                    built.graphics = Build(Kind::Warmup, [&] {
                        return std::make_unique<GraphicsPipeline>(
                            instance, scheduler, desc_heap, profile, graphics_key, *pipeline_cache,
                            infos, no_runtime_infos, fetch, modules, sdata, true);
                    });
                }
            } catch (const PipelineCreationFailed& error) {
                built.refusal = error;
                warm.built.Push(std::move(built));
                return false;
            }
            warm.built.Push(std::move(built));
            return true;
        });
    }

    if (now - warm.last_report >= 1s) {
        warm.last_report = now;
        std::printf("Warm-up progress: %.2f s, read %u, submitted %u, completed %u, done %u/%u, "
                    "batches %u, reading %u\n",
                    std::chrono::duration<double>(now - warm.started).count(),
                    warm.entries.load(), warm.submitted.load(), warm.completed.load(),
                    warm.done.load(), warm.total.load(), warm.batches, unsigned(warm.reading.load()));
    }

    if (warm.reading || !warm.read.Empty() || !warm.pool->Idle() || !warm.built.Empty()) {
        return;
    }
    std::printf("Pipeline warm-up: %u of %u pipelines in %.2f s in the background (%u threads)\n",
                warm.loaded, warm.total.load(),
                std::chrono::duration<double>(now - warm.started).count(), warm.threads);
    const auto counts = CountWarmUp();
    std::printf("Pipeline warm-up result: read %u, accepted %u, rejected %u, compiled %u, not compiled %u; "
                "this session: %u driver failures, %u recovered, %s builds\n",
                counts.read, counts.read - counts.rejected, counts.rejected,
                counts.completed - counts.failed, counts.failed, DriverActivity::failures.load(),
                DriverActivity::recoveries.load(), build_gate.Serial() ? "serial" : "parallel");
    LOG_INFO(Render, "Preloaded {} pipelines in the background", warm.loaded);
    ReportPipelineBinaryCache();
    std::printf("Warm-up profile: reader wall %.3f s, entries %.3f s, shader IO/meta %.3f s, "
                "modules %.3f s (%u); GPU pump %.3f s, max %.3f ms, gap max %.3f ms, "
                "batches %u; builds %.3f thread-s, read queue %.3f item-s, "
                "build queue %.3f item-s\n",
                warm.reader_ns.load() / 1e9, warm.entry_ns.load() / 1e9,
                warm.shader_io_ns.load() / 1e9, warm.module_ns.load() / 1e9, warm.modules.load(),
                warm.pump_ns / 1e9, warm.pump_max_ns / 1e6, warm.pump_gap_max_ns / 1e6,
                warm.batches, warm.build_ns.load() / 1e9, warm.read_queue_ns.load() / 1e9,
                warm.build_queue_ns.load() / 1e9);
    std::printf("Pipeline binary profile: keys %.3f thread-s, disk/decode/migration %.3f thread-s, "
                "binary handles %.3f thread-s, driver restore %.3f thread-s, "
                "driver compile %.3f thread-s\n",
                binary_key_ns.load() / 1e9, binary_load_ns.load() / 1e9,
                binary_handles_ns.load() / 1e9, binary_restore_ns.load() / 1e9,
                binary_compile_ns.load() / 1e9);
    extern std::atomic<u64> g_tsr_pipeline_total_ns, g_tsr_pipeline_driver_ns;
    extern std::atomic<u32> g_tsr_pipelines_built;
    const u32 built = std::max(1u, g_tsr_pipelines_built.load());
    std::printf("Pipeline build time: %u graphics pipelines, %.1f ms each (driver %.1f ms, the rest "
                "%.1f ms), %.1f s in all\n",
                built, g_tsr_pipeline_total_ns / 1e6 / built, g_tsr_pipeline_driver_ns / 1e6 / built,
                (g_tsr_pipeline_total_ns - g_tsr_pipeline_driver_ns) / 1e6 / built,
                g_tsr_pipeline_total_ns / 1e9);
    // The idle threads stay parked (StopWarmUp).
    warm.finished = true;
    DriverActivity::warming_up = false;
    TsrOverlay::SetBackgroundLoading(0, 0);
    Storage::DataBase::Instance().FinishPreload();
}

void PipelineCache::StopWarmUp() {
    if (!background) {
        return;
    }
    background->stopping = true;
    background->pool->Drain();
    DriverActivity::warming_up = false;
    // What the GPU thread never took is destroyed while the device still exists.
    for (auto& built : background->built.Take(std::numeric_limits<size_t>::max())) {
        if (built.refusal) {
            SettleRefusal(built);
        }
    }
    background->read.Take(std::numeric_limits<size_t>::max());
    background->stages.clear();
    // ponytail: leaked with its parked threads (this runs at exit only): a thread that ended
    // while the game ran crashed in ntdll (RtlWakeAllConditionVariable). Join them once the
    // cause is known.
    background = nullptr;
    TsrOverlay::SetBackgroundLoading(0, 0);
}

void PipelineCache::Sync() {
    StopWarmUp();
    FinishCompilations();
    Storage::DataBase::Instance().Close();
}

} // namespace Vulkan

namespace Shader {

void Info::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer info{ar};

    info.Write(this, sizeof(InfoPersistent));
    info.Write(flattened_ud_buf);
    srt_info.Serialize(ar);
}

bool Info::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader info{ar};

    info.Read(this, sizeof(Shader::InfoPersistent));
    info.Read(flattened_ud_buf);
    if (buffers.size() > buffers.capacity() || images.size() > images.capacity() ||
        samplers.size() > samplers.capacity() || fmasks.size() > fmasks.capacity() ||
        u32(sw_stage) >= MaxStageTypes) {
        throw Serialization::CorruptData{};
    }

    return srt_info.Deserialize(ar);
}

void Gcn::FetchShaderData::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer fetch{ar};
    ar.Grow(6 + attributes.size() * sizeof(VertexAttribute));

    fetch.Write(size);
    fetch.Write(vertex_offset_sgpr);
    fetch.Write(instance_offset_sgpr);
    fetch.Write(attributes);
}

bool Gcn::FetchShaderData::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader fetch{ar};

    fetch.Read(size);
    fetch.Read(vertex_offset_sgpr);
    fetch.Read(instance_offset_sgpr);
    fetch.Read(attributes);

    return true;
}

void PersistentSrtInfo::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer srt{ar};

    srt.Write(this, sizeof(*this));
    if (walker_func_size) {
        srt.Write(reinterpret_cast<void*>(walker_func), walker_func_size);
    }
}

bool PersistentSrtInfo::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader srt{ar};

    srt.Read(this, sizeof(*this));

    constexpr size_t MaxWalkerCodeBytes = 1u << 20;
    constexpr u32 MaxFlattenedUserDataDwords = 1u << 16;
    if (flattened_bufsize_dw > MaxFlattenedUserDataDwords || walker_func_size > MaxWalkerCodeBytes ||
        walker_func_size > ar.Remaining()) {
        throw Serialization::CorruptData{};
    }
    walker_func = nullptr;
    if (walker_func_size) {
        walker_func = RegisterWalkerCode(ar.CurrPtr(), walker_func_size);
        ar.Advance(walker_func_size);
    }

    return true;
}

void StageSpecialization::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer spec{ar};

    spec.Write(start);
    spec.Write(runtime_info);

    spec.Write(bitset.to_string());

    if (fetch_shader_data) {
        spec.Write(sizeof(*fetch_shader_data));
        fetch_shader_data->Serialize(ar);
    } else {
        spec.Write(size_t{0});
    }

    spec.Write(vs_attribs);
    spec.Write(buffers);
    spec.Write(images);
    spec.Write(fmasks);
    spec.Write(samplers);
}

bool StageSpecialization::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader spec{ar};

    spec.Read(start);
    spec.Read(runtime_info);

    std::string bits{};
    spec.Read(bits);
    if (bits.size() != MaxStageResources || bits.find_first_not_of("01") != std::string::npos) {
        throw Serialization::CorruptData{};
    }
    bitset = std::bitset<MaxStageResources>(bits);

    u64 fetch_data_size{};
    spec.Read(fetch_data_size);

    if (fetch_data_size) {
        Gcn::FetchShaderData fetch_data;
        fetch_data.Deserialize(ar);
        fetch_shader_data = fetch_data;
    }

    spec.Read(vs_attribs);
    spec.Read(buffers);
    spec.Read(images);
    spec.Read(fmasks);
    spec.Read(samplers);

    return true;
}

} // namespace Shader
