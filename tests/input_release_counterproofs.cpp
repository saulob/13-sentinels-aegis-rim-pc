// Counterproofs of the input around the menus: each rule first finds nothing wrong, then the defect it is there for, built into
// a copy of the port's input sources (input_release/defects.cmake).
#include "input_release/rules.h"

#include "announced.h"
#include "input_release/defects.h"

using namespace release;

int input_defect = INPUT_SOUND;

namespace {

template <InputDefect defect, Problems (*rule)()> void Detects(const char* problem) {
    input_defect = INPUT_SOUND;
    const Problems sound = rule();
    const About before("without the defect: " + Shown(sound));
    CHECK(sound.empty());
    input_defect = defect;
    const Problems found = rule();
    input_defect = INPUT_SOUND;
    const About after("with it: " + Shown(found));
    CHECK(found.contains(problem));
}

constexpr Scenario kScenarios[] = {
    {1221, "the second of the pair to come up is a press for the game", [] { Detects<INPUT_HALF_CHORD, StickPair>("the pair reaches the game"); }},
    {1222, "the first of the pair to go down is a press for the game", [] { Detects<INPUT_AT_ONCE, StickPair>("the pair reaches the game"); }},
    {1223, "one held input blocks all others", [] { Detects<INPUT_ALL_OR_NOTHING, OneByOne>("another press is blocked"); }},
    {1224, "a menu the game did not read during", [] { Detects<INPUT_ONLY_WHILE_READ, UnreadMenu>("a held input reaches the game"); }},
    {1225, "what is held after a second reaches the game", [] { Detects<INPUT_NOT_HIDDEN, LongHeld>("a held input reaches the game"); }},
    {1226, "a stick held in the menu moves the player", [] { Detects<INPUT_ANALOG_LEAKS, LongHeld>("a held input reaches the game"); }},
    {1227, "a menu waits for a release that never comes", [] { Detects<INPUT_NO_TIMEOUT, HeldMouse>("the menu never closes"); }},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("input around the menus, counterproofs", argc, argv);
}
