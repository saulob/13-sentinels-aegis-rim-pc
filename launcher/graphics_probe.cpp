#include "graphics_probe.h"

#include <cstdio>
#include <cstdlib>
#include <system_error>
#include <utility>

namespace tsr {
namespace {

constexpr std::chrono::milliseconds kPoll{50}, kEndWait{1000};
constexpr char kUpdateDriver[] = "Update your graphics driver and try again.";

int Since(std::chrono::steady_clock::time_point start) {
    return static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

PlayAnswer Judge(const ProbeResult& result, TsrRenderer::Choice choice) {
    const VulkanTrouble trouble = TroubleOf(result);
    if (trouble.cause.empty()) {
        // Usable, or the check itself could not run: the game then fails or starts as it always has.
        return {result.end == ProbeEnd::kCancelled ? PlayVerdict::kWait : PlayVerdict::kStart, {}, {}, {}};
    }
    if (choice == TsrRenderer::Auto) {
        return {PlayVerdict::kStart, {}, {}, trouble.cause};
    }
    return {PlayVerdict::kRefuse, trouble.cause, trouble.advice + " " + RendererAlternatives(), {}};
}

} // namespace

ProbeResult RunProbe(ProbeProcess& process, const std::string& token, std::chrono::milliseconds timeout,
                     const std::atomic<bool>& cancel) {
    const auto start = std::chrono::steady_clock::now();
    ProbeResult result;
    if (!process.Start(token)) {
        return result;
    }
    while (!process.WaitExit(kPoll)) {
        const bool cancelled = cancel.load();
        if (cancelled || std::chrono::steady_clock::now() - start >= timeout) {
            process.Kill();
            const bool ended = process.WaitExit(kEndWait);
            // It may have answered and ended by itself while the time ran out.
            if (!cancelled && ended && process.ExitCode() == 0 && TsrGpuProbe::Parse(process.Output(), token)) {
                break;
            }
            result.end = cancelled ? ProbeEnd::kCancelled : ProbeEnd::kTimedOut;
            result.ms = Since(start);
            return result;
        }
    }
    result.ms = Since(start);
    result.exit_code = process.ExitCode();
    auto report = TsrGpuProbe::Parse(process.Output(), token);
    if (result.exit_code != 0 || !report) {
        result.end = ProbeEnd::kCrashed;
        return result;
    }
    result.end = ProbeEnd::kAnswered;
    result.report = std::move(*report);
    return result;
}

VulkanTrouble TroubleOf(const ProbeResult& result) {
    switch (result.end) {
    case ProbeEnd::kAnswered:
        if (result.report.usable()) {
            return {};
        }
        return {result.report.cause.empty() ? "Vulkan cannot be used on this system." : result.report.cause,
                result.report.advice.empty() ? kUpdateDriver : result.report.advice};
    case ProbeEnd::kCrashed:
        return {"The graphics driver stopped while Vulkan was being checked.", kUpdateDriver};
    case ProbeEnd::kTimedOut:
        return {"The graphics driver did not answer the Vulkan check in time.", kUpdateDriver};
    default:
        return {};
    }
}

std::vector<std::string> DetectionLogLines(const ProbeResult& result) {
    char line[768];
    const TsrGpuProbe::Report& report = result.report;
    switch (result.end) {
    case ProbeEnd::kNotStarted:
        return {"graphics detection could not start"};
    case ProbeEnd::kCancelled:
        return {"graphics detection cancelled"};
    case ProbeEnd::kTimedOut:
        std::snprintf(line, sizeof(line), "graphics detection timed out after %d ms and was ended", result.ms);
        return {line};
    case ProbeEnd::kCrashed:
        std::snprintf(line, sizeof(line), "graphics detection failed after %d ms: exit code 0x%x%s", result.ms,
                      result.exit_code, result.exit_code ? "" : " with an unreadable answer");
        return {line};
    case ProbeEnd::kAnswered:
        break;
    }
    std::vector<std::string> lines;
    std::snprintf(line, sizeof(line),
                  "graphics detection answered in %d ms (loader %d, instance %d, devices %d): Vulkan loader %s, runtime %s, "
                  "required %s, instance %s, %zu device(s), %zu usable name(s)",
                  result.ms, report.loader_ms, report.instance_ms, report.devices_ms,
                  report.status == TsrGpuProbe::Status::NoLoader ? "missing" : "found",
                  report.runtime ? TsrGpuProbe::VersionText(report.runtime).c_str() : "unknown", TsrGpuProbe::kRequiredVersion,
                  report.instance.empty() ? "not tried" : report.instance.c_str(), report.devices.size(),
                  report.UsableNames().size());
    lines.emplace_back(line);
    for (const TsrGpuProbe::Device& device : report.devices) {
        std::snprintf(line, sizeof(line), "graphics device \"%s\": Vulkan %s, %s%s", device.name.c_str(),
                      TsrGpuProbe::VersionText(device.api).c_str(), device.missing.empty() ? "usable" : "not usable, lacks ",
                      device.missing.c_str());
        lines.emplace_back(line);
    }
    if (!report.usable()) {
        lines.push_back("Vulkan unavailable: " + report.cause);
    }
    return lines;
}

GraphicsDetection::GraphicsDetection(Options options) : options_(std::move(options)) {
    if (options_.marker && options_.marker->TakeInterrupted()) {
        state_ = State::kSkipped;
        Log("graphics detection skipped this time: the last one did not finish");
    }
}

void GraphicsDetection::Log(const std::string& line) const {
    if (options_.log) {
        options_.log(line);
    }
}

void GraphicsDetection::FrameShown(double seconds_since_shown, bool wanted) {
    if (frames_ < kProbeAfterFrames) {
        ++frames_;
    }
    if (wanted && state_ == State::kNotAsked && frames_ >= kProbeAfterFrames && seconds_since_shown >= kProbeAfterSeconds) {
        Begin();
    }
}

void GraphicsDetection::Begin() {
    if (state_ == State::kPending) {
        return;
    }
    if (options_.marker && !options_.marker->Mark()) {
        Log("graphics detection marker could not be written: an interrupted detection will not be remembered");
    }
    state_ = State::kPending;
    done_ = false;
    cancel_ = false;
    incoming_ = {};
    ++started_;
    Log("graphics detection started");
    try {
        // The process is started and waited for on one thread: on Linux it ends with the thread that started it.
        worker_ = std::thread([this, process = options_.spawn(), token = MakeProbeToken()] {
            incoming_ = RunProbe(*process, token, options_.timeout, cancel_);
            done_ = true;
        });
    } catch (const std::system_error&) {
        done_ = true;
    }
}

void GraphicsDetection::Finish() {
    if (worker_.joinable()) {
        worker_.join();
    }
    result_ = std::move(incoming_);
    state_ = State::kDone;
    // Kept after a crash or a hang, so that the next start does not ask on its own.
    if (options_.marker && result_.end != ProbeEnd::kCrashed && result_.end != ProbeEnd::kTimedOut &&
        !options_.marker->Clear()) {
        Log("graphics detection marker could not be removed");
    }
    for (const std::string& line : DetectionLogLines(result_)) {
        Log(line);
    }
}

void GraphicsDetection::Poll() {
    if (state_ == State::kPending && done_) {
        Finish();
    }
}

void GraphicsDetection::Wait() {
    if (state_ == State::kPending) {
        Finish();
    }
}

void GraphicsDetection::Shutdown() {
    if (state_ == State::kPending) {
        cancel_ = true;
        Finish();
    }
}

PlayAnswer GraphicsPlayCheck::Request(GraphicsDetection& detection, TsrRenderer::Choice choice) {
    if (waiting_) {
        return {};
    }
    if (!UsesVulkan(choice)) {
        return {PlayVerdict::kStart, {}, {}, {}};
    }
    const ProbeResult* result = detection.result();
    if (result && result->end == ProbeEnd::kAnswered && result->report.usable()) {
        return {PlayVerdict::kStart, {}, {}, {}};
    }
    // No usable answer yet: ask now, as a driver may have been installed or have recovered meanwhile.
    detection.Begin();
    waiting_ = true;
    return {};
}

PlayAnswer GraphicsPlayCheck::Update(GraphicsDetection& detection, TsrRenderer::Choice choice) {
    if (!waiting_) {
        return {};
    }
    if (!UsesVulkan(choice)) {
        waiting_ = false;
        return {PlayVerdict::kStart, {}, {}, {}};
    }
    detection.Poll();
    const ProbeResult* result = detection.result();
    if (!result) {
        return {};
    }
    waiting_ = false;
    return Judge(*result, choice);
}

const char* RendererAlternatives() {
#ifdef _WIN32
    return "You can also choose OpenGL or Direct3D 11 under Display > Renderer; they do not use Vulkan.";
#else
    return "You can also choose OpenGL under Display > Renderer; it does not use Vulkan.";
#endif
}

void SetAutoSkipVulkan(const std::string& reason) {
#ifdef _WIN32
    _putenv_s(TsrGpuProbe::kAutoSkipVulkanVariable, reason.c_str());
#else
    if (reason.empty()) {
        unsetenv(TsrGpuProbe::kAutoSkipVulkanVariable);
    } else {
        setenv(TsrGpuProbe::kAutoSkipVulkanVariable, reason.c_str(), 1);
    }
#endif
}

} // namespace tsr
