// SPDX-License-Identifier: GPL-2.0-or-later
#include "tsr_cheat_actions.h"

#include <algorithm>

#include "tsr_menu_input.h"

namespace TsrCheatActions {

// The texts stay in a .cpp file, where tools/localization looks for the port's own.
const char kGiveMaxChips[] = "Give me the most Meta-Chips";
const char kMaxChipsQuestion[] =
    "Your Meta-Chips become 999,999,999. This cannot be undone, and it stays in your save when you save the game.";

namespace {

constexpr double kMaxChipsWaitSeconds = 2.0;
constexpr char kMaxChipsDone[] = "You have 999,999,999 Meta-Chips now.";
constexpr char kMaxChipsAlready[] = "You already have the most Meta-Chips.";
constexpr char kMaxChipsRefused[] = "Nothing changed: your Meta-Chips could not be read.";
constexpr char kMaxChipsNowhere[] = "Nothing changed: go where the game shows your Meta-Chips first.";

} // namespace

bool Activate(CheatId id, int direction) {
    const CheatInfo& cheat = *cheat_info(id);
    if (cheat_unavailable(id)) {
        return false;
    }
    if (cheat.kind == CHEAT_ACTION) {
        return direction == 0 && max_chips_state() == MAX_CHIPS_IDLE;
    }
    const int* const end = cheat.values + cheat.value_count;
    const int current = int(std::find(cheat.values, end, cheat_value(id)) - cheat.values);
    const int next = direction == 0 ? tsr::menu::NextChoiceWrapping(current, cheat.value_count)
                                    : tsr::menu::StepChoice(current, cheat.value_count, direction);
    cheat_choose(id, cheat.values[next]);
    return false;
}

const char* TakeMaxChipsOutcome(double waited) {
    const char* outcome = nullptr;
    switch (max_chips_state()) {
    case MAX_CHIPS_IDLE:
    case MAX_CHIPS_RUNNING: return nullptr;
    case MAX_CHIPS_WAITING:
        if (waited < kMaxChipsWaitSeconds) {
            return nullptr;
        }
        outcome = kMaxChipsNowhere;
        break;
    case MAX_CHIPS_DONE: outcome = kMaxChipsDone; break;
    case MAX_CHIPS_ALREADY: outcome = kMaxChipsAlready; break;
    case MAX_CHIPS_REFUSED: outcome = kMaxChipsRefused; break;
    }
    max_chips_dismiss();
    return max_chips_state() == MAX_CHIPS_IDLE ? outcome : nullptr;
}

} // namespace TsrCheatActions
