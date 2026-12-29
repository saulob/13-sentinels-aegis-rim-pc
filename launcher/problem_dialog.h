// The window's explanation of why the game cannot start, drawn with Dear ImGui: no system dialog, no Vulkan.
#pragma once

#include <string>

#include "trg/launcher.h"

namespace tsr {

class ProblemDialog {
public:
    // A headline replaces the one saying the port cannot run here.
    void Show(std::string cause, std::string advice, std::string headline = {});
    bool open() const { return open_; }

    // Call every frame between BeginFrame and EndFrame; the dialog is modal while it is open.
    void Draw(const trg::Fonts& fonts, const trg::Theme& theme);

private:
    std::string cause_;
    std::string advice_;
    std::string headline_;
    bool open_ = false;
    bool opened_ = false;
};

} // namespace tsr
