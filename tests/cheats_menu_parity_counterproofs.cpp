// Counterproofs of the cheat panel: each rule first finds nothing wrong, then the defect it is there for, built into a copy
// of the port's menu sources (cheats_menu_parity/defects.cmake).
#include "cheats_menu_parity/rules.h"

#include "announced.h"
#include "cheats_menu_parity/defects.h"

using namespace menus;

namespace {

template <typename Rule> void Detects(CheatsDefect defect, Rule&& rule, const char* problem) {
    cheats_defect = CHEATS_SOUND;
    const Problems sound = rule();
    const About before("without the defect: " + Shown(sound));
    CHECK(sound.empty());
    cheats_defect = defect;
    const Problems found = rule();
    cheats_defect = CHEATS_SOUND;
    const About after("with it: " + Shown(found));
    CHECK(found.contains(problem));
}

Problems At1080() { return Layout({"counterproof", {1920, 1080}, 472.5f}); }

constexpr Scenario kScenarios[] = {
    {1031, "F10 opens the Options menu's Cheats page, as it did", [] { Detects(CHEATS_OPENS_OPTIONS, Independent, "the panel is not drawn"); }},
    {1032, "the Options menu flashes before the panel", [] { Detects(CHEATS_OPTIONS_FIRST, Independent, "the first frame draws Options"); }},
    {1033, "the Options menu is drawn with the panel", [] { Detects(CHEATS_TWO_MENUS, Independent, "two menus are drawn"); }},
    {1034, "F1 opens over the panel", [] { Detects(CHEATS_OVER_THE_PANEL, BothMenus, "F1 opens over the panel"); }},
    {1035, "the panel in the middle", [] { Detects(CHEATS_CENTRED, At1080, "not at the top right"); }},
    {1036, "another scale", [] { Detects(CHEATS_SCALE, At1080, "wrong width"); }},
    {1037, "states out of line", [] { Detects(CHEATS_MISALIGNED, At1080, "a row is out of line"); }},
    {1038, "the port's accent in place of the gold", [] { Detects(CHEATS_PORT_ACCENT, At1080, "the border is not gold"); }},
    {1039, "F10 turns a cheat on", [] { Detects(CHEATS_ACTIVATES, Independent, "a cheat changes"); }},
    {1040, "a change in the game is written to the settings", [] { Detects(CHEATS_WRITES_SETTINGS, Independent, "the settings file changes"); }},
    {1041, "Meta-Chips without the question", [] { Detects(CHEATS_NO_QUESTION, Confirmation, "Meta-Chips are requested without a question"); }},
    {1042, "the question starts on the confirm answer", [] { Detects(CHEATS_CONFIRM_FIRST, Confirmation, "the question starts on the confirm answer"); }},
    {1043, "the game reads on before the panel's keys are let go", [] { Detects(CHEATS_NO_WAIT, Closing, "the game reads a key still held in the panel"); }},
    {1045, "the game reads on while Escape is still down", [] { Detects(CHEATS_ESCAPE_LEAKS, Closing, "Escape does not wait for its release"); }},
    {1046, "the outcome of an earlier request in a new panel", [] { Detects(CHEATS_OLD_OUTCOME, LateOutcome, "the panel tells of an earlier request"); }},
    {1044, "the press of F10 reaches the game", [] { Detects(CHEATS_PRESS_LEAKS, Independent, "the press reaches the game"); }},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("cheats menu parity, counterproofs", argc, argv);
}
