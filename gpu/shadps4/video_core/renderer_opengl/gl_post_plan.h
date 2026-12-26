// SPDX-License-Identifier: GPL-2.0-or-later
// Which picture passes run on a frame; free of GL calls so it can be tested headless.
#pragma once

#include "tsr_graphics.h"
#include "tsr_picture.h"

namespace OpenGL {

struct PostPlan {
    bool smaa{};
    bool fsr{}; ///< EASU, which also feeds RCAS at the same size
    bool rcas{};
    int width{}, height{}; ///< the finished picture

    [[nodiscard]] bool Any() const {
        return smaa || fsr;
    }
};

/// The decisions of the Vulkan presenter for the same settings, image and window.
inline PostPlan PlanPicture(bool smaa, bool fsr1, bool rcas, int image_width, int image_height, int window_width,
                            int window_height) {
    PostPlan plan{.smaa = smaa, .width = image_width, .height = image_height};
    if (image_width <= 0 || image_height <= 0 || window_width <= 0 || window_height <= 0) {
        return plan;
    }
    const TsrPicture::Area shown = TsrPicture::Fit(image_width, image_height, window_width, window_height);
    if (TsrGraphics::FsrPassRuns(fsr1, rcas, image_width, image_height, shown.width, shown.height)) {
        plan.fsr = true;
        plan.rcas = rcas;
        plan.width = shown.width;
        plan.height = shown.height;
    }
    return plan;
}

} // namespace OpenGL
