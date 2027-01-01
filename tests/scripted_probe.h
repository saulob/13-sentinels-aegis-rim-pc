// A detection process that only exists in this test: what it says, how it ends and after how long.
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <utility>

#include "gpu_probe_process.h"
#include "tsr_gpu_probe.h"

struct Script {
    TsrGpuProbe::Report report;
    std::uint32_t exit_code = 0;
    std::chrono::milliseconds lasts{0};
    bool starts = true;
    bool ends_as_time_runs_out = false; // by itself, before it can be ended
};

class ScriptedProbe final : public tsr::ProbeProcess {
public:
    explicit ScriptedProbe(Script script) : script_(std::move(script)) {}
    bool Start(const std::string& token) override {
        output_ = TsrGpuProbe::Format(script_.report, token);
        start_ = std::chrono::steady_clock::now();
        return script_.starts;
    }
    bool WaitExit(std::chrono::milliseconds wait) override {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(start_ + script_.lasts -
                                                                                std::chrono::steady_clock::now());
        if (killed_ || left <= std::chrono::milliseconds::zero()) {
            return true;
        }
        std::this_thread::sleep_for(std::min(wait, left));
        return std::chrono::steady_clock::now() >= start_ + script_.lasts;
    }
    void Kill() override {
        killed_ = true;
        const bool ended = script_.ends_as_time_runs_out || std::chrono::steady_clock::now() >= start_ + script_.lasts;
        if (!ended) {
            output_.clear();
            script_.exit_code = 137;
        }
    }
    std::uint32_t ExitCode() const override { return script_.exit_code; }
    const std::string& Output() const override { return output_; }

private:
    Script script_;
    std::string output_;
    std::chrono::steady_clock::time_point start_;
    bool killed_ = false;
};
