// Chosen defects for the LauncherNoVulkan counterproofs. The copies of launcher.cpp and host.cpp the counterproofs are
// built from include this first (-include, with TSR_DEFECTIVE_COPY); with no defect chosen each call is the product's.
#pragma once

#include <functional>
#include <string_view>
#include <vector>

// Everything that declares a replaced name, before the names are replaced.
#include "graphics_card_row.h"
#include "graphics_probe.h"
#include "launcher_renderer.h"
#include "play_gate.h"
#include "tsr_renderer.h"

namespace defect {

inline int active = 0;                // the counterproof's scenario number
inline std::function<void()> release; // 220: lets go of what the detection is using
inline bool Is(int number) {
    return active == number;
}

} // namespace defect

namespace TsrRenderer {

inline Choice DefectiveParseChoice(std::string_view text) {
    return defect::Is(203) ? Vulkan : ParseChoice(text);
}

} // namespace TsrRenderer

namespace tsr {

class DefectivePlayCheck {
public:
    PlayAnswer Request(GraphicsDetection& detection, TsrRenderer::Choice choice) {
        requested_ = choice;
        return Altered(detection, real_.Request(detection, Seen(choice)));
    }
    PlayAnswer Update(GraphicsDetection& detection, TsrRenderer::Choice choice) {
        if (defect::Is(204)) {
            choice = requested_; // the setting as it was when PLAY was pressed
        }
        if (defect::Is(218) && real_.waiting()) {
            detection.Wait();
        }
        return Altered(detection, real_.Update(detection, Seen(choice)));
    }
    bool waiting() const { return real_.waiting(); }

private:
    static TsrRenderer::Choice Seen(TsrRenderer::Choice choice) {
        const bool without_vulkan = choice == TsrRenderer::OpenGL || choice == TsrRenderer::Direct3D11;
        return defect::Is(208) && without_vulkan ? TsrRenderer::Vulkan : choice;
    }
    static PlayAnswer Altered(const GraphicsDetection& detection, PlayAnswer answer) {
        const ProbeResult* result = detection.result();
        const bool cancelled = result && result->end == ProbeEnd::kCancelled;
        if ((defect::Is(216) && cancelled) || (defect::Is(219) && answer.verdict == PlayVerdict::kRefuse)) {
            answer.verdict = PlayVerdict::kStart;
        }
        return answer;
    }

    GraphicsPlayCheck real_;
    TsrRenderer::Choice requested_ = TsrRenderer::Vulkan;
};

class DefectiveDetection : public GraphicsDetection {
public:
    using GraphicsDetection::GraphicsDetection;
    void Shutdown() {
        if (defect::Is(220) && defect::release) {
            defect::release();
        }
        GraphicsDetection::Shutdown();
    }
};

// 205: notices that it has started only at the second PLAY.
class DefectivePlayGate {
public:
    PlayRequest Request(bool busy, bool files_ready, const std::function<bool()>& save) {
        if (!defect::Is(205)) {
            return real_.Request(busy, files_ready, save);
        }
        ++accepted_;
        save();
        return PlayRequest::kStarting;
    }
    bool starting() const { return defect::Is(205) ? accepted_ >= 2 : real_.starting(); }
    void Cancel() {
        accepted_ = 0;
        real_.Cancel();
    }

private:
    PlayGate real_;
    int accepted_ = 0;
};

inline std::vector<RendererAttempt> DefectiveRendererAttempts(bool windows, bool recovering,
                                                              std::string_view video_driver) {
    if (defect::Is(209)) {
        return LauncherRendererAttempts(false, false, video_driver);
    }
    std::vector<RendererAttempt> attempts = LauncherRendererAttempts(windows, recovering, video_driver);
    if (defect::Is(210)) {
        std::erase_if(attempts, [](const RendererAttempt& attempt) { return attempt.framebuffer_hint != nullptr; });
        if (attempts.empty()) {
            attempts.push_back({"opengl", nullptr});
        }
    }
    return attempts;
}

} // namespace tsr

#ifdef TSR_DEFECTIVE_COPY
#define GraphicsPlayCheck DefectivePlayCheck
#define GraphicsDetection DefectiveDetection
#define PlayGate DefectivePlayGate
#define ParseChoice DefectiveParseChoice
#define LauncherRendererAttempts DefectiveRendererAttempts
#endif
