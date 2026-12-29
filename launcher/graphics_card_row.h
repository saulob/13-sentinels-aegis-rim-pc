// The Graphics card row of the Display page.
#pragma once

#include <string>
#include <vector>

#include "graphics_probe.h"
#include "trg/settings.h"

namespace tsr {

struct GraphicsCard {
    std::string name;
    std::string reason; // why it cannot be chosen; empty for a usable card
    int count = 1;      // cards of this name
};

// One entry per name, as the setting stores a name; a name is usable when any card of it is.
std::vector<GraphicsCard> GraphicsCards(const TsrGpuProbe::Report& report);

std::string GraphicsCardLabel(const GraphicsCard& card);

// What the row says beside or instead of the list, one paragraph each.
std::vector<std::string> GraphicsCardNotes(const GraphicsDetection& detection, const std::string& saved,
                                           TsrRenderer::Choice choice);

// The control after the row's label. A saved card that is not there stays saved.
void GraphicsCardControl(trg::SettingsStore& settings, GraphicsDetection& detection, TsrRenderer::Choice choice);

} // namespace tsr
