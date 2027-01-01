# inject(<source> <code> <code with the defect behind its switch>)
set(input gpu/shim/tsr_options_input.cpp)
inject(${input} [=[                Press(Menu::Cheats, event.key.repeat, busy);
            }
            return true;]=] [=[                Press(cheats_defect == CHEATS_OPENS_OPTIONS ? Menu::Options : Menu::Cheats, event.key.repeat, busy);
            }
            return cheats_defect != CHEATS_PRESS_LEAKS;]=])
inject(${input} [=[void Show(Menu menu) {
    shown = menu;]=] [=[bool options_first = false;
void Show(Menu menu) {
    options_first = menu == Menu::Cheats && cheats_defect == CHEATS_OPTIONS_FIRST;
    shown = menu;]=])
inject(${input} [=[    const bool close = shown == Menu::Cheats ? TsrCheatPanel::CheatMenu(around)]=] [=[    if (options_first) {
        options_first = false;
        TsrOptionsUi::Frame();
        return;
    }
    const bool close = shown == Menu::Cheats ? TsrCheatPanel::CheatMenu(around)]=])
inject(${input} [=[    if (close) {
        closing.Request();]=] [=[    if (cheats_defect == CHEATS_TWO_MENUS && shown == Menu::Cheats) {
        TsrOptionsUi::Frame();
    }
    if (close) {
        closing.Request();]=])
inject(${input} [=[closing.Step(held.any() || escape_held, ImGui::GetTime())]=]
    [=[closing.Step(cheats_defect != CHEATS_NO_WAIT && (held.any() || (escape_held && cheats_defect != CHEATS_ESCAPE_LEAKS)), ImGui::GetTime())]=])
inject(${input} [=[busy || shown != Menu::None)]=] [=[busy || (shown != Menu::None && cheats_defect != CHEATS_OVER_THE_PANEL))]=])

inject(gpu/shim/tsr_options_menu.cpp [=[void Reset() {
    state = {};]=] [=[void Reset() {
    state = {};
    if (cheats_defect == CHEATS_OPENS_OPTIONS) {
        state.page = Page::Cheats;
    }]=])

set(panel gpu/shim/tsr_cheat_panel.cpp)
inject(${panel} [=[ImVec2(io.DisplaySize.x - margin, top)]=]
    [=[ImVec2(cheats_defect == CHEATS_CENTRED ? (io.DisplaySize.x + em * kMenuWidthEm) * 0.5f : io.DisplaySize.x - margin, top)]=])
inject(${panel} [=[const float scale = MenuScale(around.display_scale, io.DisplaySize.x, ImGui::GetFontSize());]=]
    [=[const float scale = MenuScale(around.display_scale, io.DisplaySize.x, ImGui::GetFontSize()) * (cheats_defect == CHEATS_SCALE ? 1.2f : 1.0f);]=])
inject(${panel} [=[max.x - pad - ImGui::CalcTextSize(text.state).x]=]
    [=[max.x - pad * (cheats_defect == CHEATS_MISALIGNED ? 4.0f : 1.0f) - ImGui::CalcTextSize(text.state).x]=])
inject(${panel} [=[const ImVec4 accent(kAccentRed / 255.0f, kAccentGreen / 255.0f, kAccentBlue / 255.0f, 1.0f);]=]
    [=[const ImVec4 accent = cheats_defect == CHEATS_PORT_ACCENT ? ImVec4(0x4F / 255.0f, 0xC3 / 255.0f, 0xE0 / 255.0f, 1.0f)
        : ImVec4(kAccentRed / 255.0f, kAccentGreen / 255.0f, kAccentBlue / 255.0f, 1.0f);]=])
inject(${panel} [=[void OpenCheatMenu() {
    state = {};]=] [=[void OpenCheatMenu() {
    state = {};
    if (cheats_defect == CHEATS_ACTIVATES) {
        cheat_choose(CHEAT_INFINITE_HEALTH, 1);
    }]=])
inject(${panel} [=[    max_chips_dismiss(); // what a request of an earlier menu came to]=]
    [=[    if (cheats_defect != CHEATS_OLD_OUTCOME) max_chips_dismiss();]=])
inject(${panel} [=[void ActivateCheatRow(int row) {
    state.status.clear();]=] [=[void ActivateCheatRow(int row) {
    state.status.clear();
    if (cheats_defect == CHEATS_WRITES_SETTINGS) {
        TsrSettings::SaveEntries({{"cheat_infinite_health", "1"}});
    }]=])
inject(${panel} [=[} else if (TsrCheatActions::Activate(CheatId(row), 0)) {]=] [=[} else if (cheats_defect == CHEATS_NO_QUESTION && row == CHEAT_MAX_META_CHIPS) {
        max_chips_request();
    } else if (TsrCheatActions::Activate(CheatId(row), 0)) {]=])
inject(${panel} [=[state.list.Open(); // on Cancel]=] [=[state.list.Open(); // on Cancel
        state.list.selected = cheats_defect == CHEATS_CONFIRM_FIRST ? kTakeMaxChips : kKeepChips;]=])
