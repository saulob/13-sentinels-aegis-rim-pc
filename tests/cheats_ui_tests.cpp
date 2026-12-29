// Issue 11: the launcher's Cheats page and the one of the in-game Options menu, both the real code, used with a simulated
// mouse, keyboard and controller. The frames are never shown. The game's window is not here, so opening the menu over the
// running game stays to be seen.
#include "install_fixture.h"

#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>

#include "announced.h"
#include "cheats.h"
#include "cheats_page.h"
#include "drawn_text.h"
#include "headless_ui.h"
#include "options.h"
#include "page_icons.h"
#include "settings.h"
#include "trg/launcher.h"
#include "trg/platform.h"
#include "tsr_launcher.h"
#include "tsr_menu_input.h"
#include "tsr_options_input.h"
#include "tsr_options_menu.h"
#include "tsr_options_ui.h"
#include "tsr_settings.h"

using namespace fixture;
using namespace tsr;

namespace {

using TsrOptions::Id;

enum class Input { kMouse, kKeyboard, kController };
constexpr Input kInputs[] = {Input::kMouse, Input::kKeyboard, Input::kController};
constexpr ImVec2 kWindowSizes[] = {{1280, 720}, {900, 560}, {853, 440}};
constexpr ImVec2 kGameSizes[] = {{1920, 1080}, {1280, 800}, {1280, 720}, {853, 480}, {2560, 1440}, {3840, 2160}};
constexpr char kTurnAllOff[] = "Turn off every cheat";

using Stored = std::array<int, CHEAT_COUNT>;
Stored StoredIn(const fs::path& ini) {
    Stored values;
    values.fill(-1);
    tsr_cheats(Utf8(ini).c_str(), values.data());
    return values;
}
Stored Just(CheatId id, int value) {
    Stored values{};
    values[id] = value;
    return values;
}
Stored InEffect() {
    Stored values;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        values[id] = cheat_value(CheatId(id));
    }
    return values;
}
const CheatInfo& Info(int id) { return *cheat_info(CheatId(id)); }

// Draws until the letters can be told: the first time one is needed, the fonts' texture may be replaced.
template <typename Frame> void DrawReadable(Frame&& frame) {
    const auto texture = [] {
        const ImTextureData* data = ImGui::GetIO().Fonts->TexData;
        return data ? data->UniqueID : -1;
    };
    for (int before = texture() - 1; before != texture();) {
        before = texture();
        frame();
    }
}

// ------------------------------------------------------------------ the launcher ---

ImGuiKey Confirm(Input input) { return input == Input::kController ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter; }
ImGuiKey Down(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow; }
ImGuiKey Left(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadLeft : ImGuiKey_LeftArrow; }
ImGuiKey Right(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadRight : ImGuiKey_RightArrow; }

class Launcher {
public:
    explicit Launcher(const fs::path& ini, float scale = 1.0f, ImVec2 size = {1280, 720}, const GameBuild* build = &SupportedBuilds().front())
        : settings(ini), build_(build), scale_(scale), ui_(size, scale) {
        trg::LauncherConfig config;
        config.settings = &settings;
        config.theme = trg::Theme::Midnight();
        config.fonts = trg::LoadSystemFonts(trg::layout::kTextBody);
        trg::Page page;
        page.name = PageName(PageId::kCheats);
        page.blurb = "Off until you turn them on.";
        page.draw = [this](trg::Ui& ui) { DrawPage(ui); };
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
    void Save() {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        Key(ImGuiKey_S);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        Frames(2);
    }
    void MoveMouse(ImVec2 at) {
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        Frames(1);
    }
    void Click(ImVec2 at) {
        MoveMouse(at);
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        Frames(2);
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        Frames(2);
    }
    void Wheel(float steps) {
        MoveMouse(page_->InnerRect.GetCenter());
        ImGui::GetIO().AddMouseWheelEvent(0, steps);
        Frames(3);
    }

    // The controls by the table of rows they are in: one for each category, then the last row's.
    ImGuiID ButtonOf(const CheatInfo& cheat, bool on) const {
        const int index = on;
        return ImHashStr(on ? "On" : "Off", 0, ImHashData(&index, sizeof(index), ImHashStr(cheat.key, 0, Rows(cheat.category))));
    }
    ImGuiID ListOf(const CheatInfo& cheat) const { return ImHashStr("##combo", 0, ImHashStr(cheat.key, 0, Rows(cheat.category))); }
    ImGuiID TurnAllOff() const { return ImHashStr("Turn all off", 0, ImHashStr(kTurnAllOff, 0, Rows(CHEAT_CATEGORY_COUNT))); }
    std::vector<ImGuiID> Controls() const {
        std::vector<ImGuiID> controls;
        for (int category = 0; category < CHEAT_CATEGORY_COUNT; ++category) {
            for (int id = 0; id < CHEAT_COUNT; ++id) {
                if (Info(id).category == category && Info(id).key) {
                    controls.push_back(Info(id).kind == CHEAT_SWITCH ? ButtonOf(Info(id), true) : ListOf(Info(id)));
                }
            }
        }
        controls.push_back(TurnAllOff());
        return controls;
    }

    // Where the mouse meets the control, after scrolling there.
    std::optional<ImVec2> Locate(ImGuiID id) {
        Wheel(1000);
        const float steps = std::max(1.0f, std::floor(page_->InnerRect.GetHeight() * 0.5f / (5 * trg::layout::kTextBody * scale_)));
        for (;;) {
            const float right = page_->WorkRect.Max.x;
            for (const float x : {right - 20 * scale_, right - trg::layout::ControlColumnWidth(page_->WorkRect.GetWidth(), scale_) + 20 * scale_}) {
                for (float y = page_->InnerRect.Min.y + 1; y < page_->InnerRect.Max.y; y += 8 * scale_) {
                    MoveMouse({x, y});
                    if (ui_.context().HoveredId == id) {
                        return ImVec2(x, y);
                    }
                }
            }
            const float before = page_->Scroll.y;
            Wheel(-steps);
            if (page_->Scroll.y == before) {
                return std::nullopt;
            }
        }
    }
    bool Disabled(ImGuiID id) { return Locate(id).has_value() && ui_.context().HoveredIdIsDisabled; }
    ImGuiID Focused() const { return ui_.context().NavId; }
    void FocusPage() {
        focus_ = true;
        Frames(3);
    }
    // Down, and to a side when that is where it is, until the control has the focus.
    bool Reach(ImGuiID id, Input input) {
        std::set<ImGuiID> met;
        while (Focused() != id && met.insert(Focused()).second) {
            for (const ImGuiKey aside : {Right(input), Left(input)}) {
                Key(aside);
                if (Focused() == id) {
                    return true;
                }
            }
            Key(Down(input));
        }
        return Focused() == id;
    }
    void Press(ImGuiID id, Input input) {
        if (input == Input::kMouse) {
            const std::optional<ImVec2> at = Locate(id);
            REQUIRE(at.has_value());
            Click(*at);
            return;
        }
        FocusPage();
        REQUIRE(Reach(id, input));
        Key(Confirm(input));
    }
    void Set(const CheatInfo& cheat, int value, Input input) {
        if (cheat.kind == CHEAT_SWITCH) {
            Press(ButtonOf(cheat, value != 0), input);
            return;
        }
        Press(ListOf(cheat), input);
        PickOpened(cheat_value_name(cheat.id, value), input);
    }
    void PickOpened(const char* label, Input input) {
        ImGuiWindow* const window = ui_.Popup();
        REQUIRE(window != nullptr);
        const ImGuiID id = window->GetID(label);
        if (input != Input::kMouse) {
            ImGui::SetNavCursorVisible(true);
            REQUIRE(Reach(id, input));
            Key(Confirm(input));
            return;
        }
        for (float y = window->Pos.y + 1; y < window->Pos.y + window->Size.y; y += 6 * scale_) {
            for (float x = window->Pos.x + 30 * scale_; x < window->Pos.x + window->Size.x; x += 60 * scale_) {
                MoveMouse({x, y});
                if (ui_.context().HoveredId == id) {
                    Click({x, y});
                    return;
                }
            }
        }
        throw std::runtime_error(std::string("not offered: ") + label);
    }
    bool AnyOpen() const { return ui_.context().OpenPopupStack.Size > 0; }
    bool OpenedOnScreen() const {
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        const ImGuiWindow* window = ui_.Popup();
        return window && window->Pos.x >= 0 && window->Pos.y >= 0 && window->Pos.x + window->Size.x <= screen.x &&
               window->Pos.y + window->Size.y <= screen.y;
    }

    bool FocusInView() const {
        const ImRect box = ImGui::WindowRectRelToAbs(page_, page_->NavRectRel[0]);
        ImRect view = page_->InnerRect;
        view.Expand(2.0f);
        return view.Contains(box) && ui_.context().NavCursorVisible;
    }
    // Every text the page is given, wherever it is scrolled to.
    std::string Text() {
        logging_ = true;
        Frames(1);
        logging_ = false;
        return text_;
    }
    bool Shows(std::string_view part) { return Tells(WithoutSpaces(Text()), part); }
    // What can be read while the page is scrolled from its top to its end.
    std::string Readable() {
        std::string seen;
        ImGui::SetScrollY(page_, 0);
        Frames(3);
        for (;;) {
            DrawReadable([this] { Frames(1); });
            seen += LettersInView(*page_) + "\n";
            const float before = page_->Scroll.y;
            ImGui::SetScrollY(page_, before + page_->InnerRect.GetHeight() * 0.3f);
            Frames(3);
            if (page_->Scroll.y == before) {
                return seen;
            }
        }
    }
    bool Scrolls() const { return page_->ScrollMax.y > 0; }
    // No text is cut off by its column.
    bool TextsFit() const {
        bool fit = page_->DC.CursorMaxPos.x <= page_->WorkRect.Max.x + 1;
        ImPool<ImGuiTable>& tables = ui_.context().Tables;
        for (int i = 0; i < tables.GetMapSize(); ++i) {
            const ImGuiTable* table = tables.TryGetMapData(i);
            if (table && table->LastFrameActive == ui_.context().FrameCount && table->OuterWindow == page_) {
                fit = fit && table->Columns[0].ContentMaxXUnfrozen <= table->Columns[0].WorkMaxX + 1;
            }
        }
        return fit;
    }

    LauncherSettings settings;
    int changes = 0, plays = 0, quits = 0;

private:
    ImGuiID Rows(int index) const { return ImHashStr(("##rows" + std::to_string(index)).c_str(), 0, page_->ID); }
    void DrawPage(trg::Ui& ui) {
        page_ = ImGui::GetCurrentWindow();
        if (focus_) {
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
            focus_ = false;
        }
        if (logging_) {
            ImGui::LogToBuffer();
        }
        changes += CheatsPage(ui, build_);
        if (logging_) {
            text_ = ui_.context().LogBuffer.c_str();
            ImGui::LogFinish();
        }
    }

    const GameBuild* build_;
    float scale_;
    HeadlessUi ui_;
    std::unique_ptr<trg::Launcher> launcher_;
    ImGuiWindow* page_ = nullptr;
    bool focus_ = false, logging_ = false;
    std::string text_;
};

void ThePage() {
    const TempFolder temp;
    const fs::path ini = temp.path() / "tsr.ini";
    Launcher page(ini);
    const std::string text = WithoutSpaces(page.Text());
    size_t last = 0;
    for (int category = 0; category < CHEAT_CATEGORY_COUNT; ++category) { // in the order of the groups
        const std::string heading = WithoutSpaces(cheat_category_name(CheatCategory(category)));
        const size_t at = text.find(heading, last);
        REQUIRE(at != std::string::npos);
        last = at + heading.size();
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            if (Info(id).category == category) {
                const About about(Info(id).name);
                const size_t row = text.find(WithoutSpaces(std::string(Info(id).name) + Info(id).description), last);
                REQUIRE(row != std::string::npos);
                last = row;
            }
        }
    }
    for (const ImGuiID control : page.Controls()) {
        CHECK(page.Locate(control).has_value() && !page.Disabled(control));
    }
    CHECK(page.changes == 0 && !Exists(ini)); // looking changes nothing
}
void Texts() {
    const TempFolder temp;
    Launcher page(temp.path() / "tsr.ini");
    CHECK(page.Shows("Every cheat is off until you turn it on."));
    CHECK(page.Shows("Press F10 while playing to open or close the Cheats menu") && page.Shows("Options menu with F1 or L3 + R3") && page.Shows("lasts until you close the game and is not saved here"));
    std::set<std::string> texts;
    int permanent = 0;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const std::string text = Info(id).description;
        const About about(Info(id).name);
        CHECK(texts.insert(text).second && text.ends_with('.') && text.size() < 200);
        permanent += Info(id).permanent;
        if (Info(id).permanent) {
            CHECK(page.Shows(text + (Info(id).kind == CHEAT_ACTION ? " Only in the game" : " What you gain stays in your save")));
        }
    }
    CHECK(permanent == 3 && Info(CHEAT_EXPERIENCE_MULTIPLIER).permanent && Info(CHEAT_META_CHIPS_MULTIPLIER).permanent &&
          Info(CHEAT_MAX_META_CHIPS).permanent);
    CHECK(page.Shows("It asks before it does anything. What you gain stays in your save, even with the cheat off again."));
    CHECK(page.Shows("In the game only"));
}
void Icon() {
    const PageIconAsset* const icon = FindPageIcon(PageId::kCheats);
    REQUIRE(icon != nullptr);
    const std::string svg = Read(PathFromUtf8(TSR_SOURCE_DIR) / "assets" / "launcher" / "icons" / icon->file);
    CHECK(svg.find("<svg") != std::string::npos);
    std::set<std::vector<uint8_t>> pictures;
    for (const PageIconAsset& other : PageIconAssets()) {
        CHECK(pictures.insert(RenderPageIcon(other.page, 48)).second); // no other page has the same one
    }
    for (const int pixels : {16, 24, 45, 90}) {
        const std::vector<uint8_t> picture = RenderPageIcon(PageId::kCheats, pixels);
        REQUIRE(picture.size() == size_t(pixels) * pixels * 4);
        size_t drawn = 0;
        for (size_t i = 3; i < picture.size(); i += 4) {
            drawn += picture[i] > 127;
        }
        CHECK(drawn > size_t(pixels) * pixels / 10 && drawn < size_t(pixels) * pixels * 9 / 10);
    }
}
void ChooseWith(Input input) {
    const TempFolder temp;
    const fs::path ini = temp.path() / "tsr.ini";
    Write(ini, "# mine\ncontroller_icons = xbox\n");
    {
        Launcher page(ini);
        Stored expected{};
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            const CheatInfo& cheat = Info(id);
            if (cheat.key) {
                const About about(cheat.name);
                const int before = page.changes;
                expected[id] = cheat.values[cheat.value_count - 1];
                page.Set(cheat, expected[id], input);
                CHECK(page.settings.Get(cheat.key) == std::to_string(expected[id]) && page.changes == before + 1);
            }
        }
        CHECK(StoredIn(ini) == Stored{}); // nothing is stored before the player saves
        page.Save();
        CHECK(StoredIn(ini) == expected);
        CHECK(page.plays == 0 && page.quits == 0 && !page.AnyOpen());
    }
    Launcher page(ini);
    page.Set(Info(CHEAT_INFINITE_EP), 0, input);
    page.Set(Info(CHEAT_DAMAGE_MULTIPLIER), 4, input);
    CHECK(page.settings.Get(Info(CHEAT_INFINITE_EP).key) == "0" && page.settings.Get(Info(CHEAT_DAMAGE_MULTIPLIER).key) == "4");

    page.Press(page.TurnAllOff(), input);
    CHECK(page.OpenedOnScreen());
    page.PickOpened("Cancel", input);
    CHECK(!page.AnyOpen() && page.settings.Get(Info(CHEAT_DAMAGE_MULTIPLIER).key) == "4");
    page.Press(page.TurnAllOff(), input);
    page.PickOpened("Turn off", input);
    CHECK(!page.AnyOpen());
    page.Save();
    CHECK(StoredIn(ini) == Stored{});
    const std::string text = Read(ini);
    CHECK(text.find("# mine") != std::string::npos && text.find("controller_icons = xbox") != std::string::npos);
}
void Layout(float scale) {
    for (const ImVec2& size : kWindowSizes) {
        const About about(std::to_string(int(size.x)) + "x" + std::to_string(int(size.y)));
        const TempFolder temp;
        Launcher page(temp.path() / "tsr.ini", scale, size);
        CHECK(page.TextsFit());
        const std::string readable = page.Readable();
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            const About row(Info(id).name);
            CHECK(Tells(readable, Info(id).name) && Tells(readable, Info(id).description));
        }
        for (const ImGuiID control : page.Controls()) {
            CHECK(page.Locate(control).has_value());
        }
        page.Press(page.TurnAllOff(), Input::kMouse);
        CHECK(page.OpenedOnScreen());
        page.PickOpened("Cancel", Input::kMouse);
        CHECK(page.changes == 0);
    }
}
void SmallWindow() {
    const TempFolder temp;
    Launcher page(temp.path() / "tsr.ini", 1.0f, {853, 440});
    for (const Input input : kInputs) {
        page.Set(Info(CHEAT_META_CHIPS_MULTIPLIER), 25, input);
        CHECK(page.settings.Get(Info(CHEAT_META_CHIPS_MULTIPLIER).key) == "25");
        page.Set(Info(CHEAT_META_CHIPS_MULTIPLIER), 0, input);
        CHECK(page.settings.Get(Info(CHEAT_META_CHIPS_MULTIPLIER).key) == "0");
    }
}
void Scrolling() {
    const TempFolder temp;
    for (const Input input : {Input::kKeyboard, Input::kController}) {
        Launcher page(temp.path() / "tsr.ini", 1.0f, {853, 440});
        CHECK(page.Scrolls());
        page.FocusPage();
        for (const ImGuiID control : page.Controls()) { // the page follows the focus
            CHECK(page.Reach(control, input) && page.FocusInView());
        }
        CHECK(page.changes == 0);
    }
}
void Focus() {
    for (const float scale : {1.0f, 1.25f, 1.5f, 2.25f}) {
        const TempFolder temp;
        Launcher page(temp.path() / "tsr.ini", scale, {900, 560});
        page.FocusPage();
        for (const ImGuiID control : page.Controls()) {
            CHECK(page.Reach(control, Input::kController) && page.FocusInView());
        }
    }
}
void Unavailable() {
    const TempFolder temp;
    const fs::path ini = temp.path() / "tsr.ini";
    Write(ini, "cheat_infinite_health = 1\n");
    GameBuild unknown = SupportedBuilds().front();
    unknown.title_id = "CUSA99999";
    unknown.code_build = "";
    const std::pair<const GameBuild*, const char*> games[] = {{nullptr, "Install a supported version of the game"},
                                                              {&unknown, "not available for the installed version"}};
    for (const auto& [build, reason] : games) {
        const About about(reason);
        CHECK(std::string_view(CheatsProblem(build)).find(reason) != std::string_view::npos);
        Launcher page(ini, 1.0f, {1280, 720}, build);
        CHECK(page.Shows("Cheats are unavailable") && page.Shows(reason));
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            if (Info(id).kind == CHEAT_SWITCH) {
                CHECK(page.Disabled(page.ButtonOf(Info(id), true)));
            }
        }
        page.Click(*page.Locate(page.ButtonOf(Info(CHEAT_INFINITE_HEALTH), false)));
        CHECK(page.changes == 0 && StoredIn(ini) == Just(CHEAT_INFINITE_HEALTH, 1)); // the choice waits for a game that has it
    }
    for (const GameBuild& build : SupportedBuilds()) {
        CHECK(*CheatsProblem(&build) == '\0');
    }
}

// -------------------------------------------------------------------- the game ---

constexpr uint32_t kPad = 7;
constexpr SDL_GamepadButton kA = SDL_GAMEPAD_BUTTON_SOUTH, kB = SDL_GAMEPAD_BUTTON_EAST, kL1 = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
                            kR1 = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, kUp = SDL_GAMEPAD_BUTTON_DPAD_UP, kDown = SDL_GAMEPAD_BUTTON_DPAD_DOWN,
                            kLeft = SDL_GAMEPAD_BUTTON_DPAD_LEFT, kRight = SDL_GAMEPAD_BUTTON_DPAD_RIGHT, kL3 = SDL_GAMEPAD_BUTTON_LEFT_STICK,
                            kR3 = SDL_GAMEPAD_BUTTON_RIGHT_STICK;

std::string SizeOf(ImVec2 size) { return std::to_string(int(size.x)) + "x" + std::to_string(int(size.y)); }

// The scenario and its part, for the output of a crash.
std::string Where() {
    std::string where;
    for (size_t i = 0; i < std::min<size_t>(surroundings.size(), 2); ++i) {
        where += (i ? " > " : "") + surroundings[i].what;
    }
    return where;
}
void StepLine(const std::string& what) {
    StartLine();
    std::printf("step    %s: %s\n", Where().c_str(), what.c_str());
}

// Something that needs nothing of what comes before it: when it cannot be prepared, only it stops.
template <typename Run> void Part(const std::string& name, Run&& run) {
    const About about(name);
    try {
        run();
    } catch (const Unprepared& stop) {
        StartLine();
        std::printf("  this part stopped at %s: what it needs could not be prepared\n", stop.what());
    }
}

// The running game around the menu: its settings file, its cheats and its window's events.
class InGame {
public:
    explicit InGame(const fs::path& ini, ImVec2 size = {1920, 1080}, bool available = true, float scale = 1.0f)
        : stage_({size.x * scale, size.y * scale}), ui_(size, scale), ini_(ini), scale_(scale) {
        const std::string font = Utf8(PathFromUtf8(TSR_SOURCE_DIR) / "gpu" / "third_party" / "fonts" / "DejaVuSans.ttf");
        REQUIRE(ImGui::GetIO().Fonts->AddFontFromFileTTF(font.c_str()) != nullptr);
        TsrSettings::Values& running = TsrSettings::Get();
        running.circle_confirms = running.true_ultrawide = running.true_aspect_ratio = false;
        running.vsync = true;
        running.display_aspect = "16:9";
        TsrSettings::Load(Utf8(ini));
        TsrOptionsUi::SettingsLoaded();
        cheats_start(StoredIn(ini).data());
        for (int id = 0; available && id < CHEAT_COUNT; ++id) {
            cheat_set_unavailable(CheatId(id), nullptr);
        }
        noted_available_ = Availability();
        if (TsrOptionsInput::Open()) { // the last one was left with it
            F1();
        }
        SDL_Event unplugged{};
        unplugged.type = SDL_EVENT_GAMEPAD_REMOVED;
        unplugged.gdevice.which = kPad;
        Send(unplugged);
        Frames(2);
        REQUIRE(!open());
    }
    ~InGame() {
        StepLine(stage_.size + " is destroyed after frame " + std::to_string(ImGui::GetFrameCount()) + (open() ? ", with the menu open" : ""));
        TsrSettings::Get().circle_confirms = false;
    }

    // Whether the game gets the event.
    bool Send(const SDL_Event& event) {
        const bool before = open();
        const bool passed = !TsrOptionsInput::HandleEvent(event, false);
        if (open() && !before) {
            system_double_click_ = ImGui::GetIO().MouseDoubleClickTime;
            SetDoubleClickTime(double_click_);
        }
        return passed;
    }
    // The tests' own, not this PC's.
    void SetDoubleClickTime(float seconds) {
        double_click_ = seconds;
        ImGui::GetIO().MouseDoubleClickTime = seconds;
        ImGui::GetIO().MouseSingleClickDelay = seconds + 0.1f;
    }
    float SystemDoubleClickTime() const { return system_double_click_; }
    bool F1(bool repeat = false) {
        Note("F1");
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.scancode = SDL_SCANCODE_F1;
        event.key.key = SDLK_F1;
        event.key.down = true;
        event.key.repeat = repeat;
        return Send(event);
    }
    bool Button(int button, bool down) {
        Note(std::string(SDL_GetGamepadStringForButton(SDL_GamepadButton(button))) + (down ? "" : " up"));
        SDL_Event event{};
        event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
        event.gbutton.which = kPad;
        event.gbutton.button = Uint8(button);
        event.gbutton.down = down;
        return Send(event);
    }
    bool Key(ImGuiKey key, bool down) {
        Note(std::string(ImGui::GetKeyName(key)) + (down ? "" : " up"));
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.key = CodeOf(key);
        event.key.down = down;
        return Send(event);
    }
    bool Move(ImVec2 at) {
        mouse_ = at;
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.x = at.x;
        event.motion.y = at.y;
        return Send(event);
    }
    bool Mouse(bool down) {
        Note(down ? "click " + std::to_string(int(mouse_.x)) + "," + std::to_string(int(mouse_.y)) : "let go");
        SDL_Event event{};
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.button = SDL_BUTTON_LEFT;
        event.button.down = down;
        event.button.x = mouse_.x;
        event.button.y = mouse_.y;
        return Send(event);
    }
    bool Focus(bool has) {
        Note(has ? "focus" : "no focus");
        SDL_Event event{};
        event.type = has ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
        return Send(event);
    }

    void Frame(float seconds) {
        ui_.Frame([this] {
            if (open()) {
                TsrOptionsInput::Frame();
            }
        }, seconds);
        if (ImGui::GetIO().MouseClicked[0]) {
            click_before_ = std::exchange(click_, ImGui::GetTime());
        }
        if (noted_frames_ > 0) {
            --noted_frames_;
            Write(".");
        }
    }
    void Frames(int count = 1) {
        for (int i = 0; i < count; ++i) {
            Frame(1.0f / 60);
        }
    }
    void Press(int button) {
        Button(button, true);
        Frames(2);
        Button(button, false);
        Frames(2);
    }
    void Press(ImGuiKey key) {
        Key(key, true);
        Frames(2);
        Key(key, false);
        Frames(2);
    }
    void Seconds(double seconds) { Frames(int(seconds * 60) + 2); }

    // Until the next click is no longer part of a double click.
    void DoubleClickTime() { Seconds(ImGui::GetIO().MouseDoubleClickTime); }

    bool On(TsrOptions::Page page) { return Shows(TsrOptions::PageNote(page)); }
    void ToPage(TsrOptions::Page page) {
        for (size_t i = 0; !On(page); ++i) {
            REQUIRE(i < TsrOptions::kPages.size());
            Press(ImGuiKey_E);
        }
    }
    // Opens the menu on its Cheats page, and goes to a row.
    void OpenCheats() {
        F1();
        Frames(2);
        ToPage(TsrOptions::Page::Cheats);
    }
    void Go(int row) {
        REQUIRE(!Asking());
        for (int i = 0; i < CHEAT_COUNT && !OnRow(row); ++i) {
            Press(ImGuiKey_DownArrow);
        }
        REQUIRE(OnRow(row));
    }
    bool OnRow(int row) { return Shows(cheat_unavailable(CheatId(row)) ? cheat_unavailable(CheatId(row)) : Info(row).description); }
    static constexpr char kQuestion[] = "Your Meta-Chips become 999,999,999. This cannot be undone";
    bool Asking() { return Shows(kQuestion); }
    void Ask() {
        REQUIRE(!cheat_unavailable(CHEAT_MAX_META_CHIPS));
        Go(CHEAT_MAX_META_CHIPS);
        Press(ImGuiKey_Enter);
        REQUIRE(Asking());
    }
    // What a player can read of the menu now.
    bool Shows(std::string_view part) {
        DrawReadable([this] { Frames(1); });
        return Reads(part);
    }
    // The frame drawn last, without drawing another one.
    bool Reads(std::string_view part) {
        read_ = Window() ? LettersInView(*Window()) : "";
        read_at_ = ImGui::GetFrameCount();
        return Tells(read_, part);
    }
    bool ReadsQuestion() { return Reads(kQuestion); }
    std::string LastRead() const {
        static constexpr const char* kRequest[] = {"idle", "waiting", "running", "done", "already the most", "refused"};
        std::string text = read_.substr(0, 700);
        std::replace(text.begin(), text.end(), '\n', '|');
        const ImGuiIO& io = ImGui::GetIO();
        char mouse[400];
        std::snprintf(mouse, sizeof mouse,
                      "\nframe %d, %.4f s, %.4f s a frame; mouse %.0f,%.0f %s over %08X, holding %08X; click %d (last %d) at %.4f s, "
                      "double click %.3f s and %.0f pixels",
                      ImGui::GetFrameCount(), ImGui::GetTime(), io.DeltaTime, io.MousePos.x, io.MousePos.y, io.MouseDown[0] ? "down" : "up",
                      ui_.context().HoveredId, ui_.context().ActiveId, int(io.MouseClickedCount[0]), int(io.MouseClickedLastCount[0]),
                      io.MouseClickedTime[0], io.MouseDoubleClickTime, io.MouseDoubleClickMaxDist);
        char clicks[160];
        std::snprintf(clicks, sizeof clicks, "\nlast click at %.0f,%.0f, %.4f s after the one before; double click %.3f s by the test, %.3f s by the system",
                      io.MouseClickedPos[0].x, io.MouseClickedPos[0].y, click_ - click_before_, double_click_, system_double_click_);
        return InputState() + "\nmenu " + (open() ? "open" : "closed") + ", request " + kRequest[max_chips_state()] + ", " + Availability() + ", in effect: " + Effective() + mouse +
               clicks + "\nframe " + std::to_string(read_at_) + " read: " + text;
    }
    std::optional<int> Highlighted() {
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            if (id ? Reads(Info(id).description) : Shows(Info(id).description)) {
                return id;
            }
        }
        return std::nullopt;
    }
    void Point(ImVec2 at) { // from a place without any row, so that it counts as moved
        Move({at.x, Window()->InnerRect.Min.y + 1});
        Frames(1);
        Move(at);
        Frames(2);
    }
    void MouseButton(bool down) {
        Mouse(down);
        Frames(2);
    }
    // The rows, by the first and the last pixel where the mouse meets them beside the names of the pages.
    std::vector<std::pair<float, float>> Rows(float step = 1) {
        const ImRect box = Window()->InnerRect;
        std::vector<std::pair<float, float>> rows;
        ImGuiID before = 0;
        for (float y = box.Min.y; y < box.Max.y; y += step) {
            Move({Side(), y});
            Frames(1);
            const ImGuiID met = ui_.context().HoveredId;
            if (met && met != before) {
                rows.emplace_back(y, y);
            } else if (met) {
                rows.back().second = y;
            }
            before = met;
        }
        return rows;
    }
    float Side() const { return Window()->InnerRect.Max.x - 1.25f * Window()->WindowPadding.x; }
    std::vector<ImVec2> Middles() {
        std::vector<ImVec2> middles;
        for (const auto& [top, bottom] : Rows(4)) {
            middles.emplace_back(Window()->InnerRect.GetCenter().x, std::round((top + bottom) / 2));
        }
        return middles;
    }
    // The pixels around every place where the mouse meets something else.
    std::vector<ImVec2> Edges() {
        std::set<float> pixels;
        for (const auto& [top, bottom] : Rows()) {
            for (const float edge : {top, bottom + 1}) {
                pixels.insert({edge - 2, edge - 1, edge, edge + 1, edge + 2});
            }
        }
        std::vector<ImVec2> edges;
        for (const float y : pixels) {
            edges.emplace_back(Side(), y);
        }
        return edges;
    }
    // The names of the pages, in their order.
    std::vector<ImVec2> Tabs() {
        const ImRect box = Window()->InnerRect;
        const float step = std::max(2.0f, Window()->WindowPadding.x / 5);
        for (float y = box.Min.y; y < box.Max.y; y += step) {
            std::vector<std::pair<float, float>> met;
            ImGuiID before = 0;
            for (float x = box.Min.x; x < box.Max.x; x += step) {
                Move({x, y});
                Frames(1);
                const ImGuiID id = ui_.context().HoveredId;
                if (id && id != before) {
                    met.emplace_back(x, x);
                } else if (id) {
                    met.back().second = x;
                }
                before = id;
            }
            if (!met.empty()) {
                REQUIRE(met.size() == TsrOptions::kPages.size());
                std::vector<ImVec2> tabs;
                for (const auto& [left, right] : met) {
                    tabs.emplace_back((left + right) / 2, y + step);
                }
                return tabs;
            }
        }
        return {};
    }
    const ImGuiWindow* Window() const { return ui_.Window("tsr_options_menu"); }
    void Click(ImVec2 at) {
        Move(at);
        Frames(2);
        ClickAgain();
    }
    void ClickAgain() { // where the mouse is
        Mouse(true);
        Frames(1);
        Mouse(false);
        Frames(2);
    }
    // Points at the row until its help is shown, and clicks it. The keyboard may have chosen it before, with the mouse elsewhere.
    void ClickRow(int row) {
        const std::vector<ImVec2> places = Middles();
        const auto at = std::ranges::find_if(places, [&](const ImVec2& place) {
            Point(place);
            return OnRow(row);
        });
        REQUIRE(at != places.end());
        ClickAgain();
    }
    // The setting whose help is shown, which is the chosen row.
    const TsrOptions::Setting* Chosen() {
        Shows(TsrOptions::kTitle);
        return SettingIn(read_);
    }
    struct NamedRow {
        ImVec2 at;
        std::string label;
    };
    // The settings of the page as the mouse meets them.
    const std::vector<NamedRow>& NamedRows() {
        named_.clear();
        for (const ImVec2& place : Middles()) {
            Point(place);
            const TsrOptions::Setting* const setting = Chosen();
            named_.push_back({place, setting ? setting->label : "no setting"});
        }
        return named_;
    }
    ImVec2 PlaceOf(Id id) {
        wanted_ = TsrOptions::SettingOf(id).label;
        const std::vector<NamedRow>& rows = NamedRows();
        const auto row = std::ranges::find(rows, wanted_, &NamedRow::label);
        REQUIRE(row != rows.end());
        return row->at;
    }
    void ClickSetting(Id id) {
        Point(PlaceOf(id));
        const TsrOptions::Setting* const met = Chosen();
        REQUIRE(met && met->id == id);
        ClickAgain();
    }
    // The next choice of a setting, taken as a player does.
    void Change(Id id, Input input) {
        ToPage(TsrOptions::SettingOf(id).page);
        if (input == Input::kMouse) {
            return ClickSetting(id);
        }
        const bool pad = input == Input::kController;
        wanted_ = TsrOptions::SettingOf(id).label;
        for (size_t i = 0; !Chosen() || Chosen()->id != id; ++i) {
            REQUIRE(i < std::size(TsrOptions::kSettings));
            pad ? Press(int(kDown)) : Press(ImGuiKey_DownArrow);
        }
        pad ? Press(int(kA)) : Press(ImGuiKey_Enter);
    }
    // The same place clicked twice, the second time `gap + after` seconds after the first: these add up exactly. Returns what
    // the second click counts as.
    int TwoClicks(ImVec2 at, float gap, float after = 0) {
        Move(at);
        Frames(2);
        Mouse(true);
        Frames(1);
        const double first = ImGui::GetTime();
        Mouse(false);
        for (int i = 0; i < 7; ++i) {
            Frame(gap / 8);
        }
        Mouse(true);
        Frame(gap / 8 + after);
        REQUIRE(ImGui::GetTime() - first == double(gap) + after);
        const int count = ImGui::GetIO().MouseClickedCount[0];
        Mouse(false);
        Frames(2);
        return count;
    }
    const fs::path& ini() const { return ini_; }
    bool open() const { return TsrOptionsInput::Open(); }

private:
    static SDL_Keycode CodeOf(ImGuiKey key) {
        switch (key) {
        case ImGuiKey_Enter: return SDLK_RETURN;
        case ImGuiKey_Escape: return SDLK_ESCAPE;
        case ImGuiKey_UpArrow: return SDLK_UP;
        case ImGuiKey_DownArrow: return SDLK_DOWN;
        case ImGuiKey_LeftArrow: return SDLK_LEFT;
        case ImGuiKey_RightArrow: return SDLK_RIGHT;
        case ImGuiKey_E: return SDLK_E;
        case ImGuiKey_Q: return SDLK_Q;
        case ImGuiKey_Z: return SDLK_Z;
        default: throw std::runtime_error("a key these tests do not press");
        }
    }

    // Printed around the life of the context.
    struct Stage {
        std::string size;
        explicit Stage(ImVec2 of) : size(SizeOf(of)) { StepLine(size + " is created"); }
        ~Stage() { StepLine(size + " is destroyed"); }
        Stage(const Stage&) = delete;
        Stage& operator=(const Stage&) = delete;
    };

    static const TsrOptions::Setting* SettingIn(std::string_view letters) {
        const auto setting = std::ranges::find_if(TsrOptions::kSettings, [&](const TsrOptions::Setting& each) { return Tells(letters, each.help); });
        return setting == std::end(TsrOptions::kSettings) ? nullptr : &*setting;
    }
    static std::string OneLine(std::string text) {
        std::replace(text.begin(), text.end(), '\n', '|');
        return text.empty() ? "nothing" : text;
    }
    // Where the last input went, from the frame drawn last.
    std::string InputState() const {
        const std::string letters = Window() ? LettersInView(*Window()) : "";
        const auto page = std::ranges::find_if(TsrOptions::kPages, [&](TsrOptions::Page each) { return Tells(letters, TsrOptions::PageNote(each)); });
        const TsrOptions::Setting* const chosen = SettingIn(letters);
        std::string under = ui_.context().HoveredId ? "a row without a name" : "nothing", rows;
        float nearest = ImGui::GetFrameHeight();
        for (const NamedRow& row : named_) {
            rows += (rows.empty() ? "" : ", ") + row.label + " at " + std::to_string(int(row.at.y));
            if (ui_.context().HoveredId && std::abs(row.at.y - mouse_.y) < nearest) {
                nearest = std::abs(row.at.y - mouse_.y);
                under = row.label;
            }
        }
        const auto shown = [](bool on) { return on ? "On" : "Off"; };
        const int clicks = ImGui::GetIO().MouseClickedLastCount[0];
        return std::string("page ") + (page == TsrOptions::kPages.end() ? "none" : TsrOptions::PageName(*page)) + "; row expected: " +
               (wanted_.empty() ? "none" : wanted_) + "; row found: " + (chosen ? chosen->label : "no setting") + " (has the focus); under the mouse: " +
               under + " at " + std::to_string(int(mouse_.x)) + "," + std::to_string(int(mouse_.y)) + "\nrows: " + (rows.empty() ? "not looked for" : rows) + "\nVSync " + shown(vsync_before_) + " before, " +
               shown(TsrSettings::Get().vsync) + " now; " + stage_.size + " at " + std::to_string(int(scale_ * 100 + 0.5f)) + "%; the last click counts as " +
               std::to_string(clicks) + (clicks > 1 ? ", part of a double click" : "") + "\nlast event: " + (event_.empty() ? "none" : event_) +
               "; settings file before it: " + OneLine(saved_before_) + "; now: " + OneLine(Read(ini_));
    }

    static std::string Availability() {
        std::string reason;
        int available = 0;
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            const char* const why = cheat_unavailable(CheatId(id));
            available += !why;
            reason = why ? why : reason;
        }
        return std::to_string(available) + " of " + std::to_string(CHEAT_COUNT) + " cheats available" + (reason.empty() ? "" : " (" + reason + ")");
    }
    static std::string Effective() {
        std::string on;
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            if (const int value = cheat_value(CheatId(id))) {
                on += std::string(on.empty() ? "" : ", ") + Info(id).name + " " + cheat_value_name(CheatId(id), value);
            }
        }
        return on.empty() ? "none" : on;
    }

    static void Write(std::string_view text) {
        std::printf("%.*s", int(text.size()), text.data());
        unfinished_line = true;
        written_ += text.size();
    }
    // Before every input: the frame drawn last and the input, and then a dot after each of the first frames that see it.
    void Note(const std::string& input) {
        const std::string where = Where();
        if (input != "let go" && !input.ends_with(" up")) {
            event_ = input;
            vsync_before_ = TsrSettings::Get().vsync;
            saved_before_ = Read(ini_);
        }
        if (const std::string available = Availability(); available != noted_available_) {
            StepLine(stage_.size + ": " + available);
            noted_available_ = available;
        }
        if (!unfinished_line || where != noted_where_ || written_ > 120) {
            StartLine();
            written_ = 0;
            Write("step    " + where + ", " + stage_.size + ":");
            noted_where_ = where;
        }
        Write("  " + std::to_string(ImGui::GetFrameCount()) + " " + input);
        noted_frames_ = 2;
    }

    static inline size_t written_ = 0;
    static inline std::string noted_where_;
    std::string noted_available_;
    int noted_frames_ = 0;
    double click_ = 0, click_before_ = 0;

    Stage stage_;
    HeadlessUi ui_;
    fs::path ini_;
    float double_click_ = 0.5f, system_double_click_ = 0, scale_ = 1;
    std::string wanted_, event_, saved_before_;
    bool vsync_before_ = false;
    std::vector<NamedRow> named_;
    ImVec2 mouse_;
    int read_at_ = 0;
    std::string read_;
};

// Each setting of the menu the file has, by its label.
using Saved = std::map<std::string, std::string>;
Saved SavedIn(const fs::path& ini) {
    Saved saved;
    std::istringstream lines(Read(ini));
    for (std::string line, key, value; std::getline(lines, line);) {
        const auto setting = TsrSettings::ParseLine(line, key, value)
                                 ? std::ranges::find_if(TsrOptions::kSettings, [&](const TsrOptions::Setting& each) { return key == each.key; })
                                 : std::end(TsrOptions::kSettings);
        if (setting != std::end(TsrOptions::kSettings)) {
            saved[setting->label] = value;
        }
    }
    return saved;
}
std::set<std::string> Changed(const Saved& before, const Saved& after) {
    std::set<std::string> changed;
    for (const auto& [label, value] : after) {
        if (const auto old = before.find(label); old == before.end() || old->second != value) {
            changed.insert(label);
        }
    }
    return changed;
}

struct Session {
    TempFolder temp;
    fs::path ini = temp.path() / "tsr.ini";
    explicit Session(std::string_view text = "") { Write(ini, text); }
};

// Each on the Cheats page of a menu of its own.
template <typename Run> void AtSizes(std::span<const ImVec2> sizes, Run&& run, std::string_view settings = "") {
    for (const ImVec2& size : sizes) {
        Part(SizeOf(size), [&] {
            const Session session(settings);
            InGame game(session.ini, size);
            const About about("the menu", [&game] { return game.LastRead(); });
            game.OpenCheats();
            run(game);
        });
    }
}

void OpenedByF1() {
    const Session session;
    InGame game(session.ini);
    CHECK(!game.open() && game.Key(ImGuiKey_DownArrow, true)); // closed, the game has its keys
    game.Key(ImGuiKey_DownArrow, false);
    game.OpenCheats();
    CHECK(game.Shows("Cheats") && game.Shows("Display") && game.Shows("Graphics") && game.Shows("Gameplay") && game.Shows("Controls"));
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        CHECK(game.Shows(Info(id).name));
        game.Go(id);
    }
    game.F1(true); // the key repeats while it is held
    game.Frames(2);
    CHECK(game.open());
    game.F1();
    game.Frames(2);
    CHECK(!game.open());
}
void OpenedByTheSticks() {
    const Session session;
    InGame game(session.ini);
    CHECK(game.Button(kL3, true)); // one alone is the game's
    CHECK(!game.open());
    CHECK(!game.Button(kR3, true) && game.open());
    game.Frames(30);
    game.Button(kL3, false);
    game.Button(kL3, true);
    CHECK(game.open()); // held, it does not count again
    game.Button(kL3, false);
    game.Button(kR3, false);
    for (int i = 0; i < 3; ++i) {
        game.Press(kR1);
    }
    CHECK(game.Shows(TsrOptions::PageNote(TsrOptions::Page::Cheats)));
    game.Press(kL1);
    CHECK(!game.Shows(TsrOptions::PageNote(TsrOptions::Page::Cheats)));
    game.Button(kL3, true);
    game.Button(kR3, true);
    game.Frames(2);
    CHECK(!game.open());
}
void InputHeldBack() {
    const Session session;
    InGame game(session.ini);
    game.OpenCheats();
    for (const int button : {kA, kUp, kDown, kLeft, kRight, kL1, kR1, kL3}) {
        CHECK(!game.Button(button, true) && !game.Button(button, false));
    }
    CHECK(!game.Key(ImGuiKey_Z, true) && !game.Key(ImGuiKey_Z, false));
    game.Frames(3);
}
void NothingLeaks() {
    for (const bool pad : {true, false}) {
        const Session session;
        InGame game(session.ini);
        game.OpenCheats();
        const auto close = [&](bool down) { return pad ? game.Button(kB, down) : game.Key(ImGuiKey_Escape, down); };
        CHECK(!close(true));
        if (pad) {
            game.Frames(20);
            CHECK(game.open()); // until the button that closed it is up
        }
        CHECK(!close(false));
        game.Frames(2);
        CHECK(!game.open());
        CHECK(game.Button(kA, true)); // from here on the game has them again
        game.Button(kA, false);
    }
}
// Every value of a cheat from Off to the last one and back, then around.
void Change(InGame& game, const CheatInfo& cheat, const std::function<void(int direction)>& step) {
    const About about(cheat.name);
    for (int i = 1; i <= cheat.value_count; ++i) {
        step(1);
        CHECK(cheat_value(cheat.id) == cheat.values[std::min(i, cheat.value_count - 1)]); // stops at the end
    }
    CHECK(game.Shows(cheat_value_name(cheat.id, cheat.values[cheat.value_count - 1])));
    for (int i = cheat.value_count - 2; i >= -1; --i) {
        step(-1);
        CHECK(cheat_value(cheat.id) == cheat.values[std::max(i, 0)]);
    }
    for (int i = 1; i <= cheat.value_count; ++i) {
        step(0);
        CHECK(cheat_value(cheat.id) == cheat.values[i % cheat.value_count]);
    }
}
void ChangeAll(bool circle_confirms) {
    const Session session;
    InGame game(session.ini);
    TsrSettings::Get().circle_confirms = circle_confirms;
    game.OpenCheats();
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        if (Info(id).key) {
            game.Go(id);
            Change(game, Info(id), [&](int step) { game.Press(step > 0 ? ImGuiKey_RightArrow : step < 0 ? ImGuiKey_LeftArrow : ImGuiKey_Enter); });
            Change(game, Info(id), [&](int step) { game.Press(int(step > 0 ? kRight : step < 0 ? kLeft : circle_confirms ? kB : kA)); });
        }
    }
    CHECK(game.open() && Read(session.ini).empty());
    TsrSettings::Get().circle_confirms = false;
}
void JapaneseMenuButtons() {
    ChangeAll(false);
    ChangeAll(true);
    const Session session;
    InGame game(session.ini);
    TsrSettings::Get().circle_confirms = true;
    game.OpenCheats();
    CHECK(game.Shows("/ B Change") && game.Shows("A / Esc Back"));
    game.Ask();
    CHECK(game.Shows("Circle (B) / Enter Choose") && game.Shows("Cross (A) / Esc Cancel"));
    game.Press(int(kDown));
    game.Press(int(kA)); // Cross goes back
    CHECK(!game.Asking() && game.open() && max_chips_state() == MAX_CHIPS_IDLE);
    game.Ask();
    game.Press(int(kDown));
    game.Press(int(kB)); // Circle confirms
    CHECK(max_chips_state() == MAX_CHIPS_WAITING);
    game.Press(int(kA));
    CHECK(!game.open() && max_chips_state() == MAX_CHIPS_IDLE);
    TsrSettings::Get().circle_confirms = false;
}
// The menu names a button by both names, so it is right with the icons of either controller.
void Icons(const char* icons) {
    const Session session(std::string("controller_icons = ") + icons + "\n");
    {
        Launcher page(session.ini);
        page.Set(Info(CHEAT_INFINITE_EP), 1, Input::kController);
        page.Save();
        CHECK(LauncherSettings(session.ini).Get(kControllerIconsKey) == icons);
    }
    InGame game(session.ini);
    game.OpenCheats();
    CHECK(cheat_value(CHEAT_INFINITE_EP) == 1);
    game.Ask();
    CHECK(game.Shows("Cross (A) / Enter Choose") && game.Shows("Circle (B) / Esc Cancel"));
}

// Three ways to say yes, each only after the question and never with its first answer.
void Asked() {
    static constexpr const char* kNames[] = {"mouse", "keyboard", "controller"};
    for (const Input input : kInputs) {
        const Session session;
        InGame game(session.ini);
        const About about(kNames[int(input)], [&game] { return game.LastRead(); });
        game.OpenCheats();
        game.Go(CHEAT_MAX_META_CHIPS);
        for (const ImGuiKey aside : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow}) {
            game.Press(aside);
            CHECK(!game.Asking());
        }
        const auto confirm = [&] { input == Input::kController ? game.Press(int(kA)) : game.Press(ImGuiKey_Enter); };
        if (input == Input::kMouse) {
            game.Press(ImGuiKey_DownArrow); // to another row, so that pointing brings it back
            game.ClickRow(CHEAT_MAX_META_CHIPS);
        } else {
            confirm();
        }
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(InEffect() == Stored{}); // no other row was meant
        CHECK(game.Asking());
        CHECK(game.Shows("Cancel"));
        CHECK(game.Shows("Give me the most Meta-Chips"));
        game.Press(ImGuiKey_Enter); // the first answer is Cancel
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(!game.Asking());

        game.Ask();
        input == Input::kController ? game.Press(int(kDown)) : game.Press(ImGuiKey_DownArrow);
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        confirm();
        CHECK(max_chips_state() == MAX_CHIPS_WAITING);
        CHECK(!game.Asking());
        confirm(); // no second question while the first is not answered by the game
        CHECK(max_chips_state() == MAX_CHIPS_WAITING);
        CHECK(!game.Asking());

        CHECK(max_chips_claim());
        game.Frames(3);
        max_chips_finish(MAX_CHIPS_DONE);
        CHECK(game.Shows("You have 999,999,999 Meta-Chips now."));
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        game.Seconds(3);
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(!max_chips_claim());
    }
}
void Outcomes() {
    const std::pair<MaxChipsState, const char*> outcomes[] = {{MAX_CHIPS_DONE, "You have 999,999,999 Meta-Chips now."},
                                                              {MAX_CHIPS_ALREADY, "You already have the most Meta-Chips."},
                                                              {MAX_CHIPS_REFUSED, "Nothing changed: your Meta-Chips could not be read."}};
    const Session session;
    InGame game(session.ini);
    const About about("what became of the request", [&game] { return game.LastRead(); });
    game.OpenCheats();
    const auto accept = [&] {
        game.Ask();
        game.Press(ImGuiKey_DownArrow);
        game.Press(ImGuiKey_Enter);
        CHECK(max_chips_state() == MAX_CHIPS_WAITING);
    };
    for (const auto& [state, text] : outcomes) {
        accept();
        CHECK(max_chips_claim());
        max_chips_finish(state);
        CHECK(game.Shows(text));
    }
    accept();
    game.Seconds(2.5); // no save is loaded, or the game shows no Meta-Chips where it is
    CHECK(max_chips_state() == MAX_CHIPS_IDLE);
    CHECK(game.Shows("Nothing changed: go where the game shows your Meta-Chips first."));
    accept();
    game.Press(int(kB));
    CHECK(!game.open());
    CHECK(max_chips_state() == MAX_CHIPS_IDLE); // a closed menu asks for nothing
}

enum class Answer { kNone, kCancel, kTake };
// Which answer the menu took, and the question open again for the next one.
Answer Taken(InGame& game) {
    const bool took = max_chips_state() == MAX_CHIPS_WAITING, none = TsrOptionsUi::CancelQuestion();
    max_chips_dismiss();
    CHECK(!(took && none));
    game.Press(ImGuiKey_Enter);
    REQUIRE(game.Asking());
    return took ? Answer::kTake : none ? Answer::kNone : Answer::kCancel;
}
void ConfirmedInItsFrame() {
    AtSizes(kGameSizes, [&](InGame& game) {
        game.Ask(); // all its letters are drawn once
        game.Press(ImGuiKey_Escape);
        CHECK(!game.Asking());

        game.Key(ImGuiKey_Enter, true);
        CHECK(!game.ReadsQuestion()); // no frame has seen the press yet
        game.Frames(1);
        CHECK(game.ReadsQuestion());
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        game.Key(ImGuiKey_Enter, false);
        game.Frames(1);
        game.Key(ImGuiKey_DownArrow, true);
        game.Frames(1);
        CHECK(game.ReadsQuestion());
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        game.Key(ImGuiKey_DownArrow, false);
        game.Frames(1);
        game.Key(ImGuiKey_Enter, true);
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        game.Frames(1);
        CHECK(max_chips_state() == MAX_CHIPS_WAITING);
        CHECK(!game.ReadsQuestion());
        game.Key(ImGuiKey_Enter, false);
        game.Frames(1);
        max_chips_dismiss();
        game.Press(ImGuiKey_Enter);
        REQUIRE(game.Asking());

        std::array<int, 3> answers{};
        for (const ImVec2& at : game.Edges()) {
            const About pixel("pixel " + std::to_string(int(at.y)));
            game.Point(at);
            CHECK(max_chips_state() == MAX_CHIPS_IDLE); // pointing answers nothing
            game.MouseButton(true);
            CHECK(max_chips_state() == MAX_CHIPS_IDLE);
            game.MouseButton(false);
            const Answer clicked = Taken(game);
            ++answers[size_t(clicked)];
            if (clicked != Answer::kNone) {
                game.Point(at);
                game.Press(ImGuiKey_Enter);
                CHECK(Taken(game) == clicked);
            }
        }
        CHECK(answers[size_t(Answer::kCancel)] > 0);
        CHECK(answers[size_t(Answer::kTake)] > 0);
        CHECK(InEffect() == Stored{});
    });
}
void AskedNothing(InGame& game) {
    CHECK(max_chips_state() == MAX_CHIPS_IDLE);
    CHECK(!max_chips_claim());
    CHECK(game.Asking());
}
void HeldButton(bool pad) {
    Part(pad ? "a held controller button" : "a held key", [pad] {
        const Session session;
        InGame game(session.ini);
        const About about("the menu", [&game] { return game.LastRead(); });
        const auto confirm = [&](bool down) { pad ? game.Button(kA, down) : game.Key(ImGuiKey_Enter, down); };
        game.OpenCheats();
        game.Go(CHEAT_MAX_META_CHIPS);
        confirm(true);
        game.Seconds(1);
        game.Press(ImGuiKey_DownArrow); // to the answer that accepts, with the button still down
        game.Seconds(1);
        AskedNothing(game);
        confirm(false);
        game.Frames(2);
        AskedNothing(game);
        confirm(true); // a new press does
        game.Frames(2);
        CHECK(max_chips_claim());
        max_chips_finish(MAX_CHIPS_DONE);
        game.Seconds(3); // and held on, it asks nothing more
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(!max_chips_claim());
        CHECK(!game.Asking());
        confirm(false);
        game.Frames(2);
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
    });
}
void HeldMouse(std::span<const ImVec2> sizes) {
    AtSizes(sizes, [](InGame& game) {
        game.Ask();
        std::optional<ImVec2> yes;
        for (const ImVec2& at : game.Edges()) {
            game.Point(at);
            game.MouseButton(true);
            game.MouseButton(false);
            if (Taken(game) == Answer::kTake) {
                yes = at;
            }
        }
        REQUIRE(yes.has_value());
        game.Press(ImGuiKey_Escape);

        for (const int row : {int(CHEAT_INFINITE_HEALTH), int(CHEAT_MAX_META_CHIPS)}) { // pressed there while the list is still shown
            game.Go(row);
            game.Point(*yes);
            game.MouseButton(true);
            game.Go(CHEAT_MAX_META_CHIPS);
            game.Press(ImGuiKey_Enter);
            AskedNothing(game);
            game.MouseButton(false);
            AskedNothing(game);
            game.Press(ImGuiKey_Escape);
            CHECK(!game.Asking());
        }
        game.Ask();
        game.Point({yes->x, game.Window()->InnerRect.Min.y + 1}); // pressed beside it, let go on it
        game.MouseButton(true);
        game.Move(*yes);
        game.Frames(2);
        game.MouseButton(false);
        AskedNothing(game);
        for (int click = 0; click < 2; ++click) { // twice in a row, it is one request
            game.Point(*yes);
            game.MouseButton(true);
            game.MouseButton(false);
        }
        CHECK(max_chips_claim());
        CHECK(!max_chips_claim());
        max_chips_finish(MAX_CHIPS_DONE);
        CHECK(!game.Asking());
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(InEffect() == Stored{});
    });
}
void HeldNeverConfirms() {
    HeldButton(true);
    HeldButton(false);
    HeldMouse(kGameSizes);
}
void RequestDropped() {
    const auto gone = [] {
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(!max_chips_claim());
    };
    const Session session, other("cheat_infinite_ep = 1\n");
    const std::pair<const char*, std::function<void(InGame&)>> ways[] = {
        {"the menu is closed with F1", [](InGame& game) { game.F1(); game.Frames(2); }},
        {"the menu is closed with B", [](InGame& game) { game.Press(int(kB)); }},
        {"the menu is closed with Escape", [](InGame& game) { game.Press(ImGuiKey_Escape); }},
        {"its time is over", [](InGame& game) { game.Seconds(2.5); }},
        {"its time is over on another page", [](InGame& game) { game.Press(ImGuiKey_Q); game.Seconds(2.5); }},
        {"another profile is started", [&other](InGame&) { cheats_start(StoredIn(other.ini).data()); }}};
    for (const auto& [name, drop] : ways) {
        InGame game(session.ini);
        const About about(name, [&game] { return game.LastRead(); });
        game.OpenCheats();
        game.Ask();
        game.Press(ImGuiKey_DownArrow);
        game.Press(ImGuiKey_Enter);
        CHECK(max_chips_state() == MAX_CHIPS_WAITING);
        drop(game);
        gone();
        game.Seconds(3);
        gone();
    }
    {
        InGame game(session.ini);
        game.OpenCheats();
        game.Ask();
        game.Press(ImGuiKey_DownArrow);
        game.Press(ImGuiKey_Enter);
        CHECK(max_chips_state() == MAX_CHIPS_WAITING); // and the game is closed like this
    }
    InGame next(other.ini);
    gone();
    CHECK(InEffect() == Just(CHEAT_INFINITE_EP, 1));
    next.OpenCheats();
    CHECK(!next.Asking());
    gone();
    CHECK(Read(session.ini).empty());
}
// Rows can share a pixel when their height is not whole.
void ClickedAsShown() {
    AtSizes(kGameSizes, [&](InGame& game) {
        std::set<int> met;
        for (const int from : {int(CHEAT_INFINITE_HEALTH), int(CHEAT_MAX_META_CHIPS)}) { // a small menu has to be scrolled
            game.Go(from);
            for (const ImVec2& at : game.Edges()) {
                const About pixel("pixel " + std::to_string(int(at.y)));
                game.Point(at);
                const std::optional<int> shown = game.Highlighted();
                game.MouseButton(true);
                game.MouseButton(false);
                std::vector<int> changed;
                for (int id = 0; id < CHEAT_COUNT; ++id) {
                    if (cheat_value(CheatId(id))) {
                        changed.push_back(id);
                        cheat_choose(CheatId(id), 0);
                    }
                }
                if (TsrOptionsUi::CancelQuestion()) {
                    changed.push_back(CHEAT_MAX_META_CHIPS);
                }
                CHECK(max_chips_state() == MAX_CHIPS_IDLE);
                if (!changed.empty()) { // otherwise there is no row
                    CHECK(changed == std::vector<int>{shown.value_or(-1)});
                    met.insert(changed.front());
                }
            }
        }
        CHECK(met.contains(CHEAT_INFINITE_HEALTH));
        CHECK(met.contains(CHEAT_META_CHIPS_MULTIPLIER));
        CHECK(met.contains(CHEAT_MAX_META_CHIPS));
    });
}
// The question's double click: the list that comes back has other rows where the answers were. In a small window the list is
// scrolled, so they are other ones there.
constexpr ImVec2 kDoubleClickSizes[] = {{1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}, {853, 480}};

struct Answers {
    ImVec2 cancel, take;
};
Answers FindAnswers(InGame& game) {
    game.Ask();
    const std::vector<ImVec2> middles = game.Middles();
    REQUIRE(middles.size() == 2);
    game.Press(ImGuiKey_Escape);
    return {middles[0], middles[1]};
}
void DoubleClick(InGame& game, ImVec2 at) {
    game.DoubleClickTime();
    game.Click(at);
    game.ClickAgain();
}
// The game asks for a request in every frame, and carries out what it gets.
int Requests(InGame& game, double seconds) {
    int requests = 0;
    for (int frame = 0; frame < int(seconds * 60); ++frame) {
        if (max_chips_claim()) {
            ++requests;
            max_chips_finish(MAX_CHIPS_DONE);
        }
        game.Frames(1);
    }
    return requests;
}

void AnsweredByMouse(bool take, bool twice) {
    AtSizes(kDoubleClickSizes, [&](InGame& game) {
        const Answers answers = FindAnswers(game);
        game.Ask();
        const ImVec2 at = take ? answers.take : answers.cancel;
        if (twice) {
            DoubleClick(game, at);
            CHECK(ImGui::GetIO().MouseClickedLastCount[0] == 2);
        } else {
            game.Click(at);
        }
        CHECK(max_chips_state() == (take ? MAX_CHIPS_WAITING : MAX_CHIPS_IDLE));
        CHECK(!game.Asking());
        CHECK(game.OnRow(CHEAT_MAX_META_CHIPS));
        CHECK(InEffect() == Stored{});
        CHECK(Requests(game, 3) == int(take));
        CHECK(!game.Asking());
        CHECK(game.open());
        CHECK(Read(game.ini()).empty());
    });
}

struct Behind {
    int cheat;
    ImVec2 at;
    bool take;
};
// The cheats that come up under the answers, each with a place where it does.
std::vector<Behind> BehindTheAnswers(InGame& game) {
    game.Ask();
    const std::vector<std::pair<float, float>> answers = game.Rows(2);
    REQUIRE(answers.size() == 2);
    game.Press(ImGuiKey_Escape);
    std::vector<Behind> behind;
    for (const bool take : {false, true}) {
        const auto [top, bottom] = answers[size_t(take)];
        for (int part = 1; part < 6; ++part) {
            const ImVec2 at(game.Window()->InnerRect.GetCenter().x, std::round(top + (bottom - top) * part / 6));
            game.Point(at);
            const std::optional<int> cheat = game.Highlighted();
            REQUIRE(cheat.has_value());
            if (behind.empty() || behind.back().cheat != *cheat || behind.back().take != take) {
                behind.push_back({*cheat, at, take});
            }
        }
    }
    return behind;
}
void SecondClickOver(CheatKind kind) {
    int met = 0;
    AtSizes(kDoubleClickSizes, [&](InGame& game) {
        for (const Behind& behind : BehindTheAnswers(game)) {
            const CheatInfo& cheat = Info(behind.cheat);
            if (cheat.kind != kind) {
                continue;
            }
            const About over(cheat.name);
            ++met;
            game.Ask();
            DoubleClick(game, behind.at);
            CHECK(InEffect() == Stored{});
            CHECK(Requests(game, 3) == int(behind.take));
            CHECK(!game.Asking());
            game.DoubleClickTime();
            game.ClickAgain(); // a click of its own changes it
            CHECK(InEffect() == Just(cheat.id, cheat.values[1]));
            cheat_choose(cheat.id, 0);
        }
    });
    CHECK(met > 0);
}
void SecondClickOnAnotherPage() {
    static constexpr ImVec2 kSizes[] = {{1280, 720}, {3840, 2160}};
    AtSizes(kSizes, [](InGame& game) {
        for (const bool asking : {true, false}) {
            if (asking) {
                game.Ask();
            }
            const std::vector<ImVec2> tabs = game.Tabs();
            REQUIRE(tabs.size() == TsrOptions::kPages.size());
            for (size_t i = 0; i < tabs.size(); ++i) {
                const TsrOptions::Page page = TsrOptions::kPages[i];
                const About to(TsrOptions::PageName(page));
                if (!game.On(TsrOptions::Page::Cheats)) {
                    game.ToPage(TsrOptions::Page::Cheats);
                }
                if (asking && !game.Asking()) {
                    game.Ask();
                }
                DoubleClick(game, tabs[i]);
                CHECK(game.On(page));
                CHECK(game.Asking() == (asking && page == TsrOptions::Page::Cheats));
                CHECK(max_chips_state() == MAX_CHIPS_IDLE);
                CHECK(InEffect() == Stored{});
                CHECK(Read(game.ini()).empty());
            }
            game.ToPage(TsrOptions::Page::Cheats);
        }
    });
}
void HeldWhileItCloses() {
    const Session session;
    InGame game(session.ini);
    const About about("a held mouse button", [&game] { return game.LastRead(); });
    const auto nothing_done = [&] {
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(InEffect() == Stored{});
        CHECK(Read(session.ini).empty());
    };
    game.OpenCheats();
    const std::vector<ImVec2> rows = game.Middles();
    REQUIRE(rows.size() == CHEAT_COUNT);
    const Answers answers = FindAnswers(game);
    for (const ImVec2& at : {answers.cancel, answers.take}) {
        for (const bool pad : {true, false}) {
            game.Ask();
            game.Point(at);
            game.MouseButton(true);
            pad ? game.Press(int(kB)) : game.Press(ImGuiKey_Escape);
            CHECK(!game.Asking());
            game.MouseButton(false);
            CHECK(!game.Asking());
            CHECK(game.open());
            nothing_done();
        }
    }
    for (const auto& [row, answer] : {std::pair(rows[0], answers.cancel), std::pair(rows[1], answers.take)}) { // the same place in both lists
        game.Point(row);
        game.MouseButton(true);
        game.Go(CHEAT_MAX_META_CHIPS);
        game.Press(ImGuiKey_Enter);
        game.Move(answer);
        game.Frames(2);
        game.MouseButton(false);
        CHECK(game.Asking());
        nothing_done();
        game.Press(ImGuiKey_Escape);
    }
    for (const TsrOptions::Page page : {TsrOptions::Page::Display, TsrOptions::Page::Graphics, TsrOptions::Page::Gameplay}) {
        const About from(TsrOptions::PageName(page));
        game.ToPage(page);
        game.Point(game.Middles().front());
        game.MouseButton(true);
        game.Press(ImGuiKey_E);
        game.MouseButton(false);
        nothing_done();
    }
    game.ToPage(TsrOptions::Page::Cheats);

    for (const bool let_go : {true, false}) { // the menu stays until the button is up, but not for ever
        game.Point(rows[CHEAT_INFINITE_HEALTH]);
        game.MouseButton(true);
        CHECK(!game.F1());
        game.Frames(10);
        CHECK(game.open());
        if (let_go) {
            CHECK(!game.Mouse(false));
            game.Frames(2);
        } else {
            game.Seconds(menu::kReleaseTimeoutSeconds);
        }
        CHECK(!game.open());
        nothing_done();
        CHECK(game.Mouse(true));
        CHECK(game.Mouse(false));
        game.OpenCheats();
        game.ClickAgain(); // the first one after it, without moving the mouse
        CHECK(InEffect() == Just(CHEAT_INFINITE_HEALTH, 1));
        cheat_choose(CHEAT_INFINITE_HEALTH, 0);
    }
}
void ClickAfterFocus() {
    for (const bool let_go : {true, false}) { // whether the window hears that the button went up elsewhere
        const Session session;
        InGame game(session.ini);
        const About about(let_go ? "let go while away" : "not heard of again", [&game] { return game.LastRead(); });
        game.OpenCheats();
        const Answers answers = FindAnswers(game);
        game.Ask();
        game.Point(answers.take);
        game.MouseButton(true);
        CHECK(game.Focus(false)); // the window needs it too
        game.Frames(2);
        if (let_go) {
            game.MouseButton(false);
        }
        CHECK(game.Focus(true));
        game.Frames(2);
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(game.Asking());
        CHECK(InEffect() == Stored{});

        game.ClickAgain();
        CHECK(!game.Asking());
        CHECK(Requests(game, 3) == 1);
        CHECK(InEffect() == Stored{});
        game.DoubleClickTime();
        game.ClickAgain();
        CHECK(InEffect() != Stored{}); // the list has its clicks as before
    }
}
void ClicksOfTheirOwn() {
    const Session session;
    InGame game(session.ini);
    const About about("clicks of their own", [&game] { return game.LastRead(); });
    game.OpenCheats();
    const std::vector<ImVec2> rows = game.Middles();
    REQUIRE(rows.size() == CHEAT_COUNT);
    const Answers answers = FindAnswers(game);
    for (const bool quickly : {false, true}) { // the same row twice
        game.DoubleClickTime();
        game.Click(rows[CHEAT_INFINITE_EP]);
        CHECK(InEffect() == Just(CHEAT_INFINITE_EP, 1));
        if (!quickly) {
            game.DoubleClickTime();
        }
        game.ClickAgain();
        CHECK(InEffect() == Stored{});
    }
    game.Click(rows[CHEAT_INFINITE_HEALTH]); // two rows in a row
    game.Click(rows[CHEAT_ONE_HIT_KILL]);
    CHECK(cheat_value(CHEAT_INFINITE_HEALTH) == 1);
    CHECK(cheat_value(CHEAT_ONE_HIT_KILL) == 1);
    cheat_choose(CHEAT_INFINITE_HEALTH, 0);
    cheat_choose(CHEAT_ONE_HIT_KILL, 0);

    const CheatInfo& damage = Info(CHEAT_DAMAGE_MULTIPLIER);
    game.Click({game.Side(), rows[CHEAT_DAMAGE_MULTIPLIER].y}); // up by its arrow, as fast as one can
    for (int i = 2; i < damage.value_count; ++i) {
        game.ClickAgain();
    }
    CHECK(InEffect() == Just(CHEAT_DAMAGE_MULTIPLIER, damage.values[damage.value_count - 1]));
    cheat_choose(CHEAT_DAMAGE_MULTIPLIER, 0);

    game.Ask();
    game.Click(answers.cancel);
    game.Click(rows[CHEAT_INFINITE_HEALTH]); // at once, but elsewhere
    CHECK(InEffect() == Just(CHEAT_INFINITE_HEALTH, 1));
    cheat_choose(CHEAT_INFINITE_HEALTH, 0);
    game.Ask();
    game.Click(answers.cancel);
    game.DoubleClickTime();
    game.ClickAgain(); // in the same place, but later
    CHECK(InEffect() != Stored{});
    CHECK(max_chips_state() == MAX_CHIPS_IDLE);

    const std::vector<ImVec2> tabs = game.Tabs();
    REQUIRE(tabs.size() == TsrOptions::kPages.size());
    for (size_t i = 0; i < tabs.size(); ++i) {
        game.Click(tabs[i]);
        CHECK(game.On(TsrOptions::kPages[i]));
    }
}
void DoubleClickBetweenRows() {
    AtSizes(kDoubleClickSizes, [&](InGame& game) {
        const float x = game.Window()->InnerRect.GetCenter().x;
        const std::vector<std::pair<float, float>> rows = game.Rows();
        REQUIRE(rows.size() >= 3);
        for (const float y : {rows[0].second, rows[1].first, rows[1].second, rows[2].first}) {
            const About pixel("pixel " + std::to_string(int(y)));
            game.DoubleClickTime();
            game.Point({x, y});
            const std::optional<int> shown = game.Highlighted();
            REQUIRE(shown.has_value());
            game.ClickAgain();
            CHECK(InEffect() == Just(CheatId(*shown), 1));
            game.ClickAgain();
            CHECK(InEffect() == Stored{}); // both on the same one
        }
        game.Ask();
        const std::vector<std::pair<float, float>> answers = game.Rows();
        REQUIRE(answers.size() == 2);
        game.Press(ImGuiKey_Escape);
        for (const float y : {answers[0].second - 1, answers[0].second, answers[1].first, answers[1].first + 1}) {
            const About pixel("answer at pixel " + std::to_string(int(y)));
            game.Ask();
            game.Point({x, y});
            game.Press(ImGuiKey_Enter); // the one that is shown as chosen
            const MaxChipsState chosen = max_chips_state();
            max_chips_dismiss();
            game.Ask();
            DoubleClick(game, {x, y});
            CHECK(max_chips_state() == chosen);
            CHECK(!game.Asking());
            CHECK(InEffect() == Stored{});
            max_chips_dismiss();
        }
    });
}
void HeldAnswer(bool pad) {
    const Session session;
    InGame game(session.ini);
    const About about(pad ? "controller" : "keyboard", [&game] { return game.LastRead(); });
    const auto confirm = [&](bool down) { return pad ? game.Button(kA, down) : game.Key(ImGuiKey_Enter, down); };
    const auto press = [&] {
        confirm(true);
        game.Frames(2);
        confirm(false);
        game.Frames(2);
    };
    const auto ask = [&](bool take) {
        game.Ask();
        if (take) {
            pad ? game.Press(int(kDown)) : game.Press(ImGuiKey_DownArrow);
        }
    };
    game.OpenCheats();
    for (const bool take : {true, false}) {
        const About answer(take ? "accepted" : "cancelled");
        ask(take);
        confirm(true);
        for (int i = 0; !pad && i < 10; ++i) { // the keyboard repeats a held key
            confirm(true);
        }
        CHECK(Requests(game, 3) == int(take));
        CHECK(!game.Asking());
        CHECK(!confirm(false));
        CHECK(Requests(game, 1) == 0);
        CHECK(!game.Asking());
    }
    ask(true); // twice in a row
    press();
    press();
    CHECK(!game.Asking());
    CHECK(Requests(game, 3) == 1);
    ask(false); // the second one is on Max Meta-Chips, and asks again with Cancel chosen
    press();
    press();
    CHECK(game.Asking());
    press();
    CHECK(!game.Asking());
    CHECK(Requests(game, 1) == 0);

    ask(true); // and the menu closed with it down
    confirm(true);
    game.Frames(2);
    CHECK(max_chips_state() == MAX_CHIPS_WAITING);
    CHECK(!game.F1());
    game.Frames(10);
    CHECK(game.open());
    CHECK(!confirm(false));
    game.Frames(2);
    CHECK(!game.open());
    CHECK(Requests(game, 1) == 0);
    CHECK(InEffect() == Stored{});
}
void CancelledWithCircleConfirming() {
    const Session session;
    InGame game(session.ini);
    TsrSettings::Get().circle_confirms = true;
    game.OpenCheats();
    const Answers answers = FindAnswers(game);
    const std::pair<const char*, std::function<void()>> ways[] = {
        {"Cross", [&] { game.Press(int(kA)); }},
        {"Cross on the answer that accepts", [&] { game.Press(int(kDown)); game.Press(int(kA)); }},
        {"Cross held", [&] { game.Button(kA, true); game.Seconds(2); game.Button(kA, false); game.Frames(2); }},
        {"Circle on Cancel", [&] { game.Press(int(kB)); }},
        {"Escape", [&] { game.Press(ImGuiKey_Escape); }},
        {"a click", [&] { game.Click(answers.cancel); }},
        {"a double click", [&] { DoubleClick(game, answers.cancel); }}};
    for (const auto& [name, cancel] : ways) {
        const About about(name, [&game] { return game.LastRead(); });
        game.Ask();
        cancel();
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(!game.Asking());
        CHECK(game.open());
        CHECK(Requests(game, 1) == 0);
        CHECK(InEffect() == Stored{});
    }
    TsrSettings::Get().circle_confirms = false;
}
void NoClickForTheGame() {
    const Session session;
    InGame game(session.ini);
    game.OpenCheats();
    const Answers answers = FindAnswers(game);
    const std::pair<const char*, std::function<void()>> ways[] = {
        {"F1", [&] { CHECK(!game.F1()); }},
        {"Escape", [&] { CHECK(!game.Key(ImGuiKey_Escape, true)); CHECK(!game.Key(ImGuiKey_Escape, false)); }},
        {"B", [&] { CHECK(!game.Button(kB, true)); game.Frames(2); CHECK(!game.Button(kB, false)); }}};
    for (const ImVec2& at : {answers.cancel, answers.take}) {
        game.Ask();
        game.DoubleClickTime();
        CHECK(!game.Move(at));
        game.Frames(2);
        for (int click = 0; click < 2; ++click) {
            CHECK(!game.Mouse(true));
            game.Frames(1);
            CHECK(!game.Mouse(false));
            game.Frames(1);
        }
        CHECK(game.open());
        max_chips_dismiss();
        for (const auto& [name, close] : ways) { // in the middle of the second click
            const About about(name, [&game] { return game.LastRead(); });
            game.Ask();
            game.DoubleClickTime();
            game.Click(at);
            CHECK(!game.Mouse(true));
            game.Frames(1);
            close();
            game.Frames(5);
            CHECK(game.open());
            CHECK(!game.Mouse(false));
            game.Frames(2);
            CHECK(!game.open());
            CHECK(max_chips_state() == MAX_CHIPS_IDLE);
            CHECK(InEffect() == Stored{});
            CHECK(game.Mouse(true));
            CHECK(game.Mouse(false));
            game.OpenCheats();
        }
    }
    game.ToPage(TsrOptions::Page::Display); // hasty clicks in one slow frame, with the key that closes the menu
    const ImVec2 row = game.Middles().front();
    game.Move(row);
    game.Frames(2);
    for (int click = 0; click < 3; ++click) {
        CHECK(!game.Move({row.x + float(click), row.y}));
        CHECK(!game.Mouse(true));
        CHECK(!game.Mouse(false));
    }
    CHECK(!game.F1());
    for (int i = 0; i < 8 && game.open(); ++i) { // no frame is drawn for a closed menu
        game.Frames(1);
    }
    CHECK(!game.open());
    CHECK(!game.F1()); // on the same page again
    game.Frames(8);
    CHECK(game.open());
    CHECK(Read(session.ini).empty());
}
void AppliedOnce() {
    const Session session;
    InGame game(session.ini);
    game.OpenCheats();
    const Answers answers = FindAnswers(game);
    for (const int clicks : {2, 3, 6}) {
        for (const bool between : {true, false}) { // when the game gets to it: between two clicks, or after the last
            const About about(std::to_string(clicks) + (between ? " clicks, done between them" : " clicks, done after them"),
                              [&game] { return game.LastRead(); });
            game.Ask();
            game.DoubleClickTime();
            game.Move(answers.take);
            game.Frames(2);
            int requests = 0;
            for (int click = 0; click < clicks; ++click) {
                game.ClickAgain();
                requests += between ? Requests(game, 0.05) : 0;
            }
            requests += Requests(game, 3);
            CHECK(requests == 1);
            CHECK(!game.Asking());
            CHECK(InEffect() == Stored{});
        }
    }
    game.Ask();
    game.Click(answers.take);
    game.Press(ImGuiKey_Enter); // and with the other hand
    game.Press(int(kA));
    CHECK(Requests(game, 3) == 1);
    CHECK(!game.Asking());
}
void NothingElseChanged() {
    static constexpr char kText[] = "cheat_infinite_ep = 1\ncheat_damage_multiplier = 4\ncheat_meta_chips_multiplier = 2\n";
    AtSizes(kDoubleClickSizes, [](InGame& game) {
        const Stored before = InEffect();
        CHECK(before == StoredIn(game.ini()));
        CHECK(before != Stored{});
        game.Ask();
        const std::vector<std::pair<float, float>> answers = game.Rows(2);
        REQUIRE(answers.size() == 2);
        game.Press(ImGuiKey_Escape);
        const ImRect box = game.Window()->InnerRect;
        for (const auto& [top, bottom] : answers) {
            for (const float x : {box.Min.x + game.Window()->WindowPadding.x * 2, box.GetCenter().x, game.Side()}) {
                for (const float share : {0.2f, 0.8f}) {
                    game.Ask();
                    DoubleClick(game, {x, std::round(top + (bottom - top) * share)});
                    CHECK(InEffect() == before);
                    CHECK(!game.Asking());
                    max_chips_dismiss();
                }
            }
        }
        CHECK(Read(game.ini()) == kText);
    }, kText);
}
void AskedAgain() {
    const auto cancelled = [](InGame& game, const Answers& answers) {
        game.Ask();
        DoubleClick(game, answers.cancel);
        CHECK(!game.Asking());
        CHECK(Requests(game, 1) == 0);
        game.ClickRow(CHEAT_MAX_META_CHIPS);
        CHECK(game.Asking());
        game.ClickAgain(); // the rest of that double click answers nothing
        CHECK(game.Asking());
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        REQUIRE(game.Asking());
        game.Press(ImGuiKey_Enter); // Cancel is the one chosen
        CHECK(!game.Asking());
        CHECK(Requests(game, 1) == 0);
    };
    const auto accepted = [](InGame& game, const Answers& answers) {
        game.Ask();
        DoubleClick(game, answers.take);
        CHECK(Requests(game, 3) == 1);
        game.Ask();
        DoubleClick(game, answers.take);
        game.Seconds(2.5);
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(game.Shows("Nothing changed: go where the game shows your Meta-Chips first."));
    };
    const auto opened_again = [](InGame& game) {
        game.Press(int(kB));
        REQUIRE(!game.open());
        game.OpenCheats();
        CHECK(!game.Asking());
        CHECK(InEffect() == Stored{});
    };
    const std::pair<const char*, std::function<void(InGame&, const Answers&)>> parts[] = {
        {"cancelled", cancelled}, {"accepted", accepted}, {"cancelled and accepted", [&](InGame& game, const Answers& answers) {
            cancelled(game, answers);
            accepted(game, answers);
        }}};
    for (const auto& [name, use] : parts) {
        Part(name, [&] {
            const Session session;
            InGame game(session.ini);
            const About about("the menu", [&game] { return game.LastRead(); });
            game.OpenCheats();
            const Answers answers = FindAnswers(game);
            for (int round = 0; round < 2; ++round) {
                use(game, answers);
                opened_again(game);
            }
        });
    }
    Part("the menu closed between two clicks", [] {
        const Session session;
        InGame game(session.ini);
        const About about("the menu", [&game] { return game.LastRead(); });
        game.F1();
        game.Frames(2);
        REQUIRE(game.On(TsrOptions::Page::Display));
        const bool before = TsrSettings::Get().vsync;
        game.ClickSetting(Id::VSync);
        REQUIRE(TsrSettings::Get().vsync != before);
        CHECK(Changed({}, SavedIn(session.ini)) == std::set<std::string>{"VSync"});
        for (int toggle = 0; toggle < 2; ++toggle) { // no time passes in a menu that is closed
            game.F1();
            game.Frames(2);
        }
        CHECK(game.open());
        game.ClickAgain();
        CHECK(ImGui::GetIO().MouseClickedLastCount[0] == 2);
        CHECK(TsrSettings::Get().vsync == before);
        CHECK(Read(session.ini).find("vsync = 1") != std::string::npos && Read(session.ini).find("display_aspect") == std::string::npos);
    });
}

// ---------------------------------------------------------------- the Display page ---

constexpr float kScales[] = {1.0f, 1.5f, 2.25f};
constexpr const char* kInputNames[] = {"mouse", "keyboard", "controller"};

// Only VSync may change, in the running game, in the file and for the next start.
void OnlyVSync(InGame& game, Input input) {
    const bool before = TsrSettings::Get().vsync;
    const Saved saved = SavedIn(game.ini());
    game.Change(Id::VSync, input);
    CHECK(TsrSettings::Get().vsync != before);
    CHECK(Changed(saved, SavedIn(game.ini())) == std::set<std::string>{"VSync"});
    TsrSettings::Values next;
    CHECK(TsrSettings::Read(Utf8(game.ini()), next) && next.vsync != before);
}
template <typename Run> void OnDisplay(Run&& run) {
    for (const float scale : kScales) {
        for (const Input input : kInputs) {
            Part(std::string(kInputNames[int(input)]) + " at " + std::to_string(int(scale * 100)) + "%", [&] {
                const Session session("vsync = 1\ndisplay_aspect = 16:9\n");
                InGame game(session.ini, {1280, 720}, true, scale);
                const About about("the menu", [&game] { return game.LastRead(); });
                game.F1();
                game.Frames(2);
                run(game, input);
            });
        }
    }
}
void VSyncByEveryInput() {
    OnDisplay([](InGame& game, Input input) {
        OnlyVSync(game, input);
        OnlyVSync(game, input);
    });
}
void VSyncAfterAspectRatio() {
    OnDisplay([](InGame& game, Input input) {
        for (size_t i = 1; i <= std::size(TsrOptions::kDisplayAspects); ++i) {
            const TsrOptions::Choice& aspect = TsrOptions::kDisplayAspects[i % std::size(TsrOptions::kDisplayAspects)];
            const About about{std::string(aspect.label)};
            const bool wide = TsrOptions::WiderAspect(aspect.value), tall = TsrOptions::TallerAspect(aspect.value);
            Saved saved = SavedIn(game.ini());
            game.Change(Id::AspectRatio, input);
            CHECK(Changed(saved, SavedIn(game.ini())) == std::set<std::string>{"Aspect Ratio"});
            CHECK(SavedIn(game.ini()).at("Aspect Ratio") == aspect.value);

            const Id view = tall ? Id::TrueAspectRatio : Id::TrueUltrawide;
            const std::string label = TsrOptions::SettingOf(view).label;
            saved = SavedIn(game.ini());
            game.Change(view, input);
            CHECK(game.Chosen() && game.Chosen()->id == view); // also where the shape leaves it disabled
            CHECK(Changed(saved, SavedIn(game.ini())) == (wide || tall ? std::set<std::string>{label} : std::set<std::string>{}));
            OnlyVSync(game, input);
        }
    });
}
void VSyncAfterTheQuestion() {
    AtSizes(kGameSizes, [](InGame& game) {
        const Answers answers = FindAnswers(game);
        const ImVec2 display = game.Tabs().front();
        game.ToPage(TsrOptions::Page::Display);
        const ImVec2 vsync = game.PlaceOf(Id::VSync);
        for (const bool twice : {false, true}) {
            const About about(twice ? "closed by a double click" : "closed by one click");
            game.ToPage(TsrOptions::Page::Cheats);
            game.Ask();
            game.DoubleClickTime();
            twice ? DoubleClick(game, answers.cancel) : game.Click(answers.cancel);
            CHECK(!game.Asking() && Requests(game, 0.05) == 0);
            const bool before = TsrSettings::Get().vsync;
            game.Click(display);
            CHECK(game.On(TsrOptions::Page::Display) && TsrSettings::Get().vsync == before);
            game.Click(vsync);
            CHECK(ImGui::GetIO().MouseClickedLastCount[0] == 1);
            CHECK(TsrSettings::Get().vsync != before);
            CHECK(Changed({}, SavedIn(game.ini())) == std::set<std::string>{"VSync"});
            CHECK(InEffect() == Stored{});
        }
    });
}
// The place VSync had before Aspect Ratio was listed above it. What the checks above ask has to tell the difference.
void AnotherRowClicked() {
    const Session session;
    InGame game(session.ini);
    const About about("the menu", [&game] { return game.LastRead(); });
    game.F1();
    game.Frames(2);
    const std::vector<InGame::NamedRow> rows = game.NamedRows();
    REQUIRE(rows.size() == 4);
    CHECK(rows[1].label == "Aspect Ratio" && rows[3].label == "VSync");
    const bool before = TsrSettings::Get().vsync;
    game.Click(rows[1].at);
    CHECK(TsrSettings::Get().vsync == before);
    CHECK(Changed({}, SavedIn(session.ini)) == std::set<std::string>{"Aspect Ratio"});
    CHECK(game.LastRead().find("row found: Aspect Ratio") != std::string::npos);
    CHECK(game.LastRead().find("under the mouse: Aspect Ratio") != std::string::npos);
}
void RowsThatMoved() {
    struct Features {
        const unsigned before = TsrSettings::Get().features;
        ~Features() { TsrSettings::Get().features = before; }
    } const features;
    const Session session;
    InGame game(session.ini);
    const About about("the menu", [&game] { return game.LastRead(); });
    game.F1();
    game.ToPage(TsrOptions::Page::Graphics);
    TsrSettings::Get().features = 0;
    game.Frames(2);
    const ImVec2 without = game.PlaceOf(Id::Presentation);
    TsrSettings::Get().features = TsrSettings::RenderResolution; // one more row above it
    game.Frames(2);
    const ImVec2 with = game.PlaceOf(Id::Presentation);
    CHECK(with.y > without.y);
    game.Point(without);
    CHECK(game.Chosen() && game.Chosen()->id != Id::Presentation);
    const int before = TsrSettings::Get().presentation;
    game.ClickSetting(Id::Presentation);
    CHECK(TsrSettings::Get().presentation != before);
    CHECK(Changed({}, SavedIn(session.ini)) == std::set<std::string>{"Presentation"});
    game.ClickSetting(Id::Presentation);
    CHECK(TsrSettings::Get().presentation == before);
}
// Two clicks that do not count as a double click are what the menu took them for before: the checks above have to notice.
void DoubleClickNotKnown() {
    std::set<CheatKind> kinds;
    AtSizes(kDoubleClickSizes, [&](InGame& game) {
        const float time = ImGui::GetIO().MouseDoubleClickTime;
        for (const Behind& behind : BehindTheAnswers(game)) {
            const CheatInfo& cheat = Info(behind.cheat);
            if (cheat.kind == CHEAT_ACTION) {
                continue;
            }
            const About over(cheat.name);
            kinds.insert(cheat.kind);
            for (const bool known : {false, true}) {
                game.Ask();
                ImGui::GetIO().MouseDoubleClickTime = known ? time : 0.0f;
                DoubleClick(game, behind.at);
                CHECK(InEffect() == (known ? Stored{} : Just(cheat.id, cheat.values[1])));
                CHECK(Requests(game, 3) == int(behind.take));
                cheat_choose(cheat.id, 0);
            }
        }
    });
    CHECK(kinds == (std::set<CheatKind>{CHEAT_SWITCH, CHEAT_MULTIPLIER}));

    const Session session;
    InGame game(session.ini);
    game.OpenCheats();
    game.Ask();
    const std::vector<ImVec2> tabs = game.Tabs();
    REQUIRE(!tabs.empty());
    ImGui::GetIO().MouseDoubleClickTime = 0.0f;
    DoubleClick(game, tabs.front());
    CHECK(game.On(TsrOptions::kPages.front()));
    CHECK(!Read(session.ini).empty()); // a setting of the page behind
}
void Cancelled() {
    const Session session;
    InGame game(session.ini);
    game.OpenCheats();
    const std::pair<const char*, std::function<void()>> ways[] = {
        {"B", [&] { game.Press(int(kB)); }},
        {"Escape", [&] { game.Press(ImGuiKey_Escape); }},
        {"the first answer", [&] { game.Press(ImGuiKey_UpArrow); game.Press(ImGuiKey_Enter); }},
        {"another page", [&] { game.Press(ImGuiKey_E); game.Press(ImGuiKey_Q); }}};
    for (const auto& [name, cancel] : ways) {
        const About about(name);
        game.Ask();
        game.Press(ImGuiKey_DownArrow); // on the answer that accepts
        cancel();
        CHECK(game.open());
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(!game.Asking());
    }
    game.Ask();
    game.Press(ImGuiKey_DownArrow);
    game.F1();
    game.Frames(2);
    CHECK(!game.open());
    CHECK(max_chips_state() == MAX_CHIPS_IDLE);
    game.F1();
    game.Frames(2);
    CHECK(!game.Asking());
}
void Held() {
    const Session session;
    InGame game(session.ini);
    game.OpenCheats();
    game.Go(CHEAT_INFINITE_HEALTH);
    game.Button(kA, true);
    game.Seconds(2);
    CHECK(cheat_value(CHEAT_INFINITE_HEALTH) == 1); // once, however long
    game.Button(kA, false);
    game.Frames(2);
    game.Go(CHEAT_MAX_META_CHIPS);
    game.Button(kA, true);
    game.Seconds(2);
    CHECK(max_chips_state() == MAX_CHIPS_IDLE); // the press that asks does not answer
    CHECK(game.Asking());
    game.Button(kA, false);
    game.Press(ImGuiKey_DownArrow);
    game.Button(kA, true);
    game.Seconds(0.5);
    CHECK(max_chips_claim());
    CHECK(!game.Asking());
    max_chips_finish(MAX_CHIPS_DONE);
    game.Seconds(2);
    CHECK(max_chips_state() == MAX_CHIPS_IDLE);
    CHECK(!game.Asking());
}
void SessionOnly() {
    const Session session("cheat_infinite_ep = 1\ncheat_damage_multiplier = 4\n");
    const std::string before = Read(session.ini);
    InGame game(session.ini);
    game.OpenCheats();
    game.Go(CHEAT_INFINITE_EP);
    CHECK(game.Shows("On") && game.Shows("4x"));
    game.Press(ImGuiKey_LeftArrow);
    game.Go(CHEAT_DAMAGE_MULTIPLIER);
    game.Press(ImGuiKey_RightArrow);
    CHECK(cheat_value(CHEAT_INFINITE_EP) == 0 && cheat_value(CHEAT_DAMAGE_MULTIPLIER) == 10);
    game.F1();
    game.Frames(2);
    CHECK(!game.open() && cheat_value(CHEAT_INFINITE_EP) == 0 && cheat_value(CHEAT_DAMAGE_MULTIPLIER) == 10);
    game.OpenCheats();
    CHECK(game.Shows("10x") && !game.Shows("4x"));
    CHECK(Read(session.ini) == before);
}
void OnlyTheLauncherStores() {
    const Session session("cheat_infinite_ep = 1\n");
    {
        InGame game(session.ini);
        game.OpenCheats();
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            if (Info(id).key) {
                game.Go(id);
                game.Press(ImGuiKey_RightArrow);
            }
        }
        game.Press(ImGuiKey_Q); // another page's setting is stored, and brings none of them along
        game.Press(ImGuiKey_RightArrow);
        game.Press(ImGuiKey_LeftArrow);
    }
    CHECK(StoredIn(session.ini) == Just(CHEAT_INFINITE_EP, 1));
    const std::string text = Read(session.ini);
    CHECK(text.find("cheat_infinite_health") == std::string::npos && text.find("meta_chips") == std::string::npos);
}
void NextStart() {
    const Session session("cheat_infinite_ep = 1\n");
    for (int start = 0; start < 2; ++start) {
        InGame game(session.ini);
        CHECK(cheat_value(CHEAT_INFINITE_EP) == 1 && cheat_value(CHEAT_INFINITE_HEALTH) == 0);
        game.OpenCheats();
        game.Go(CHEAT_INFINITE_HEALTH);
        game.Press(ImGuiKey_Enter);
        game.Go(CHEAT_INFINITE_EP);
        game.Press(ImGuiKey_Enter);
        CHECK(cheat_value(CHEAT_INFINITE_EP) == 0 && cheat_value(CHEAT_INFINITE_HEALTH) == 1);
    }
}
void NotAvailableInGame() {
    const Session session("cheat_infinite_health = 1\n");
    InGame game(session.ini, {1920, 1080}, false);
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        cheat_set_unavailable(CheatId(id), id == CHEAT_INFINITE_EP ? nullptr : "Not available for this version of the game.");
    }
    game.OpenCheats();
    CHECK(game.Shows("Unavailable") && game.Shows("Not available for this version of the game."));
    for (const ImGuiKey key : {ImGuiKey_Enter, ImGuiKey_RightArrow, ImGuiKey_LeftArrow}) {
        game.Press(key);
        CHECK(cheat_value(CHEAT_INFINITE_HEALTH) == 0);
    }
    for (int i = 0; i < CHEAT_MAX_META_CHIPS; ++i) {
        game.Press(ImGuiKey_DownArrow);
    }
    game.Press(ImGuiKey_Enter);
    CHECK(!game.Asking() && !max_chips_request());
    game.Go(CHEAT_INFINITE_EP);
    game.Press(ImGuiKey_Enter);
    CHECK(cheat_value(CHEAT_INFINITE_EP) == 1);
}
void EveryScreen() {
    for (const ImVec2& size : kGameSizes) {
        const About about(std::to_string(int(size.x)) + "x" + std::to_string(int(size.y)));
        const Session session;
        InGame game(session.ini, size);
        game.OpenCheats();
        const ImGuiWindow& window = *game.Window();
        CHECK(window.Pos.x >= 0 && window.Pos.y >= 0 && window.Pos.x + window.Size.x <= size.x && window.Pos.y + window.Size.y <= size.y);
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            game.Go(id);
            CHECK(game.Shows(Info(id).name) && game.Shows("Esc Back"));
        }
        game.Ask();
        CHECK(game.Shows("Give me the most Meta-Chips") && game.Shows("Esc Cancel"));
    }
}
void CancelNeverConfirms() {
    for (const bool circle_confirms : {false, true}) {
        const Session session;
        InGame game(session.ini);
        TsrSettings::Get().circle_confirms = circle_confirms;
        for (int row = 0; row < 2; ++row) {
            game.OpenCheats();
            game.Ask();
            for (int i = 0; i < row; ++i) {
                game.Press(ImGuiKey_DownArrow);
            }
            for (int i = 0; i < 5; ++i) { // again and again, until the menu is closed
                game.Press(int(circle_confirms ? kA : kB));
                CHECK(max_chips_state() == MAX_CHIPS_IDLE);
            }
            CHECK(!game.open());
            CHECK(!max_chips_claim());
        }
        TsrSettings::Get().circle_confirms = false;
    }
}

// -------------------------------------------------- the question again, and the time of a double click ---

constexpr float kLimits[] = {0.2f, 0.5f, 0.9f}; // from the fastest to the slowest that Windows can be set to
constexpr float kMoment = 1.0f / 1024;

// On the Cheats page of a menu of its own, once for each time a double click can take.
template <typename Run> void AtLimits(ImVec2 size, Run&& run) {
    for (const float limit : kLimits) {
        Part("double click of " + std::to_string(int(limit * 1000 + 0.5f)) + " ms", [&] {
            AtSizes(std::span(&size, 1), [&](InGame& game) {
                game.SetDoubleClickTime(limit);
                run(game, limit);
            });
        });
    }
}

void AskedAfterCancel(bool later) {
    AtLimits({1920, 1080}, [later](InGame& game, float limit) {
        const std::vector<ImVec2> rows = game.Middles();
        REQUIRE(rows.size() == CHEAT_COUNT);
        const Answers answers = FindAnswers(game);
        for (const bool mouse : {false, true}) {
            const About by(mouse ? "by mouse" : "by keyboard");
            const auto cancel_and_ask = [&] {
                game.Ask();
                game.DoubleClickTime();
                game.Click(answers.cancel);
                if (later) {
                    game.DoubleClickTime();
                }
                CHECK((ImGui::GetTime() - ImGui::GetIO().MouseClickedTime[0] > limit) == later);
                CHECK(max_chips_state() == MAX_CHIPS_IDLE);
                mouse ? game.Click(rows[CHEAT_MAX_META_CHIPS]) : game.Press(ImGuiKey_Enter);
                REQUIRE(game.Asking());
                CHECK(max_chips_state() == MAX_CHIPS_IDLE);
            };
            cancel_and_ask();
            game.Press(ImGuiKey_Enter); // Cancel is the first one again
            CHECK(!game.Asking());
            CHECK(Requests(game, 3) == 0);
            cancel_and_ask();
            game.Click(answers.take);
            CHECK(!game.Asking());
            CHECK(Requests(game, 3) == 1);
            CHECK(InEffect() == Stored{});
        }
    });
}

void AroundTheLimit(float after) {
    const bool own = after >= 0; // Dear ImGui counts a click on, up to but not at the limit
    for (const ImVec2& size : {ImVec2(1920, 1080), ImVec2(853, 480)}) {
        AtLimits(size, [&](InGame& game, float limit) {
            std::set<bool> met;
            for (const Behind& behind : BehindTheAnswers(game)) {
                const CheatInfo& cheat = Info(behind.cheat);
                const About over(std::string(cheat.name) + (behind.take ? " behind the answer that accepts" : " behind Cancel"));
                game.Ask();
                game.DoubleClickTime();
                CHECK(game.TwoClicks(behind.at, limit, after) == (own ? 1 : 2));
                if (cheat.kind == CHEAT_ACTION) {
                    CHECK(game.Asking() == (own && !behind.take));
                    CHECK(InEffect() == Stored{});
                } else {
                    met.insert(behind.take);
                    CHECK(!game.Asking());
                    CHECK(InEffect() == (own ? Just(cheat.id, cheat.values[1]) : Stored{}));
                    cheat_choose(cheat.id, 0);
                }
                CHECK(Requests(game, 3) == int(behind.take));
                if (game.Asking()) {
                    game.Press(ImGuiKey_Escape);
                }
            }
            CHECK(met.size() == 2);
            game.Go(CHEAT_INFINITE_HEALTH);
            const ImVec2 row = game.Middles().front(); // two clicks on one row are always two
            game.DoubleClickTime();
            game.TwoClicks(row, limit, after);
            CHECK(InEffect() == Stored{});
            game.ClickAgain();
            CHECK(InEffect() == Just(CHEAT_INFINITE_HEALTH, 1));
            cheat_choose(CHEAT_INFINITE_HEALTH, 0);
        });
    }
}

void TenTimes(bool (*take)(int), bool circle_confirms = false) {
    static constexpr const char* kNames[] = {"mouse", "keyboard", "controller"};
    for (const Input input : kInputs) {
        Part(kNames[int(input)], [&] {
            const Session session;
            InGame game(session.ini);
            const About about("the menu", [&game] { return game.LastRead(); });
            TsrSettings::Get().circle_confirms = circle_confirms;
            game.OpenCheats();
            const std::vector<ImVec2> rows = game.Middles();
            REQUIRE(rows.size() == CHEAT_COUNT);
            const Answers answers = FindAnswers(game);
            const auto confirm = [&] { input == Input::kController ? game.Press(int(circle_confirms ? kB : kA)) : game.Press(ImGuiKey_Enter); };
            for (int i = 0; i < 10; ++i) {
                const About round("time " + std::to_string(i + 1));
                if (input == Input::kMouse) {
                    game.Click(rows[CHEAT_MAX_META_CHIPS]);
                    REQUIRE(game.Asking());
                    game.Click(take(i) ? answers.take : answers.cancel);
                } else {
                    game.Go(CHEAT_MAX_META_CHIPS);
                    confirm();
                    REQUIRE(game.Asking());
                    if (take(i)) {
                        input == Input::kController ? game.Press(int(kDown)) : game.Press(ImGuiKey_DownArrow);
                    }
                    confirm();
                }
                CHECK(!game.Asking());
                CHECK(Requests(game, 0.1) == int(take(i)));
                CHECK(max_chips_state() == MAX_CHIPS_IDLE);
                CHECK(InEffect() == Stored{});
            }
        });
    }
}

// A menu that ends in the middle of something, and the next one in a context of its own: nothing of the first is left in it.
void Left(const char* name, const std::function<void(InGame&)>& leave, const std::function<void(InGame&)>& first = {}) {
    Part(name, [&] {
        const Session session;
        {
            InGame before(session.ini);
            before.OpenCheats();
            leave(before);
        }
        InGame game(session.ini, {1280, 800});
        const About about("the menu", [&game] { return game.LastRead(); });
        const auto nothing_left = [&] {
            CHECK(max_chips_state() == MAX_CHIPS_IDLE);
            CHECK(!max_chips_claim());
            CHECK(InEffect() == Stored{});
        };
        CHECK(!game.open());
        CHECK(ImGui::GetTime() < 1);
        nothing_left();
        if (first) {
            first(game);
            CHECK(!game.open());
        }
        game.OpenCheats();
        game.Frames(30);
        CHECK(!game.Asking());
        nothing_left();
        const Answers answers = FindAnswers(game);
        game.Ask();
        game.Click(answers.cancel);
        CHECK(!game.Asking());
        CHECK(Requests(game, 1) == 0);
        game.Ask();
        game.Press(ImGuiKey_DownArrow);
        game.Press(ImGuiKey_Enter);
        CHECK(Requests(game, 3) == 1);
        game.F1();
        game.Frames(2);
        CHECK(!game.open()); // it waits for no button
        CHECK(InEffect() == Stored{});
    });
}
void Accept(InGame& game) {
    game.Ask();
    game.Press(ImGuiKey_DownArrow);
    game.Press(ImGuiKey_Enter);
    REQUIRE(max_chips_state() == MAX_CHIPS_WAITING);
}
void LeftInTheMiddle() {
    Left("the question", [](InGame& game) { game.Ask(); });
    Left("a request the game did not get to", Accept);
    Left("half a click", [](InGame& game) {
        const Answers answers = FindAnswers(game);
        game.Ask();
        game.Point(answers.take);
        game.MouseButton(true);
    });
    Left("closing with a button down", [](InGame& game) {
        game.Point(game.Middles().front());
        game.MouseButton(true);
        game.F1();
        game.Frames(5);
        REQUIRE(game.open());
    });
}
void ContextAgain() {
    for (const char* time : {"once", "twice", "three times"}) {
        Left(time, [](InGame& game) {
            game.Seconds(20); // the next context starts its time again
            Accept(game);
        });
    }
    AtSizes(kGameSizes, [](InGame& game) {
        Accept(game);
        game.Seconds(1);
        CHECK(max_chips_state() == MAX_CHIPS_WAITING);
        game.Seconds(1.5);
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
    });
}
void KeyHeldToTheEnd() {
    const auto let_go = [](ImGuiKey key) { return [key](InGame& game) { CHECK(game.Key(key, false)); }; }; // the game's by now
    Left("Enter on Max Meta-Chips", [](InGame& game) { game.Go(CHEAT_MAX_META_CHIPS); game.Key(ImGuiKey_Enter, true); game.Frames(2); }, let_go(ImGuiKey_Enter));
    Left("Enter on the answer that accepts", [](InGame& game) {
        game.Ask();
        game.Press(ImGuiKey_DownArrow);
        game.Key(ImGuiKey_Enter, true);
        game.Frames(2);
        REQUIRE(max_chips_state() == MAX_CHIPS_WAITING);
    }, let_go(ImGuiKey_Enter));
    Left("Enter never let go", [](InGame& game) { game.Ask(); game.Key(ImGuiKey_Enter, true); game.Frames(2); });
    Left("an arrow, with the menu closing", [](InGame& game) {
        game.Key(ImGuiKey_DownArrow, true);
        game.Frames(2);
        game.F1();
        game.Frames(5);
        REQUIRE(game.open());
    }, let_go(ImGuiKey_DownArrow));
}
void ButtonHeldToTheEnd() {
    const auto let_go = [](int button) { return [button](InGame& game) { CHECK(game.Button(button, false)); }; };
    Left("A on the answer that accepts", [](InGame& game) {
        game.Ask();
        game.Press(int(kDown));
        game.Button(kA, true);
        game.Frames(2);
        REQUIRE(max_chips_state() == MAX_CHIPS_WAITING);
    }, let_go(kA));
    Left("B, with the menu closing", [](InGame& game) {
        game.Button(kB, true);
        game.Frames(5);
        REQUIRE(game.open());
    }, let_go(kB));
    Left("L3, half of what opens the menu", [](InGame& game) { game.Button(kL3, true); game.Frames(2); }, [](InGame& game) {
        CHECK(game.Button(kR3, true)); // the other half alone opens nothing
        CHECK(!game.open());
        CHECK(game.Button(kR3, false));
    });
}
void InputNotSeen() {
    Left("a click and a key", [](InGame& game) {
        const Answers answers = FindAnswers(game);
        game.Ask();
        game.Move(answers.take);
        game.Mouse(true);
        game.Mouse(false);
        game.Key(ImGuiKey_DownArrow, true);
        game.Key(ImGuiKey_Enter, true);
    });
    Left("a controller button", [](InGame& game) { game.Go(CHEAT_INFINITE_EP); game.Button(kA, true); });
    Left("a lost focus and F1", [](InGame& game) { game.Focus(false); game.F1(); });
}

void HeldTheOtherWayRound() {
    static constexpr ImVec2 kFirst[] = {{1280, 800}};
    HeldMouse(kFirst);
    std::vector<ImVec2> sizes(std::rbegin(kGameSizes), std::rend(kGameSizes));
    HeldMouse(sizes);
    HeldButton(false);
    HeldButton(true);
}

void TheTestsOwnLimit() {
    AtLimits({1920, 1080}, [](InGame& game, float limit) {
#ifdef _WIN32
        CHECK(game.SystemDoubleClickTime() == float(GetDoubleClickTime()) / 1000.0f);
#else
        CHECK(game.SystemDoubleClickTime() == 0.5f);
#endif
        const Answers answers = FindAnswers(game);
        game.Point(answers.cancel);
        const std::optional<int> behind = game.Highlighted();
        REQUIRE(behind.has_value() && Info(*behind).kind == CHEAT_SWITCH);
        for (int opened = 0; opened < 2; ++opened) {
            CHECK(ImGui::GetIO().MouseDoubleClickTime == limit);
            game.Ask();
            game.DoubleClickTime();
            const bool one = 0.35f < limit;
            CHECK(game.TwoClicks(answers.cancel, 0.35f) == (one ? 2 : 1));
            CHECK(InEffect() == (one ? Stored{} : Just(CheatId(*behind), 1))); // the second click is the list's own
            cheat_choose(CheatId(*behind), 0);
            game.F1();
            game.Frames(2);
            REQUIRE(!game.open());
            game.OpenCheats(); // which asks the system again
        }
    });
}

void NothingLostOnReopening() {
    const Session session("cheat_infinite_ep = 1\n");
    const std::string text = Read(session.ini);
    InGame game(session.ini);
    const About about("the menu", [&game] { return game.LastRead(); });
    static constexpr char kReason[] = "Not available for this version of the game.";
    game.SetDoubleClickTime(0.2f);
    cheat_choose(CHEAT_DAMAGE_MULTIPLIER, Info(CHEAT_DAMAGE_MULTIPLIER).values[2]);
    cheat_set_unavailable(CHEAT_ONE_HIT_KILL, kReason);
    const Stored before = InEffect();
    CHECK(before[CHEAT_INFINITE_EP] == 1);
    CHECK(before[CHEAT_DAMAGE_MULTIPLIER] == Info(CHEAT_DAMAGE_MULTIPLIER).values[2]);
    const std::pair<const char*, std::function<void()>> ways[] = {
        {"F1", [&] { game.F1(); game.Frames(2); }},
        {"B", [&] { game.Press(int(kB)); }},
        {"Escape", [&] { game.Press(ImGuiKey_Escape); }}};
    for (int round = 0; round < 3; ++round) {
        for (const auto& [name, close] : ways) {
            const About closed(std::string("closed with ") + name);
            game.OpenCheats();
            CHECK(ImGui::GetIO().MouseDoubleClickTime == 0.2f);
            game.Ask();
            game.Press(ImGuiKey_Escape);
            CHECK(!game.Asking());
            close();
            REQUIRE(!game.open());
            CHECK(InEffect() == before);
            for (int id = 0; id < CHEAT_COUNT; ++id) {
                const char* const reason = cheat_unavailable(CheatId(id));
                CHECK(id == CHEAT_ONE_HIT_KILL ? reason == kReason : !reason);
            }
        }
    }
    CHECK(Read(session.ini) == text);
}
// A new run is not ready for its cheats, and only its verified code makes it so: not the menu, by closing and opening.
void RunNotReady() {
    const Session session;
    InGame game(session.ini);
    const About about("the menu", [&game] { return game.LastRead(); });
    const auto refused = [&] {
        CHECK(game.Shows("Unavailable"));
        CHECK(game.Shows("The game is still starting."));
        for (int i = 0; i < CHEAT_MAX_META_CHIPS; ++i) {
            game.Press(ImGuiKey_DownArrow);
        }
        game.Press(ImGuiKey_Enter);
        CHECK(!game.Asking());
        CHECK(!max_chips_request());
        CHECK(max_chips_state() == MAX_CHIPS_IDLE);
        CHECK(InEffect() == Stored{});
    };
    game.OpenCheats();
    game.Ask();
    game.Press(ImGuiKey_DownArrow);
    cheats_start(Stored{}.data());
    game.Press(ImGuiKey_Enter); // on the answer that accepts
    CHECK(!game.Asking());
    CHECK(Requests(game, 1) == 0);
    for (int opened = 0; opened < 2; ++opened) {
        game.F1();
        game.Frames(2);
        REQUIRE(!game.open());
        game.OpenCheats();
        refused();
    }
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        cheat_set_unavailable(CheatId(id), nullptr);
    }
    Accept(game);
    CHECK(Requests(game, 3) == 1);
    CHECK(InEffect() == Stored{});
}

// Without these the checks above could pass with a menu that takes no click at all, or one too many.
void ClickHeldBack() {
    AtSizes(kDoubleClickSizes, [](InGame& game) {
        for (const Behind& behind : BehindTheAnswers(game)) {
            const CheatInfo& cheat = Info(behind.cheat);
            if (cheat.kind == CHEAT_ACTION) {
                continue;
            }
            const About over(cheat.name);
            for (const bool too_long : {false, true}) { // a limit so long that a later click is still the same one
                game.SetDoubleClickTime(too_long ? 10.0f : 0.5f);
                game.Ask();
                game.DoubleClickTime();
                game.Click(behind.at);
                game.Seconds(1);
                game.ClickAgain();
                CHECK(InEffect() == (too_long ? Stored{} : Just(cheat.id, cheat.values[1])));
                CHECK(Requests(game, 3) == int(behind.take));
                cheat_choose(cheat.id, 0);
            }
        }
    });
}
void DrawnFromOneState() {
    AtSizes(kGameSizes, [](InGame& game) {
        const CheatInfo& chips = Info(CHEAT_MAX_META_CHIPS);
        const Answers answers = FindAnswers(game);
        const auto click = [&game](ImVec2 at) { // until the frame that takes it
            game.DoubleClickTime();
            game.Point(at);
            game.Mouse(true);
            game.Frames(1);
            game.Mouse(false);
            game.Frames(1);
        };
        for (const bool take : {false, true}) {
            const About answer(take ? "accepted" : "cancelled");
            game.Ask();
            click(take ? answers.take : answers.cancel);
            CHECK(max_chips_state() == (take ? MAX_CHIPS_WAITING : MAX_CHIPS_IDLE));
            CHECK(game.ReadsQuestion());
            CHECK(!game.Reads(chips.description));
            game.Frames(1);
            CHECK(!game.ReadsQuestion());
            CHECK(game.Reads(chips.description));
            max_chips_dismiss();
        }
        game.Go(CHEAT_MAX_META_CHIPS);
        std::optional<ImVec2> row;
        for (const ImVec2& at : game.Middles()) {
            game.Point(at);
            row = game.OnRow(CHEAT_MAX_META_CHIPS) ? at : row;
        }
        REQUIRE(row.has_value());
        click(*row);
        CHECK(game.Reads(chips.description));
        CHECK(!game.ReadsQuestion());
        game.Frames(1);
        CHECK(game.ReadsQuestion());

        const std::vector<ImVec2> tabs = game.Tabs();
        REQUIRE(tabs.size() == TsrOptions::kPages.size());
        click(tabs.front());
        CHECK(game.ReadsQuestion());
        game.Frames(1);
        CHECK(!game.ReadsQuestion());
        CHECK(game.On(TsrOptions::kPages.front()));
    });
}
void AppliedTwice() {
    AtSizes(kDoubleClickSizes, [](InGame& game) {
        const Answers answers = FindAnswers(game);
        for (const bool asked_again : {false, true}) { // only a question of its own gets a second request
            game.Ask();
            game.DoubleClickTime();
            game.Click(answers.take);
            int requests = Requests(game, 0.05);
            if (asked_again) {
                game.Ask();
                game.DoubleClickTime();
            }
            game.ClickAgain();
            requests += Requests(game, 3);
            CHECK(requests == (asked_again ? 2 : 1));
            CHECK(InEffect() == Stored{});
        }
    });
}

constexpr Scenario kScenarios[] = {
    {115, "the launcher's Cheats page", ThePage},
    {116, "names and descriptions", Texts},
    {117, "icon", Icon},
    {118, "mouse", [] { ChooseWith(Input::kMouse); }},
    {119, "keyboard", [] { ChooseWith(Input::kKeyboard); }},
    {120, "controller", [] { ChooseWith(Input::kController); }},
    {121, "layout at 100%", [] { Layout(1.0f); }},
    {122, "layout at 125%", [] { Layout(1.25f); }},
    {123, "layout at 150%", [] { Layout(1.5f); }},
    {124, "layout at 225%", [] { Layout(2.25f); }},
    {125, "window of 853x440", SmallWindow},
    {126, "scrolling", Scrolling},
    {127, "focus always in view", [] { Focus(); EveryScreen(); }},
    {128, "in the game: F1", OpenedByF1},
    {129, "in the game: L3 + R3", OpenedByTheSticks},
    {130, "in the game: input kept from the game", InputHeldBack},
    {131, "in the game: no button left over", NothingLeaks},
    {132, "in the game: Japanese Menu Buttons", JapaneseMenuButtons},
    {133, "Xbox icons", [] { Icons("xbox"); }},
    {134, "PlayStation icons", [] { Icons("playstation"); }},
    {135, "in the game: Max Meta-Chips asks", [] { Asked(); Outcomes(); }},
    {136, "in the game: cancelled", Cancelled},
    {137, "in the game: held buttons", Held},
    {138, "in the game: for this session", SessionOnly},
    {139, "only the launcher stores", OnlyTheLauncherStores},
    {140, "the launcher's choice at the next start", NextStart},
    {169, "counterproof: the cancel button never confirms", CancelNeverConfirms},
    {189, "Max Meta-Chips confirmed in the frame it is shown", ConfirmedInItsFrame},
    {190, "no held button confirms", HeldNeverConfirms},
    {191, "a request dropped with its menu, its time and its run", RequestDropped},
    {201, "a click changes the row that is shown as chosen", ClickedAsShown},
    {202, "one click accepts Max Meta-Chips", [] { AnsweredByMouse(true, false); }},
    {203, "one click cancels Max Meta-Chips", [] { AnsweredByMouse(false, false); }},
    {204, "a double click accepts Max Meta-Chips", [] { AnsweredByMouse(true, true); }},
    {205, "a double click cancels Max Meta-Chips", [] { AnsweredByMouse(false, true); }},
    {206, "second click over another cheat", [] { SecondClickOver(CHEAT_SWITCH); }},
    {207, "second click over a multiplier", [] { SecondClickOver(CHEAT_MULTIPLIER); }},
    {208, "second click after a change of page", SecondClickOnAnotherPage},
    {209, "mouse button held while the question or the menu closes", HeldWhileItCloses},
    {210, "click after losing and getting back the focus", ClickAfterFocus},
    {211, "two clicks of their own", ClicksOfTheirOwn},
    {212, "double click between two rows", DoubleClickBetweenRows},
    {213, "answered with a held key", [] { HeldAnswer(false); }},
    {214, "answered with a held controller button", [] { HeldAnswer(true); }},
    {215, "cancelled with Japanese Menu Buttons", CancelledWithCircleConfirming},
    {216, "no click left for the game", NoClickForTheGame},
    {217, "Max Meta-Chips applied once", AppliedOnce},
    {218, "no other setting changed", NothingElseChanged},
    {219, "the question used again", AskedAgain},
    {220, "counterproof: a double click taken for two", DoubleClickNotKnown},
    {221, "asked again at once after cancelling", [] { AskedAfterCancel(false); }},
    {222, "asked again after the time of a double click", [] { AskedAfterCancel(true); }},
    {223, "second click just before the limit", [] { AroundTheLimit(-kMoment); }},
    {224, "second click just after the limit", [] { AroundTheLimit(kMoment); }},
    {225, "second click exactly at the limit", [] { AroundTheLimit(0); }},
    {226, "accepted ten times", [] { TenTimes([](int) { return true; }); }},
    {227, "cancelled ten times", [] { TenTimes([](int) { return false; }); }},
    {228, "accepted and cancelled in turns", [] { TenTimes([](int i) { return i % 2 == 0; }); }},
    {229, "the menu left in the middle of something", LeftInTheMiddle},
    {230, "Dear ImGui's context destroyed and created again", ContextAgain},
    {231, "a key held to the end", KeyHeldToTheEnd},
    {232, "a controller button held to the end", ButtonHeldToTheEnd},
    {233, "input no frame has seen", InputNotSeen},
    {234, "the parts of 190, each by itself and the other way round", HeldTheOtherWayRound},
    {236, "asked again with Japanese Menu Buttons", [] { TenTimes([](int i) { return i % 3 != 0; }, true); }},
    {237, "double clicks without this PC's setting", TheTestsOwnLimit},
    {238, "counterproof: a click of its own held back", ClickHeldBack},
    {239, "counterproof: a frame drawn from rows that are gone", DrawnFromOneState},
    {240, "counterproof: Max Meta-Chips applied twice", AppliedTwice},
    {241, "the launcher and the menu: cheats the version does not have", [] { Unavailable(); NotAvailableInGame(); }},
    {242, "closed and opened again: cheats, availability and double-click time kept", NothingLostOnReopening},
    {243, "counterproof: a run that is not ready takes no cheat", RunNotReady},
    {245, "in the game: VSync by mouse, keyboard and controller at 100, 150 and 225%", VSyncByEveryInput},
    {246, "in the game: VSync after every Aspect Ratio and its True row", VSyncAfterAspectRatio},
    {247, "in the game: VSync at once after the question is closed", VSyncAfterTheQuestion},
    {248, "counterproof: the click on another row than VSync", AnotherRowClicked},
    {249, "counterproof: a row that moved", RowsThatMoved},
    {235, "190 after all the others", HeldNeverConfirms},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("cheats ui", argc, argv); }
