#include "aspect_rows.h"

#include <string>
#include <vector>

#include "localization/ui_text.h"
#include "options.h"
#include "settings.h"
#include "tsr_aspect.h"

namespace tsr {
namespace {

constexpr char kAspectHelp[] = "Sets the game's target rendering format and the Window size choices.";
constexpr char kWindowSizeHelp[] =
    "The game window's size in pixels in Windowed mode. The picture keeps its shape: other window shapes get black bars.";
constexpr char kTrueUltrawideHelp[] =
    "More of the 3D world at the sides, nothing cut or enlarged. Title, pictures and videos stay 16:9. 21:9, 32:9.";
constexpr char kTrueAspectRatioHelp[] =
    "Expands the vertical view while preserving the original proportions. Available with 16:10, 4:3 and 5:4.";

int SavedAspect(const trg::SettingsStore& settings) {
    return tsr_aspect_index(settings.Get(kDisplayAspectKey, kOriginalAspect).c_str());
}

void MatchWindowSize(trg::SettingsStore& settings, const Display* display) {
    const WindowSize current = SavedWindowSize(settings);
    const WindowSize matching = WindowSizeFor(SavedAspect(settings), display, current);
    if (matching != current) {
        settings.SetInt(kWindowWidthKey, matching.width);
        settings.SetInt(kWindowHeightKey, matching.height);
    }
}

} // namespace

void AspectRatioRow(trg::Ui& ui, const Display* display) {
    std::vector<trg::Option> options;
    for (const TsrAspect& aspect : tsr_aspects) {
        options.push_back({aspect.key, aspect.name});
    }
    if (ui.Combo("Aspect Ratio", kAspectHelp, kDisplayAspectKey, kOriginalAspect, options)) {
        MatchWindowSize(ui.settings(), display);
    }
}

void WindowSizeRow(trg::Ui& ui, const Display* display) {
    trg::SettingsStore& settings = ui.settings();
    ui.Row("Window size", kWindowSizeHelp);
    const WindowSize current = SavedWindowSize(settings);
    if (!ImGui::BeginCombo("##window_size", WindowSizeLabel(current).c_str())) {
        return;
    }
    for (const WindowSize size : WindowSizes(SavedAspect(settings))) {
        const bool selected = size == current;
        if (!selected && display && !WindowSizeFits(size, *display)) {
            continue;
        }
        if (ImGui::Selectable(WindowSizeLabel(size).c_str(), selected) && !selected) {
            settings.SetInt(kWindowWidthKey, size.width);
            settings.SetInt(kWindowHeightKey, size.height);
        }
    }
    ImGui::EndCombo();
}

void TrueViewRow(trg::Ui& ui) {
    trg::SettingsStore& settings = ui.settings();
    const TsrAspect& aspect = tsr_aspects[SavedAspect(settings)];
    const TsrAspectKind kind = tsr_aspect_kind(aspect.width, aspect.height);
    const bool taller = kind == TSR_ASPECT_TALLER;
    const char* const key = taller ? kTrueAspectRatioKey : kTrueUltrawideKey;
    const bool offered = kind != TSR_ASPECT_NONE;
    ui.Row(taller ? "True Aspect Ratio" : "True Ultrawide", taller ? kTrueAspectRatioHelp : kTrueUltrawideHelp);
    ImGui::BeginDisabled(!offered);
    // A choice the shape has no use for stays saved and shows as Off.
    const bool on = offered && settings.GetBool(key, false);
    if (const int picked = ui.Segmented(key, {"Off", "On"}, on); picked >= 0) {
        settings.SetBool(key, picked == 1);
    }
    ImGui::EndDisabled();
}

} // namespace tsr
