// The launcher's Vulkan detection: when it runs, what it found and what PLAY may do with it. No UI and no Vulkan.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "gpu_probe_process.h"
#include "instance_marker.h"
#include "tsr_gpu_probe.h"
#include "tsr_renderer.h"

namespace tsr {

enum class ProbeEnd { kNotStarted, kAnswered, kCrashed, kTimedOut, kCancelled };

struct ProbeResult {
    ProbeEnd end = ProbeEnd::kNotStarted;
    TsrGpuProbe::Report report; // of an answered detection
    std::uint32_t exit_code = 0;
    int ms = 0;
};

// A driver's first start after an update takes seconds; one that takes this long is not answering.
inline constexpr std::chrono::milliseconds kProbeTimeout{15000};
inline constexpr char kProbeMarkerName[] = "gpu_probe";
inline constexpr int kProbeAfterFrames = 3;
inline constexpr double kProbeAfterSeconds = 0.5;

ProbeResult RunProbe(ProbeProcess& process, const std::string& token, std::chrono::milliseconds timeout,
                     const std::atomic<bool>& cancel);

struct VulkanTrouble {
    std::string cause, advice; // both empty when Vulkan can be used, or when nothing is known
};
VulkanTrouble TroubleOf(const ProbeResult& result);

std::vector<std::string> DetectionLogLines(const ProbeResult& result);

// One detection at a time, on a thread of its own; every method is for the thread that draws.
class GraphicsDetection {
public:
    struct Options {
        std::function<std::unique_ptr<ProbeProcess>()> spawn;
        std::optional<InstanceMarkers> marker; // none: an interrupted detection is not remembered
        std::chrono::milliseconds timeout = kProbeTimeout;
        std::function<void(const std::string&)> log;
    };
    enum class State { kNotAsked, kSkipped, kPending, kDone };

    // A marker whose launcher is gone means it ended while asking: this start does not ask on its own.
    // Markers of launchers still running are left alone.
    explicit GraphicsDetection(Options options);
    ~GraphicsDetection() { Shutdown(); }
    GraphicsDetection(const GraphicsDetection&) = delete;
    GraphicsDetection& operator=(const GraphicsDetection&) = delete;

    State state() const { return state_; }
    const ProbeResult* result() const { return state_ == State::kDone ? &result_ : nullptr; }
    int started() const { return started_; }

    // Once per shown frame: the first detection starts when the window has been up for a moment.
    void FrameShown(double seconds_since_shown, bool wanted);
    void Begin();
    // Takes a finished detection.
    void Poll();
    void Wait();
    // Ends a detection that is still running.
    void Shutdown();

private:
    void Log(const std::string& line) const;
    void Finish();

    Options options_;
    State state_ = State::kNotAsked;
    ProbeResult result_, incoming_;
    std::thread worker_;
    std::atomic<bool> done_{false}, cancel_{false};
    int frames_ = 0, started_ = 0;
};

enum class PlayVerdict { kStart, kWait, kRefuse };

struct PlayAnswer {
    PlayVerdict verdict = PlayVerdict::kWait;
    std::string cause, advice; // of a refusal
    std::string skip_vulkan;   // why Auto must not ask Vulkan again in the game
};

// PLAY against the renderer setting. OpenGL and Direct3D 11 never wait for Vulkan.
class GraphicsPlayCheck {
public:
    PlayAnswer Request(GraphicsDetection& detection, TsrRenderer::Choice choice);
    // Call while waiting(): the renderer may have been changed meanwhile.
    PlayAnswer Update(GraphicsDetection& detection, TsrRenderer::Choice choice);
    bool waiting() const { return waiting_; }

private:
    bool waiting_ = false;
};

inline bool UsesVulkan(TsrRenderer::Choice choice) {
    return choice == TsrRenderer::Vulkan || choice == TsrRenderer::Auto;
}

// What to choose instead of Vulkan on this platform; nothing is said about whether it will run.
const char* RendererAlternatives();

// Hands the game started from here a reason for Auto to leave Vulkan alone; an empty one clears it.
void SetAutoSkipVulkan(const std::string& reason);

} // namespace tsr
