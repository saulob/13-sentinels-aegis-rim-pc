// SPDX-License-Identifier: GPL-2.0-or-later
// tsr: what happens when the driver refuses a pipeline or a pipeline cache merge.

#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "common/types.h"
#include "video_core/pipeline_cache_policy.h"
#include "video_core/renderer_vulkan/vk_common.h"

namespace Vulkan {

/// "ErrorUnknown (-13)".
std::string ResultText(vk::Result result);
PipelineCachePolicy::FailureKind ClassifyFailure(vk::Result result);

/// A pipeline, or something it is made of, could not be created.
struct PipelineCreationFailed : std::runtime_error {
    PipelineCreationFailed(vk::Result result_, const std::string& message)
        : std::runtime_error{message}, result{result_} {}
    PipelineCachePolicy::FailureKind Kind() const {
        return ClassifyFailure(result);
    }
    vk::Result result;
};

/// What the driver is doing for the pipeline cache, for its diagnostics.
struct DriverActivity {
    static inline std::atomic<u32> creating{0};
    static inline std::atomic<bool> warming_up{false};
    static inline std::atomic<bool> device_lost{false};
    static inline std::atomic<u32> failures{0};
    static inline std::atomic<u32> recoveries{0};

    static std::string Describe();
};

/// Pipeline failures and what was done about them, on standard output, which a Bug Report carries.
class RecoveryLog {
public:
    static constexpr u32 MostNotes = 24;

    static RecoveryLog& Instance();

    /// From any thread; only the first MostNotes of a session are written.
    void Note(std::string_view line);
    /// Always written, then the process stops with the renderer's exit code.
    void Fatal(std::string_view line);

    /// Tests only; an empty function restores the default.
    void Redirect(std::function<void(std::string_view)> write, std::function<void()> stop);

private:
    void Write(std::string_view line);

    std::mutex mutex;
    std::function<void(std::string_view)> sink;
    std::function<void()> stop_process;
    u32 notes{};
};

struct PipelineRequest {
    const char* type; ///< "graphics" or "compute"
    bool preloading;  ///< for the warm-up, not for a draw
    u64 key;
    std::function<std::string()> describe; ///< called only after a failure
};

/// The value of `created`, or PipelineCreationFailed naming `part`. A null handle is a failure
/// whatever the driver says.
template <typename T>
T Require(vk::ResultValue<T>&& created, const PipelineRequest& request, std::string_view part);

using CreatePipelineFn = std::function<vk::ResultValue<vk::UniquePipeline>(bool use_cache)>;

/// Calls `create` with the shared pipeline cache, and once more without it when the driver refused.
vk::UniquePipeline CreateWithRetry(const PipelineRequest& request, std::string_view part,
                                   const CreatePipelineFn& create);

/// Runs `make` in a slot of `gate`. A failure is followed by at most one more try, alone:
/// `before_retry(error)` has to make the gate serial. `worked_alone()` tells that builds in parallel
/// were what the driver refused.
template <typename Make, typename BeforeRetry, typename WorkedAlone>
auto BuildWithRecovery(PipelineCachePolicy::BuildGate& gate, PipelineCachePolicy::BuildGate::Kind origin,
                       Make&& make, BeforeRetry&& before_retry, WorkedAlone&& worked_alone) {
    using namespace PipelineCachePolicy;
    bool refused_in_parallel = false;
    for (bool retried = false;; retried = true) {
        bool overlapped = false;
        try {
            const BuildGate::Slot slot{gate, origin};
            try {
                auto pipeline = make();
                if (refused_in_parallel) {
                    worked_alone();
                }
                return pipeline;
            } catch (...) {
                overlapped = slot.Overlapped();
                throw;
            }
        } catch (const PipelineCreationFailed& error) {
            if (retried || !RetryAlone(error.Kind(), origin, overlapped)) {
                throw;
            }
            refused_in_parallel = overlapped && error.Kind() == FailureKind::Refused;
            before_retry(error);
        }
    }
}

/// The compiler threads' own pipeline caches. None of them is required: a thread without one
/// compiles without a cache.
class WorkerCaches {
public:
    void Create(vk::Device device, u32 count);
    /// Copies `main` into every worker's cache, once. Not while a worker uses its cache. False when
    /// the device was lost.
    bool Seed(vk::PipelineCache main);
    /// Not while anything uses `main` or a worker still compiles. False when the device was lost.
    bool MergeInto(vk::PipelineCache main);

    vk::PipelineCache Get(u32 worker) const {
        return worker < caches.size() ? *caches[worker] : vk::PipelineCache{};
    }
    u32 Count() const {
        return u32(caches.size());
    }

private:
    vk::Device device;
    std::vector<vk::UniquePipelineCache> caches;
    std::mutex mutex;
    bool seeded{};
};

} // namespace Vulkan
