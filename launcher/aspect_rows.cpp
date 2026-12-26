#include "aspect_rows.h"

#include <string>
#include <vector>

#include "localization/ui_text.h"
#include "options.h"
#include "settings.h"
#include "tsr_aspect.h"

namespace tsr {
namespace {

constexpr char kAspectHelp[] =
    "The shape of the game window, and the one True Ultrawide and True Aspect Ratio on the Graphics page show the game in. "
    "Automatic uses the display's own, such as 3440 x 1440. Applies the next time the game starts.";
constexpr char kWindowSizeHelp[] =
    "The game window's size in pixels in Windowed mode. The picture keeps its shape: other window shapes get black bars.";
constexpr char kTrueUltrawideHelp[] =
    "Experimental. On a wide Aspect Ratio, shows more of the scenes to the left and right. Characters, menus and text keep "
    "their size and shape. Menus, videos and illustrations stay 16:9 in the middle. Applies the next time the game starts.";
constexpr char kTrueAspectRatioHelp[] =
    "Experimental. On 16:10, 4:3 and 5:4, shows more of the scenes above and below instead of black bars. Menus, videos and "
    "illustrations stay 16:9 in the middle. Applies the next time the game starts.";

int SavedAspect(const trg::SettingsStore& settings) {
    return tsr_aspect_index(settings.Get(kDisplayAspectKey, kOriginalAspect).c_str());
}

void SetWindowSize(trg::SettingsStore& settings, WindowSize size) {
    settings.SetInt(kWindowWidthKey, size.width);
    settings.SetInt(kWindowHeightKey, size.height);
}

} // namespace

void MatchWindowSize(trg::SettingsStore& settings, const Display* display) {
    const WindowSize current = SavedWindowSize(settings);
    const WindowSize matching = WindowSizeFor(SavedAspect(settings), display, current);
    if (matching != current) {
        SetWindowSize(settings, matching);
    }
}

void AspectRatioRow(trg::Ui& ui, const Display* display) {
    trg::SettingsStore& settings = ui.settings();
    std::vector<trg::Option> options;
    for (const TsrAspect& aspect : tsr_aspects) {
        options.push_back({aspect.key, aspect.name});
    }
    if (ui.Combo("Aspect Ratio", kAspectHelp, kDisplayAspectKey, kOriginalAspect, options)) {
        MatchWindowSize(settings, display);
    }
    const TsrAspectKind kind = PictureKind(settings, display);
    if (kind == TSR_ASPECT_WIDER && !settings.GetBool(kTrueUltrawideKey, false)) {
        ui.Help("The scenes stay 16:9, with black bars, until True Ultrawide is on (Graphics page).");
    } else if (kind == TSR_ASPECT_TALLER && !settings.GetBool(kTrueAspectRatioKey, false)) {
        ui.Help("The scenes stay 16:9, with black bars, until True Aspect Ratio is on (Graphics page).");
    }
}

void WindowSizeRow(trg::Ui& ui, const Display* display) {
    trg::SettingsStore& settings = ui.settings();
    ui.Row("Window size", kWindowSizeHelp);
    const WindowSize current = SavedWindowSize(settings);
    if (!ImGui::BeginCombo("##window_size", WindowSizeLabel(current).c_str())) {
        return;
    }
    for (const WindowSize size : WindowSizes(SavedAspect(settings), display)) {
        const bool selected = size == current;
        if (!selected && display && !WindowSizeFits(size, *display)) {
            continue;
        }
        if (ImGui::Selectable(WindowSizeLabel(size).c_str(), selected) && !selected) {
            SetWindowSize(settings, size);
        }
    }
    ImGui::EndCombo();
}

void TrueViewRows(trg::Ui& ui, const Display* display, bool supported) {
    if (!supported) {
        return;
    }
    const TsrAspectKind kind = PictureKind(ui.settings(), display);
    ImGui::BeginDisabled(kind != TSR_ASPECT_WIDER);
    ui.Toggle("True Ultrawide", kTrueUltrawideHelp, kTrueUltrawideKey, false, "Off", "On");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(kind != TSR_ASPECT_TALLER);
    ui.Toggle("True Aspect Ratio", kTrueAspectRatioHelp, kTrueAspectRatioKey, false, "Off", "On");
    ImGui::EndDisabled();
    if (kind == TSR_ASPECT_NONE) {
        ui.Help("Both need an Aspect Ratio other than 16:9 (Display page).");
    }
}

} // namespace tsr
