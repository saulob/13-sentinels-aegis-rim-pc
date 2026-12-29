// Counterproofs of the Cheats menu's key: each rule first finds nothing wrong, then the defect it is there for.
#include "cheats_hotkey_rules.h"

#include "announced.h"
#include "cheats_window_ultrawide_defects/hotkey_defects.h"

using namespace hotkey;
using defects::Defect;

namespace {

void Detects(Defect defect, Problems (*rule)(), const char* problem) {
    defects::active = Defect::kNone;
    const Problems sound = rule();
    const About before("without the defect: " + Shown(sound));
    CHECK(sound.empty());
    defects::active = defect;
    const Problems found = rule();
    defects::active = Defect::kNone;
    const About after("with it: " + Shown(found));
    CHECK(found.contains(problem));
}

constexpr Scenario kScenarios[] = {
    {821, "F10 ignored", [] { Detects(Defect::kIgnored, Opens, "does not open"); }},
    {822, "F10 turns a cheat on", [] { Detects(Defect::kTurnsOn, Opens, "changes a cheat"); }},
    {823, "a held F10 opens and closes", [] { Detects(Defect::kRepeats, HeldDown, "a repeat closes it"); }},
    {824, "the release reaches the game", [] { Detects(Defect::kReleaseLeaks, Opens, "the release reaches the game"); }},
    {825, "the closing press reaches the game", [] { Detects(Defect::kPressLeaks, Closes, "the closing key reaches the game"); }},
    {826, "the game reads on before the menu's keys are let go", [] { Detects(Defect::kNoWait, Closes, "the game reads a key still held in the menu"); }},
    {827, "the menu takes the key of a control", [] { Detects(Defect::kTakesOthersKey, Conflict, "the display mode loses its key"); }},
    {828, "the launcher's text stays at F10", [] { Detects(Defect::kFixedText, Description, "another key is not told"); }},
    {829, "presses between two frames are lost", [] { Detects(Defect::kOncePerFrame, Stalled, "does not close"); }},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("cheats menu key, counterproofs", argc, argv);
}
