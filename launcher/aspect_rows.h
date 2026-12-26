// The picture's shape on the Display page and what shows more of the scenes in it.
#pragma once

#include "trg/launcher.h"
#include "tsr_displays.h"

namespace tsr {

// A new shape gives the window a size of that shape.
void AspectRatioRow(trg::Ui& ui, const Display* display);
void WindowSizeRow(trg::Ui& ui, const Display* display);

// One row under Aspect Ratio: True Aspect Ratio for a taller shape, else True Ultrawide, which 16:9 leaves disabled.
void TrueViewRow(trg::Ui& ui);

} // namespace tsr
