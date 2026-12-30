#include "cheats_page.h"

#include <string>
#include <vector>

#include <imgui.h>

#include "cheat_sites.h"
#include "cheats.h"
#include "localization/ui_text.h"
#include "options.h"
#include "page_scroll.h"

namespace tsr {
namespace {

constexpr char kIntro[] =
    "Every cheat is off until you turn it on. What you choose here applies each time the game starts. A change made while "
    "you play lasts until you close the game and is not saved here.";
constexpr char kActionHelp[] =
    " Only in the game: open the Cheats menu in a battle or in a menu that shows your Meta-Chips. It asks before it does "
    "anything.";
constexpr char kPermanentHelp[] = " What you gain stays in your save, even with the cheat off again.";

std::string HelpOf(const CheatInfo& cheat) {
    return Tr(std::string(cheat.description)) + TrValue(cheat.kind == CHEAT_ACTION ? kActionHelp : "") + TrValue(cheat.permanent ? kPermanentHelp : "");
}

bool CheatRow(trg::Ui& ui, const CheatInfo& cheat) {
    const std::string help = HelpOf(cheat);
    if (cheat.kind == CHEAT_ACTION) {
        ui.RowLeft(cheat.name, help.c_str());
        ui.RowControl();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("%s", Tr("In the game only"));
        ImGui::PopTextWrapPos();
        return false;
    }
    if (cheat.kind == CHEAT_SWITCH) {
        return ui.Toggle(cheat.name, help.c_str(), cheat.key, false, "Off", "On");
    }
    std::vector<trg::Option> options;
    for (int i = 0; i < cheat.value_count; ++i) {
        options.push_back({std::to_string(cheat.values[i]), cheat_value_name(cheat.id, cheat.values[i])});
    }
    return ui.Combo(cheat.name, help.c_str(), cheat.key, "0", options);
}

} // namespace

const char* CheatsProblem(const GameBuild* build) {
    if (!build) {
        return "Install a supported version of the game to use cheats: see the Play page.";
    }
    return cheat_sites_known(CodeBuildKey(*build).c_str()) ? "" : "Cheats are not available for the installed version of the game.";
}

std::string CheatsInGame(const trg::SettingsStore& settings) {
    const std::string key = KeyDisplayName(SavedKey(settings, TSR_KEY_HOTKEY_CHEATS));
    const std::string other = KeyTakenBy(settings, TSR_KEY_HOTKEY_CHEATS);
    if (!other.empty()) {
        return key + Tr(" is also the key of ") + Tr(other) +
               Tr(", so it does not open the Cheats menu: choose another key on the Controls page, under Port hotkeys. You can "
                  "access Cheats from the Options menu with F1 or L3 + R3 on a controller.");
    }
    return Tr("Press ") + key +
           Tr(" while playing to open or close the Cheats menu. You can also access Cheats from the Options menu with F1 or "
              "L3 + R3 on a controller.");
}

bool CheatsPage(trg::Ui& ui, const GameBuild* build) {
    const char* problem = CheatsProblem(build);
    if (*problem) {
        ui.StatusCard(trg::Status::kAttention, "Cheats are unavailable", problem);
    } else {
        const bool taken = !KeyTakenBy(ui.settings(), TSR_KEY_HOTKEY_CHEATS).empty();
        ui.StatusCard(taken ? trg::Status::kAttention : trg::Status::kReady, "Cheats menu in the game",
                      CheatsInGame(ui.settings()).c_str());
    }
    ui.Spacer(4);
    ui.Help(kIntro);
    bool changed = false;
    ImGui::BeginDisabled(*problem != '\0');
    for (int category = 0; category < CHEAT_CATEGORY_COUNT; ++category) {
        ui.Heading(cheat_category_name(static_cast<CheatCategory>(category)));
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            const CheatInfo& cheat = *cheat_info(static_cast<CheatId>(id));
            if (cheat.category == category) {
                changed = CheatRow(ui, cheat) || changed;
            }
        }
        ui.EndRows();
    }
    ImGui::EndDisabled();
    ui.Spacer(8);
    if (ui.ConfirmRow("Turn off every cheat", "Experience and Meta-Chips you already gained stay.", "Turn all off",
                      "Turn every cheat off?", "Turn off")) {
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            if (const char* key = cheat_info(static_cast<CheatId>(id))->key) {
                ui.settings().Set(key, "0");
            }
        }
        ui.SetStatus("Every cheat is off. Save or press Play to keep it.", 6.0);
        changed = true;
    }
    ui.EndRows();
    KeepFocusInView();
    return changed;
}

} // namespace tsr
