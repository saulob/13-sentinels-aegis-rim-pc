// The picture's shape on the Display page and, on the Graphics page, what shows more of the scenes in it.
#pragma once

#include "trg/launcher.h"
#include "tsr_displays.h"

namespace tsr {

// Aspect Ratio and Window size. A new shape, or a new display with Automatic, gives the window a size of that shape.
void AspectRatioRow(trg::Ui& ui, const Display* display);
void WindowSizeRow(trg::Ui& ui, const Display* display);
void MatchWindowSize(trg::SettingsStore& settings, const Display* display);

// True Ultrawide and True Aspect Ratio, each only for a shape it does something for.
void TrueViewRows(trg::Ui& ui, const Display* display, bool supported);

} // namespace tsr
