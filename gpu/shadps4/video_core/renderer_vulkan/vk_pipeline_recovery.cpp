// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdio>
#include <utility>
#include <fmt/format.h>

#include "common/assert.h"
#include "video_core/renderer_vulkan/vk_pipeline_recovery.h"

namespace Vulkan {

using PipelineCachePolicy::FailureKind;

std::string ResultText(vk::Result result) {
    return fmt::format("{} ({})", vk::to_string(result), static_cast<s32>(result));
}

FailureKind ClassifyFailure(vk::Result result) {
    switch (result) {
    case vk::Result::eErrorDeviceLost:
        return FailureKind::DeviceLost;
    case vk::Result::eErrorOutOfHostMemory:
    case vk::Result::eErrorOutOfDeviceMemory:
        return FailureKind::OutOfMemory;
    default:
        return FailureKind::Refused;
    }
}

std::string DriverActivity::Describe() {
    return fmt::format("warm-up {}, {} driver compilations running",
                       warming_up ? "active" : "inactive", creating.load());
}

namespace {
void CountFailure(vk::Result result) {
    ++DriverActivity::failures;
    if (ClassifyFailure(result) == FailureKind::DeviceLost) {
        DriverActivity::device_lost = true;
    }
}

struct CountedCreation {
    CountedCreation() {
        ++DriverActivity::creating;
    }
    ~CountedCreation() {
        --DriverActivity::creating;
    }
};

const char* OriginText(const PipelineRequest& request) {
    return request.preloading ? "warm-up" : "on demand";
}
} // namespace

RecoveryLog& RecoveryLog::Instance() {
    static RecoveryLog log;
    return log;
}

void RecoveryLog::Write(std::string_view line) {
    if (sink) {
        sink(line);
        return;
    }
    std::printf("%.*s\n", int(line.size()), line.data());
    std::fflush(stdout);
}

void RecoveryLog::Note(std::string_view line) {
    std::scoped_lock lock{mutex};
    if (notes > MostNotes) {
        return;
    }
    if (notes++ == MostNotes) {
        Write("Pipeline recovery: further failures of this session are not listed");
        return;
    }
    Write(line);
}

void RecoveryLog::Fatal(std::string_view line) {
    std::function<void()> stop;
    {
        std::scoped_lock lock{mutex};
        Write(line);
        stop = stop_process;
    }
    stop ? stop() : assert_fail_impl();
}

void RecoveryLog::Redirect(std::function<void(std::string_view)> write, std::function<void()> stop) {
    std::scoped_lock lock{mutex};
    sink = std::move(write);
    stop_process = std::move(stop);
    notes = 0;
}

template <typename T>
T Require(vk::ResultValue<T>&& created, const PipelineRequest& request, std::string_view part) {
    if (created.result == vk::Result::eSuccess && created.value) {
        return std::move(created.value);
    }
    const auto result = created.result == vk::Result::eSuccess ? vk::Result::eErrorUnknown : created.result;
    CountFailure(result);
    throw PipelineCreationFailed{
        result, fmt::format("{} of {} pipeline {:#x} ({}) failed: {}{}; {}; {}", part, request.type,
                            request.key, OriginText(request), ResultText(result),
                            created.result == vk::Result::eSuccess ? " [null handle]" : "",
                            request.describe(), DriverActivity::Describe())};
}
template vk::UniqueDescriptorSetLayout Require(vk::ResultValue<vk::UniqueDescriptorSetLayout>&&,
                                               const PipelineRequest&, std::string_view);
template vk::UniquePipelineLayout Require(vk::ResultValue<vk::UniquePipelineLayout>&&,
                                          const PipelineRequest&, std::string_view);
template vk::UniquePipeline Require(vk::ResultValue<vk::UniquePipeline>&&, const PipelineRequest&,
                                    std::string_view);
template vk::ShaderModule Require(vk::ResultValue<vk::ShaderModule>&&, const PipelineRequest&,
                                  std::string_view);

vk::UniquePipeline CreateWithRetry(const PipelineRequest& request, std::string_view part,
                                   const CreatePipelineFn& create) {
    const auto attempt = [&](bool use_cache) {
        const CountedCreation counted;
        return Require(create(use_cache), request, part);
    };
    try {
        return attempt(true);
    } catch (const PipelineCreationFailed& error) {
        if (!PipelineCachePolicy::RetryWithoutCache(error.Kind())) {
            throw;
        }
        // Written before the second call: a driver that crashes in it leaves this line behind.
        RecoveryLog::Instance().Note(
            fmt::format("Pipeline recovery: {}; trying without the pipeline cache", error.what()));
    }
    auto pipeline = attempt(false);
    ++DriverActivity::recoveries;
    RecoveryLog::Instance().Note(
        fmt::format("Pipeline recovery: {} pipeline {:#x} created without the pipeline cache",
                    request.type, request.key));
    return pipeline;
}

void WorkerCaches::Create(vk::Device device_, u32 count) {
    device = device_;
    caches.clear();
    seeded = false;
    for (u32 i = 0; i < count; ++i) {
        auto [result, cache] = device.createPipelineCacheUnique({});
        if (result != vk::Result::eSuccess) {
            CountFailure(result);
            RecoveryLog::Instance().Note(
                fmt::format("Pipeline cache creation failed: {}; worker {} of {} compiles without a cache",
                            ResultText(result), i + 1, count));
        }
        caches.push_back(result == vk::Result::eSuccess ? std::move(cache) : vk::UniquePipelineCache{});
    }
}

bool WorkerCaches::Seed(vk::PipelineCache main) {
    std::scoped_lock lock{mutex};
    if (std::exchange(seeded, true)) {
        return !DriverActivity::device_lost;
    }
    for (u32 i = 0; i < Count(); ++i) {
        if (!caches[i]) {
            continue;
        }
        const auto result = device.mergePipelineCaches(*caches[i], main);
        if (result == vk::Result::eSuccess) {
            continue;
        }
        CountFailure(result);
        const auto failure = fmt::format("Pipeline cache merge failed: {}; seed, main cache into worker {} of {}; {}",
                                         ResultText(result), i + 1, Count(), DriverActivity::Describe());
        if (DriverActivity::device_lost) {
            RecoveryLog::Instance().Note(failure + "; the device is lost, nothing else is merged");
            return false;
        }
        // The destination of a failed merge is not used again.
        auto [empty_result, empty] = device.createPipelineCacheUnique({});
        const bool recreated = empty_result == vk::Result::eSuccess;
        caches[i] = recreated ? std::move(empty) : vk::UniquePipelineCache{};
        ++DriverActivity::recoveries;
        RecoveryLog::Instance().Note(failure + (recreated ? "; the worker starts with an empty cache"
                                                          : "; the worker compiles without a cache"));
    }
    return true;
}

bool WorkerCaches::MergeInto(vk::PipelineCache main) {
    std::scoped_lock lock{mutex};
    std::vector<vk::PipelineCache> sources;
    for (const auto& cache : caches) {
        if (cache) {
            sources.push_back(*cache);
        }
    }
    if (sources.empty() || DriverActivity::device_lost) {
        return !DriverActivity::device_lost;
    }
    const auto result = device.mergePipelineCaches(main, sources);
    if (result != vk::Result::eSuccess) {
        CountFailure(result);
        RecoveryLog::Instance().Note(
            fmt::format("Pipeline cache merge failed: {}; final, {} worker caches into the main one; {}; "
                        "their entries are left out",
                        ResultText(result), sources.size(), DriverActivity::Describe()));
    }
    return !DriverActivity::device_lost;
}

} // namespace Vulkan
