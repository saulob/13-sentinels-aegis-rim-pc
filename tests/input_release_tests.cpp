// The game's input around the port's menus: the L3 + R3 chord, what is held as a menu closes, lost controllers and lost focus.
#include "input_release/rules.h"

#include "announced.h"

using namespace release;

namespace {

template <Problems (*rule)()> void Sound() {
    const Problems problems = rule();
    const About wrong("wrong: " + Shown(problems));
    CHECK(problems.empty());
}

constexpr Scenario kScenarios[] = {
    {1201, "L3 and R3 in every order, together and apart, never reach the game as a pair", Sound<StickPair>},
    {1202, "R3 long after L3", Sound<LatePair>},
    {1203, "one input held for ten seconds past F1, F10, Escape and B", Sound<LongHeld>},
    {1204, "thirteen held inputs let go one by one", Sound<OneByOne>},
    {1205, "a menu opened and closed while the game does not read", Sound<UnreadMenu>},
    {1206, "the controller unplugged with buttons down", Sound<Unplugged>},
    {1207, "the window loses the focus with keys down", Sound<LostFocus>},
    {1208, "Max Meta-Chips confirmed and cancelled with the answer held, in both button layouts", Sound<MetaChips>},
    {1209, "the mouse button held past the menu", Sound<HeldMouse>},
    {1210, "a stick that rests off its centre", Sound<WornStick>},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("input around the menus", argc, argv);
}
