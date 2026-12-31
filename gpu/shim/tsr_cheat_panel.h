// SPDX-License-Identifier: GPL-2.0-or-later
// The F10 cheat panel, a window of its own in the top right corner. tsr_options_input.h owns when it opens and closes.
#pragma once

namespace TsrCheatPanel {

// What of the rest of the overlay the panel fits itself to.
struct Surroundings {
    float display_scale = 1.0f;  // the window's content scale (DPI)
    float counter_bottom = 0.0f; // of the frame counter in the top right corner; 0 without one
};

// Its state for a new opening, and after it has closed.
void OpenCheatMenu();
void CloseCheatMenu();
// Once per overlay frame while it is open and not closing. True when the controller's back button closes it.
bool CheatMenu(const Surroundings& around);
// Whether the panel was asking something, which this answers with Cancel.
bool CancelQuestion();

} // namespace TsrCheatPanel
