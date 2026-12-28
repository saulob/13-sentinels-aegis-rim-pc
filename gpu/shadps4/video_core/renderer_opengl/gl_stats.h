// SPDX-License-Identifier: GPL-2.0-or-later
// What the renderer did, in totals for the log; free of GL calls so it can be tested headless.
#pragma once

#include <atomic>
#include <chrono>
#include <string>
#include <fmt/format.h>

#include "common/types.h"

namespace OpenGL {

/// Written by the render thread alone and read by any, so an increment needs no locked instruction.
class Counter {
public:
    void Add(u64 amount = 1) {
        value.store(value.load(std::memory_order_relaxed) + amount, std::memory_order_relaxed);
    }
    void Raise(u64 other) {
        if (other > value.load(std::memory_order_relaxed)) {
            value.store(other, std::memory_order_relaxed);
        }
    }
    operator u64() const {
        return value.load(std::memory_order_relaxed);
    }

private:
    std::atomic<u64> value{};
};

struct RenderStats {
    Counter frames, frame_us, longest_frame_us, slow_frames;
    Counter draws, submitted, refused, recovered, refused_us, unexplained;
    Counter stages, programs, failed_programs, build_us, programs_found, program_switches;
    Counter uploads, readbacks, fence_waits, fence_wait_us;
};

inline RenderStats render_stats;

class Stopwatch {
public:
    [[nodiscard]] u64 Microseconds() const {
        return u64(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
    }

private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point start = Clock::now();
};

constexpr u64 SlowFrameMicroseconds = 100'000;
constexpr u64 FirstTotalsFrame = 600;

inline void CountFrame(RenderStats& stats, u64 microseconds) {
    stats.frames.Add();
    stats.frame_us.Add(microseconds);
    stats.longest_frame_us.Raise(microseconds);
    stats.slow_frames.Add(microseconds > SlowFrameMicroseconds);
}

/// Totals go to the log at frames 600, 2400, 9600...: a few lines for a session of any length.
constexpr bool TotalsAreDue(u64 frames) {
    u64 due = FirstTotalsFrame;
    while (due < frames) {
        due *= 4;
    }
    return due == frames;
}

/// What the renderer did so far, to the log; nothing before the first frame or with another renderer.
void LogRenderTotals();

inline std::string TotalsText(const RenderStats& stats, const char* renderer, int picture_width, int picture_height,
                              int window_width, int window_height) {
    const u64 frames = stats.frames;
    const auto ms = [](u64 microseconds) { return double(microseconds) / 1000.0; };
    return fmt::format(
        "{0}: totals after {1} frames (CPU time, not GPU time): {2:.1f} ms a frame, longest {3:.0f} ms, {4} over 100 ms; "
        "picture {5}x{6}, window {7}x{8}\n"
        "{0}: totals: {9} draws, {10} submitted, {11} known refused by the driver in {12:.0f} ms, {13} recovered, {14} errors of unknown origin\n"
        "{0}: totals: {15} programs of {16} stages built in {17:.0f} ms, {18} failed, found again {19} times, switched {20} "
        "times; {21} texture uploads, {22} readbacks, {23} fence waits in {24:.0f} ms\n",
        renderer, frames, frames ? ms(stats.frame_us) / double(frames) : 0.0, ms(stats.longest_frame_us),
        u64(stats.slow_frames), picture_width, picture_height, window_width, window_height, u64(stats.draws),
        u64(stats.submitted), u64(stats.refused), ms(stats.refused_us), u64(stats.recovered), u64(stats.unexplained),
        u64(stats.programs), u64(stats.stages), ms(stats.build_us), u64(stats.failed_programs),
        u64(stats.programs_found), u64(stats.program_switches), u64(stats.uploads), u64(stats.readbacks),
        u64(stats.fence_waits), ms(stats.fence_wait_us));
}

} // namespace OpenGL
