#include "cheats_page.h"

#include <string>
#include <vector>

#include <imgui.h>

#include "cheat_sites.h"
#include "cheats.h"
#include "page_scroll.h"

namespace tsr {
namespace {

constexpr char kIntro[] =
    "Every cheat is off until you turn it on. What you choose here applies each time the game starts. To change a cheat "
    "while you play, open the Options menu (F1, or L3 + R3) and go to its Cheats page: a change made there lasts until you "
    "close the game and is not saved here.";
constexpr char kActionHelp[] =
    " Only in the game: open the Options menu (F1, or L3 + R3) in a battle or in a menu that shows your Meta-Chips. It asks "
    "before it does anything.";
constexpr char kPermanentHelp[] = " What you gain stays in your save, even with the cheat off again.";

std::string HelpOf(const CheatInfo& cheat) {
    return std::string(cheat.description) + (cheat.kind == CHEAT_ACTION ? kActionHelp : "") + (cheat.permanent ? kPermanentHelp : "");
}

bool CheatRow(trg::Ui& ui, const CheatInfo& cheat) {
    const std::string help = HelpOf(cheat);
    if (cheat.kind == CHEAT_ACTION) {
        ui.RowLeft(cheat.name, help.c_str());
        ui.RowControl();
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("In the game only");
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

bool CheatsPage(trg::Ui& ui, const GameBuild* build) {
    const char* problem = CheatsProblem(build);
    ui.Help(kIntro);
    if (*problem) {
        ui.Spacer(4);
        ui.StatusCard(trg::Status::kAttention, "Cheats are unavailable", problem);
    }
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
