// Issue 8: the Japanese Menu Buttons row in TRG's launcher, used with a simulated mouse, keyboard and controller. The
// frames are never shown.
#include "install_fixture.h"

#include <cmath>
#include <memory>

#include "headless_ui.h"
#include "menu_buttons_row.h"
#include "settings.h"
#include "trg/launcher.h"
#include "trg/platform.h"
#include "tsr_launcher.h"

using namespace fixture;
using namespace tsr;

namespace {

enum class Input { kMouse, kKeyboard, kController };
constexpr ImVec2 kWindowSizes[] = {{1280, 720}, {900, 560}, {853, 440}};
constexpr char kLabel[] = "Japanese Menu Buttons";

std::vector<std::string>* drawn_texts = nullptr;
const char* Record(const char* text) {
    if (drawn_texts) {
        drawn_texts->push_back(text);
    }
    return text;
}

struct Control {
    ImGuiID id = 0;
    ImRect box;
};

// The Controls page around the row, over the launcher's own settings file.
class ControlsPage {
public:
    explicit ControlsPage(const fs::path& file, float scale = 1.0f, ImVec2 logical_size = {1280, 720})
        : settings(file), scale_(scale), ui_(logical_size, scale) {
        trg::LauncherConfig config;
        config.settings = &settings;
        config.theme = theme_;
        config.fonts = trg::LoadSystemFonts(trg::layout::kTextBody);
        trg::Page page;
        page.name = "Controls";
        page.blurb = "Controller icons, menu buttons and keyboard.";
        page.draw = [this](trg::Ui& ui) { Draw(ui); };
        config.pages.push_back(std::move(page));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(3);
    }

    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            ui_.Frame([this] {
                const trg::Result result = launcher_->Frame();
                plays += result == trg::Result::kPlay;
                quits += result == trg::Result::kQuit;
            });
        }
    }
    void Key(ImGuiKey key) {
        ImGui::GetIO().AddKeyEvent(key, true);
        Frames(2);
        ImGui::GetIO().AddKeyEvent(key, false);
        Frames(2);
    }
    void SaveShortcut() {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        Key(ImGuiKey_S);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        Frames(2);
    }
    ImGuiID HoveredAt(ImVec2 at) {
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        Frames(2);
        return ui_.context().HoveredId;
    }
    void Click(const Control& button) {
        CHECK(HoveredAt(button.box.GetCenter()) == button.id);
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        Frames(2);
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        Frames(2);
    }
    ImGuiID Focused() const { return ui_.context().NavId; }
    void FocusNeighbour() {
        focus_neighbour_ = true;
        Frames(3);
        CHECK(Focused() == neighbour.id);
    }

    // Down from the row above and, when that meets the other button, sideways.
    bool Walk(Input input, bool on) {
        const bool pad = input == Input::kController;
        const ImGuiKey left = pad ? ImGuiKey_GamepadDpadLeft : ImGuiKey_LeftArrow;
        const ImGuiKey right = pad ? ImGuiKey_GamepadDpadRight : ImGuiKey_RightArrow;
        FocusNeighbour();
        Key(pad ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow);
        if (Focused() == (on ? off_button : on_button).id) {
            Key(on ? right : left);
        }
        return Focused() == (on ? on_button : off_button).id;
    }
    void Choose(Input input, bool on) {
        if (input == Input::kMouse) {
            Click(on ? on_button : off_button);
            return;
        }
        CHECK(Walk(input, on));
        Key(input == Input::kController ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter);
    }

    // Which button is drawn as the chosen one, with the mouse and the focus elsewhere.
    std::string Highlighted() {
        FocusNeighbour();
        HoveredAt({1, 1});
        const bool off = Accented(off_button), on = Accented(on_button);
        return off && on ? "both" : off ? "Off" : on ? "On" : "none";
    }
    // The row's help, as the launcher drew it below the label.
    std::string Help() {
        std::vector<std::string> texts;
        drawn_texts = &texts;
        trg::SetTranslator(&Record);
        Frames(1);
        trg::SetTranslator(nullptr);
        drawn_texts = nullptr;
        CHECK(std::count(texts.begin(), texts.end(), kLabel) == 1);
        const auto label = std::find(texts.begin(), texts.end(), kLabel);
        return label == texts.end() || label + 1 == texts.end() ? "" : label[1];
    }
    bool InView(const Control& button) const {
        ImRect view = page_->InnerRect;
        view.Expand(1.0f);
        return view.Contains(button.box);
    }

    LauncherSettings settings;
    Control neighbour, off_button, on_button, below;
    ImRect label_cell;            // the width the row's texts may use, from the row's top to the next row's
    float label_right = 0.0f;     // where they end
    int changes = 0, plays = 0, quits = 0;

private:
    static Control Drawn() { return {ImGui::GetItemID(), ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax())}; }
    static ImGuiID ButtonId(int index, const char* label) {
        ImGui::PushID(kJapaneseMenuButtonsKey);
        ImGui::PushID(index);
        const ImGuiID id = ImGui::GetID(label);
        ImGui::PopID();
        ImGui::PopID();
        return id;
    }
    bool Accented(const Control& button) const {
        const ImU32 accent = trg::Col(theme_.action);
        const ImVector<ImDrawVert>& vertices = page_->DrawList->VtxBuffer;
        return std::any_of(vertices.begin(), vertices.end(),
                           [&](const ImDrawVert& vertex) { return vertex.col == accent && button.box.Contains(vertex.pos); });
    }

    void Draw(trg::Ui& ui) {
        page_ = ImGui::GetCurrentWindow();
        ui.Row("Controller icons", "The buttons the game's prompts show.");
        if (focus_neighbour_) {
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
            focus_neighbour_ = false;
        }
        ImGui::Button("PlayStation", ImVec2(-FLT_MIN, 0));
        neighbour = Drawn();

        changes += JapaneseMenuButtonsRow(ui);
        on_button = Drawn();
        CHECK(on_button.id == ButtonId(1, "On"));
        off_button = {ButtonId(0, "Off"), on_button.box};
        off_button.box.TranslateX(-(on_button.box.GetWidth() + 6 * scale_));
        const ImGuiTable* table = ImGui::GetCurrentTable();
        label_cell.Min = {table->Columns[0].WorkMinX, table->RowPosY1};
        label_right = table->Columns[0].ContentMaxXUnfrozen;

        ui.Toggle("Skip Intro", "Another setting.", kSkipIntroKey, false);
        below = Drawn();
        label_cell.Max = {table->Columns[0].WorkMaxX, table->RowPosY1};
        ui.EndRows();
    }

    const trg::Theme theme_ = trg::Theme::Midnight();
    float scale_;
    HeadlessUi ui_;
    std::unique_ptr<trg::Launcher> launcher_;
    ImGuiWindow* page_ = nullptr;
    bool focus_neighbour_ = false;
};

int InGame(const fs::path& ini) { return tsr_japanese_menu_buttons(Utf8(ini).c_str()); }

void OptionPresent() {
    const TempFolder temp;
    const fs::path ini = temp.path() / "tsr.ini";
    {
        ControlsPage page(ini);
        CHECK(page.Highlighted() == "Off");
        CHECK(page.HoveredAt(page.off_button.box.GetCenter()) == page.off_button.id);
        CHECK(page.HoveredAt(page.on_button.box.GetCenter()) == page.on_button.id);
        CHECK(page.changes == 0);
        CHECK(!Exists(ini));
    }
    const std::pair<const char*, const char*> stored[] = {
        {"0", "Off"}, {"1", "On"}, {"", "Off"}, {"2", "Off"}, {"yes", "Off"}, {"xbox", "Off"}};
    for (const auto& [value, shown] : stored) {
        const About about(std::string("stored \"") + value + "\"");
        Write(ini, std::string("japanese_menu_buttons = ") + value + "\n");
        ControlsPage page(ini);
        CHECK(page.Highlighted() == shown);
        CHECK(InGame(ini) == (std::string(shown) == "On"));
    }
}

// What a player must learn from the help: which button does what, and when it applies.
void HelpText() {
    const TempFolder temp;
    ControlsPage page(temp.path() / "tsr.ini");
    const std::string help = page.Help();
    const size_t confirm = help.find("confirm"), back = help.find("go back");
    REQUIRE(confirm != std::string::npos && back != std::string::npos && confirm < back);
    const std::string confirming = help.substr(0, confirm), going_back = help.substr(confirm, back - confirm);
    CHECK(confirming.find("Circle (B)") != std::string::npos && confirming.find("Cross") == std::string::npos);
    CHECK(going_back.find("Cross (A)") != std::string::npos && going_back.find("Circle") == std::string::npos);
    CHECK(help.find("next time the game starts") != std::string::npos);
    CHECK(help.size() < 260);
    page.Choose(Input::kMouse, true);
    CHECK(page.Help() == help);
}

void ChooseWith(Input input) {
    const TempFolder temp;
    const fs::path ini = temp.path() / "tsr.ini";
    Write(ini, "skip_intro = 1\n");
    {
        ControlsPage page(ini);
        for (int round = 1; round <= 3; ++round) {
            page.Choose(input, true);
            CHECK(page.Highlighted() == "On");
            CHECK(page.changes == round * 2 - 1);
            page.Choose(input, false);
            CHECK(page.Highlighted() == "Off");
            CHECK(page.changes == round * 2);
        }
        page.Choose(input, false);
        CHECK(page.changes == 6);

        page.Choose(input, true);
        CHECK(InGame(ini) == 0);
        page.SaveShortcut();
        CHECK(InGame(ini) == 1);
        CHECK(page.plays == 0 && page.quits == 0);
        CHECK(page.settings.GetBool(kSkipIntroKey, false));
    }
    ControlsPage reopened(ini);
    CHECK(reopened.Highlighted() == "On");
    reopened.Choose(input, false);
    reopened.SaveShortcut();
    CHECK(InGame(ini) == 0);
}

// The launcher itself keeps its own buttons whatever the option says.
void LauncherNavigation(Input input) {
    const TempFolder temp;
    const fs::path ini = temp.path() / "tsr.ini";
    Write(ini, "japanese_menu_buttons = 1\n");
    ControlsPage page(ini);
    CHECK(page.Walk(input, false));
    page.Key(input == Input::kController ? ImGuiKey_GamepadFaceRight : ImGuiKey_Backspace);
    CHECK(page.changes == 0);
    CHECK(page.Highlighted() == "On");
    CHECK(page.Walk(input, false));
    page.Key(input == Input::kController ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter);
    CHECK(page.changes == 1);
    CHECK(page.Highlighted() == "Off");
}

void Keyboard() {
    ChooseWith(Input::kKeyboard);
    LauncherNavigation(Input::kKeyboard);
}
void Controller() {
    ChooseWith(Input::kController);
    LauncherNavigation(Input::kController);
}
void Mouse() { ChooseWith(Input::kMouse); }

void Layout(float scale) {
    for (const ImVec2& size : kWindowSizes) {
        const About about(std::to_string(static_cast<int>(size.x)) + "x" + std::to_string(static_cast<int>(size.y)));
        const TempFolder temp;
        ControlsPage page(temp.path() / "tsr.ini", scale, size);
        const std::string help = page.Help();
        for (const Input input : {Input::kKeyboard, Input::kController}) {
            for (const bool on : {true, false}) {
                page.Choose(input, on);
                page.Frames(5);
                CHECK(page.InView(page.off_button) && page.InView(page.on_button));
                CHECK(page.HoveredAt(page.off_button.box.GetCenter()) == page.off_button.id);
                CHECK(page.HoveredAt(page.on_button.box.GetCenter()) == page.on_button.id);
                page.HoveredAt({1, 1});
            }
        }
        CHECK(page.changes == 4);

        const ImRect off = page.off_button.box, on = page.on_button.box;
        CHECK(off.Max.x < on.Min.x);
        CHECK(page.label_cell.Max.x <= off.Min.x);
        CHECK(page.neighbour.box.Max.y < on.Min.y && on.Max.y < page.below.box.Min.y);
        CHECK(on.Min.y >= page.label_cell.Min.y && on.Max.y <= page.label_cell.Max.y);

        const float text_size = trg::layout::kTextHelp * scale, wrap = page.label_cell.GetWidth() - 16 * scale;
        const ImVec2 help_size = ImGui::GetIO().FontDefault->CalcTextSizeA(text_size, FLT_MAX, wrap, help.c_str());
        CHECK(!help.empty() && help_size.x <= wrap + 1);
        CHECK(page.label_cell.GetHeight() >= help_size.y + trg::layout::kTextLabel * scale);
        CHECK(page.label_right <= page.label_cell.Max.x + 1);
    }
}

void OtherSettings() {
    const TempFolder temp;
    const fs::path ini = temp.path() / "tsr.ini";
    Write(ini, "# mine\nunknown_key = kept\ncontroller_icons = xbox\nskip_intro = 1\nkey_cross = K\nvsync = 0\n");
    const auto others = [](const LauncherSettings& settings) {
        Values values;
        for (const ManagedSetting& setting : ManagedSettings()) {
            if (setting.key != kJapaneseMenuButtonsKey) {
                values.emplace(setting.key, settings.Get(setting.key, "(default)"));
            }
        }
        return values;
    };
    const Values before = others(LauncherSettings(ini));

    ControlsPage page(ini);
    page.Choose(Input::kMouse, true);
    CHECK(others(page.settings) == before);
    page.SaveShortcut();
    CHECK(others(LauncherSettings(ini)) == before);
    const std::string text = Read(ini);
    CHECK(text.find("# mine") != std::string::npos && text.find("unknown_key = kept") != std::string::npos);
    CHECK(InGame(ini) == 1);

    page.settings.Set(kControllerIconsKey, "playstation");
    CHECK(page.Highlighted() == "On");
    page.settings.Set(kControllerIconsKey, "xbox");

    page.Click(page.below);
    CHECK(page.Highlighted() == "On");

    page.settings.ResetToDefaults();
    CHECK(page.Highlighted() == "Off");
    CHECK(page.settings.Get(kControllerIconsKey) == "xbox");
    page.SaveShortcut();
    CHECK(InGame(ini) == 0);
}

constexpr Scenario kScenarios[] = {
    {64, "the option in the launcher", OptionPresent},
    {65, "help text", HelpText},
    {66, "keyboard", Keyboard},
    {67, "controller", Controller},
    {68, "mouse", Mouse},
    {69, "layout at 100%", [] { Layout(1.0f); }},
    {70, "layout at 150%", [] { Layout(1.5f); }},
    {71, "layout at 225%", [] { Layout(2.25f); }},
    {72, "other settings kept", OtherSettings},
};

} // namespace

int main() { return RunScenarios("menu buttons ui", kScenarios); }
