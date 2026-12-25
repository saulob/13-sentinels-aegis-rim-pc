#include "menu_buttons_row.h"

#include "settings.h"

namespace tsr {

bool JapaneseMenuButtonsRow(trg::Ui& ui) {
    return ui.Toggle("Japanese Menu Buttons",
                     "Use Circle (B) to confirm and Cross (A) to go back, with matching prompts. Actions the game ties to "
                     "confirm and cancel, such as talking and running in the story, switch too. Applies the next time the "
                     "game starts.",
                     kJapaneseMenuButtonsKey, false, "Off", "On");
}

} // namespace tsr
