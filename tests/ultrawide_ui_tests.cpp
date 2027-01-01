// Issue 1: Aspect Ratio and the one True Ultrawide / True Aspect Ratio row under it, on the launcher's Display page and
// in the in-game Options menu, both the real code, used with a simulated mouse, keyboard and controller. The frames are
// never shown, and the rest of the launcher page is not here.
#include "announced.h"

#include <cmath>
#include <memory>
#include <optional>
#include <set>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>

#include "aspect_rows.h"
#include "drawn_text.h"
#include "game_profile.h"
#include "headless_ui.h"
#include "options.h"
#include "settings.h"
#include "trg/launcher.h"
#include "trg/platform.h"
#include "tsr_launcher.h"
#include "tsr_options_input.h"
#include "tsr_options_menu.h"
#include "tsr_options_ui.h"
#include "tsr_settings.h"
#include "wide_view.h"

using namespace fixture;
using namespace tsr;

namespace {

enum class Input { kMouse, kKeyboard, kController };
// A fault put into the page of the test, for the checks to find.
enum class Defect { kNone, kAutomaticOffered, kTrueRowAbove, kEnabledAtOriginal, kShapeFollowsDisplay, kTurnsItselfOn, kWindowDeformed };
constexpr ImVec2 kWindowSizes[] = {{1280, 720}, {900, 560}, {853, 440}};
constexpr const char* kAspectHelp = "Sets the game's target rendering format and the Window size choices.";

std::string Named(ImVec2 size) { return std::to_string(int(size.x)) + "x" + std::to_string(int(size.y)); }

Display Screen(int width, int height) {
    Display display;
    display.bounds = {0, 0, width, height};
    display.usable = {0, 0, width, height - 48};
    display.primary = true;
    return display;
}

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

class Launcher {
public:
    Launcher(const fs::path& ini, std::optional<Display> screen, float scale = 1.0f, ImVec2 size = {1280, 720},
             Defect defect = Defect::kNone)
        : settings(ini), screen_(std::move(screen)), defect_(defect), scale_(scale), ui_(size, scale) {
        trg::LauncherConfig config;
        config.settings = &settings;
        config.theme = trg::Theme::Midnight();
        config.fonts = trg::LoadSystemFonts(trg::layout::kTextBody);
        trg::Page page;
        page.name = PageName(PageId::kDisplay);
        page.blurb = "";
        page.draw = [this](trg::Ui& ui) { DrawPage(ui); };
        config.pages.push_back(std::move(page));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(3);
    }

    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            ui_.Frame([this] { launcher_->Frame(); });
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

    ImGuiID Aspect() const { return ImHashStr("##combo", 0, ImHashStr(kDisplayAspectKey, 0, Table())); }
    ImGuiID Size() const { return ImHashStr("##window_size", 0, Table()); }
    ImGuiID Toggle(const char* key, bool on) const {
        const int index = on;
        return ImHashStr(on ? "On" : "Off", 0, ImHashData(&index, sizeof(index), ImHashStr(key, 0, Table())));
    }
    // In the order of the page.
    std::vector<ImGuiID> Controls() const {
        const bool taller = TsrOptions::TallerAspect(settings.Get(kDisplayAspectKey, kOriginalAspect));
        return {Size(), Aspect(), Toggle(taller ? kTrueAspectRatioKey : kTrueUltrawideKey, true)};
    }
    // How far down the page the control is.
    float Height(ImGuiID id) {
        const std::optional<ImVec2> at = Locate(id);
        REQUIRE(at.has_value());
        return at->y + page_->Scroll.y;
    }

    // Where the mouse meets the control, after scrolling there.
    std::optional<ImVec2> Locate(ImGuiID id) {
        ImGui::SetScrollY(page_, 0);
        Frames(3);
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
            ImGui::SetScrollY(page_, before + page_->InnerRect.GetHeight() * 0.5f);
            Frames(3);
            if (page_->Scroll.y == before) {
                return std::nullopt;
            }
        }
    }
    bool Disabled(ImGuiID id) { return Locate(id).has_value() && ui_.context().HoveredIdIsDisabled; }
    bool Enabled(ImGuiID id) { return Locate(id).has_value() && !ui_.context().HoveredIdIsDisabled; }

    void Press(ImGuiID id, Input input) {
        if (input == Input::kMouse) {
            const std::optional<ImVec2> at = Locate(id);
            REQUIRE(at.has_value());
            Click(*at);
            return;
        }
        focus_ = true;
        Frames(3);
        REQUIRE(Reach(id, input));
        Key(Confirm(input));
    }
    void Pick(ImGuiID list, const std::string& label, Input input) {
        Press(list, input);
        ImGuiWindow* const window = ui_.Popup();
        REQUIRE(window != nullptr);
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        CHECK(window->Pos.x >= 0 && window->Pos.y >= 0 && window->Pos.x + window->Size.x <= screen.x && window->Pos.y + window->Size.y <= screen.y);
        const ImGuiID id = window->GetID(label.c_str());
        if (input != Input::kMouse) {
            ImGui::SetNavCursorVisible(true);
            REQUIRE(Reach(id, input));
            Key(Confirm(input));
        } else {
            for (float y = window->Pos.y + 1; ui_.Popup() && y < window->Pos.y + window->Size.y; y += 6 * scale_) {
                MoveMouse({window->Pos.x + 30 * scale_, y});
                if (ui_.context().HoveredId == id) {
                    Click({window->Pos.x + 30 * scale_, y});
                }
            }
        }
        if (ui_.Popup()) {
            throw Unprepared("not offered: " + label);
        }
    }
    // What a list offers. It is closed again by its present choice.
    std::string Offered(ImGuiID list, const std::string& present) {
        Press(list, Input::kMouse);
        REQUIRE(ui_.Popup() != nullptr);
        DrawReadable([this] { Frames(1); });
        const std::string letters = LettersInView(*ui_.Popup());
        const ImGuiWindow* const window = ui_.Popup();
        const ImGuiID id = ui_.Popup()->GetID(present.c_str());
        for (float y = window->Pos.y + 1; ui_.Popup() && y < window->Pos.y + window->Size.y; y += 6 * scale_) {
            MoveMouse({window->Pos.x + 30 * scale_, y});
            if (ui_.context().HoveredId == id) {
                Click({window->Pos.x + 30 * scale_, y});
            }
        }
        REQUIRE(ui_.Popup() == nullptr);
        return letters;
    }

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
    bool Shows(std::string_view part) { return Tells(Readable(), part); }
    bool TextsFit() const {
        bool fit = page_->DC.CursorMaxPos.x <= page_->WorkRect.Max.x + 1;
        ImPool<ImGuiTable>& tables = ui_.context().Tables;
        for (int i = 0; i < tables.GetMapSize(); ++i) {
            const ImGuiTable* table = tables.TryGetMapData(i);
            if (table && table->LastFrameActive == ui_.context().FrameCount && table->OuterWindow == page_) {
                for (const int column : {0, 1}) {
                    fit = fit && table->Columns[column].ContentMaxXUnfrozen <= table->Columns[column].WorkMaxX + 1;
                }
            }
        }
        return fit;
    }
    WindowSize Window() const { return SavedWindowSize(settings); }

    LauncherSettings settings;

private:
    std::string State() const {
        std::string text = "the Display page";
        for (const char* key : {kDisplayAspectKey, kTrueUltrawideKey, kTrueAspectRatioKey, kWindowWidthKey}) {
            text += std::string(", ") + key + " " + settings.Get(key);
        }
        return text + "\n";
    }
    static ImGuiKey Confirm(Input input) { return input == Input::kController ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter; }
    ImGuiID Table() const { return ImHashStr("##rows0", 0, page_->ID); }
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
    // Down, and to a side when that is where it is, until the control has the focus.
    bool Reach(ImGuiID id, Input input) {
        const bool pad = input == Input::kController;
        const ImGuiID& focused = ui_.context().NavId;
        std::set<ImGuiID> met;
        while (focused != id && met.insert(focused).second) {
            for (const ImGuiKey aside : {pad ? ImGuiKey_GamepadDpadRight : ImGuiKey_RightArrow, pad ? ImGuiKey_GamepadDpadLeft : ImGuiKey_LeftArrow}) {
                Key(aside);
                if (focused == id) {
                    return true;
                }
            }
            Key(pad ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow);
        }
        return focused == id;
    }
    // The rows and what is before them on the launcher's page.
    void DrawPage(trg::Ui& ui) {
        page_ = ImGui::GetCurrentWindow();
        if (focus_) {
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
            focus_ = false;
        }
        const Display* const display = screen_ ? &*screen_ : nullptr;
        ui.Choice("Display mode", "", kDisplayModeKey, "windowed", {{"windowed", "Windowed"}, {"borderless", "Borderless Fullscreen"}}, 2);
        WindowSizeRow(ui, display);
        ui.Row("Monitor", ""); // the launcher's own list is not here
        ImGui::TextUnformatted("Display 1");
        Inject(ui);
        if (defect_ == Defect::kTrueRowAbove) {
            TrueViewRow(ui);
        }
        if (defect_ == Defect::kAutomaticOffered) {
            std::vector<trg::Option> options{{"auto", "Automatic (Match Display)"}};
            for (const TsrAspect& aspect : tsr_aspects) {
                options.push_back({aspect.key, aspect.name});
            }
            ui.Combo("Aspect Ratio", "", kDisplayAspectKey, kOriginalAspect, options);
        } else {
            AspectRatioRow(ui, display);
        }
        if (defect_ == Defect::kEnabledAtOriginal) {
            ui.Toggle("True Ultrawide", "", kTrueUltrawideKey, false, "Off", "On");
        } else if (defect_ != Defect::kTrueRowAbove) {
            TrueViewRow(ui);
        }
        ui.EndRows();
    }
    // The faults that change a setting nobody touched.
    void Inject(trg::Ui& ui) {
        if (defect_ == Defect::kShapeFollowsDisplay) {
            ui.settings().Set(kDisplayAspectKey, "21:9");
        } else if (defect_ == Defect::kTurnsItselfOn) {
            ui.settings().SetBool(kTrueUltrawideKey, true);
        } else if (defect_ == Defect::kWindowDeformed && screen_) {
            ui.settings().SetInt(kWindowWidthKey, 1080 * screen_->bounds.w / screen_->bounds.h);
        }
    }

    std::optional<Display> screen_;
    Defect defect_;
    float scale_;
    HeadlessUi ui_;
    std::unique_ptr<trg::Launcher> launcher_;
    ImGuiWindow* page_ = nullptr;
    bool focus_ = false;
    const About about_{"the launcher", [this] { return State(); }};
};

struct Session {
    TempFolder temp;
    fs::path ini = temp.path() / "tsr.ini";
    explicit Session(std::string_view aspect = "16:9", bool ultrawide = false, bool tall = false) {
        Write(ini, "# mine\nwindow_width = 1920\nwindow_height = 1080\ndisplay_aspect = " + std::string(aspect) + "\ntrue_ultrawide = " +
                       (ultrawide ? "1" : "0") + "\ntrue_aspect_ratio = " + (tall ? "1" : "0") + "\n");
    }
    std::string Get(const char* key) const { return LauncherSettings(ini).Get(key); }
    TsrViewChoice Choice() const {
        TsrViewChoice choice{};
        tsr_view_choice(Utf8(ini).c_str(), &choice);
        return choice;
    }
};
bool operator==(const TsrViewChoice& a, const TsrViewChoice& b) {
    return a.aspect == b.aspect && a.true_ultrawide == b.true_ultrawide && a.true_aspect_ratio == b.true_aspect_ratio;
}

// launcher.cpp: the rows of PageDisplay in their order.
bool DisplayRowsInOrder(const std::string& launcher) {
    const size_t display = launcher.find("void PageDisplay("), graphics = launcher.find("void PageGraphics(");
    size_t at = display;
    for (const char* row : {"\"Display mode\"", "WindowSizeRow(ui, SelectedDisplay());", "ui.Row(\"Monitor\"", "AspectRatioRow(ui, SelectedDisplay());",
                            "TrueViewRow(ui);", "\"Renderer\"", "\"Graphics card\"", "\"VSync\""}) {
        at = launcher.find(row, at);
        if (at == std::string::npos || at >= graphics) {
            return false;
        }
    }
    return true;
}
bool GraphicsPageWithout(const std::string& launcher) {
    const size_t graphics = launcher.find("void PageGraphics("), gameplay = launcher.find("void PageGameplay(");
    if (graphics >= gameplay || gameplay == std::string::npos) {
        return false;
    }
    const std::string page = launcher.substr(graphics, gameplay - graphics);
    for (const char* moved : {"TrueView", "True Ultrawide", "True Aspect", "kTrueUltrawideKey", "kTrueAspectRatioKey", "AspectRatioRow"}) {
        if (page.find(moved) != std::string::npos) {
            return false;
        }
    }
    return true;
}
bool MonitorLeavesTheShape(const std::string& launcher) { return launcher.find("MatchWindowSize") == std::string::npos; }
std::string LauncherSource() { return Read(PathFromUtf8(TSR_SOURCE_DIR) / "launcher" / "launcher.cpp"); } // the page itself needs the launcher's window

// What an untouched 16:9 page has to show on a 3440 x 1440 display, one flag for each fault it could have.
struct Found {
    bool no_automatic, ordered, locked, shape_kept, off, window_kept;
};
Found Examine(Defect defect) {
    const Session session;
    Launcher page(session.ini, Screen(3440, 1440), 1.0f, {1280, 720}, defect);
    Found found{};
    found.shape_kept = page.settings.Get(kDisplayAspectKey, kOriginalAspect) == kOriginalAspect;
    found.off = !page.settings.GetBool(kTrueUltrawideKey, false) && !page.settings.GetBool(kTrueAspectRatioKey, false);
    found.window_kept = page.Window() == (WindowSize{1920, 1080});
    // The rest is told apart only while the chosen shape is the file's.
    if (found.shape_kept) {
        const ImGuiID view = page.Toggle(kTrueUltrawideKey, true);
        found.ordered = page.Height(page.Size()) < page.Height(page.Aspect()) && page.Height(page.Aspect()) < page.Height(view);
        found.locked = page.Disabled(view);
        found.no_automatic = !Tells(page.Offered(page.Aspect(), "16:9 Original"), "Automatic");
    }
    return found;
}
void Counterproofs() {
    const Found right = Examine(Defect::kNone);
    CHECK(right.no_automatic && right.ordered && right.locked && right.shape_kept && right.off && right.window_kept);
    CHECK(!Examine(Defect::kAutomaticOffered).no_automatic);
    CHECK(!Examine(Defect::kTrueRowAbove).ordered);
    CHECK(!Examine(Defect::kEnabledAtOriginal).locked);
    CHECK(!Examine(Defect::kShapeFollowsDisplay).shape_kept);
    CHECK(!Examine(Defect::kTurnsItselfOn).off);
    CHECK(!Examine(Defect::kWindowDeformed).window_kept);

    const std::string launcher = LauncherSource();
    CHECK(DisplayRowsInOrder(launcher) && GraphicsPageWithout(launcher) && MonitorLeavesTheShape(launcher));
    const auto changed = [&](std::string_view find, std::string_view replace) {
        std::string copy = launcher;
        const size_t at = copy.find(find);
        REQUIRE(at != std::string::npos);
        copy.replace(at, find.size(), replace);
        return copy;
    };
    CHECK(!DisplayRowsInOrder(changed("TrueViewRow(ui);", "")));
    std::string above = changed("AspectRatioRow(ui, SelectedDisplay());", "");
    above.insert(above.find("ui.Row(\"Monitor\""), "AspectRatioRow(ui, SelectedDisplay());\n        ");
    CHECK(!DisplayRowsInOrder(above));
    CHECK(!GraphicsPageWithout(changed("ui.Toggle(\"Anti-aliasing\"", "TrueViewRow(ui);\n        ui.Toggle(\"Anti-aliasing\"")));
    CHECK(!MonitorLeavesTheShape(changed("settings_.SetInt(kMonitorKey, i);", "settings_.SetInt(kMonitorKey, i);\n MatchWindowSize(settings_, nullptr);")));
}
void DisplayPage() {
    const Session session;
    Launcher page(session.ini, Screen(3440, 1440));
    CHECK(page.Shows("Aspect Ratio") && page.Shows("16:9 Original") && page.Shows("Window size") && page.Shows(WindowSizeLabel({1920, 1080})));
    CHECK(page.Shows(kAspectHelp) && page.Shows("Pictures and videos stay 16:9. 21:9, 32:9."));
    CHECK(page.Shows("True Ultrawide") && !page.Shows("True Aspect Ratio"));
    CHECK(!page.Shows("Automatic") && !page.Shows("Graphics page") && !page.Shows("The scenes stay 16:9"));
    const float size = page.Height(page.Size()), aspect = page.Height(page.Aspect()), view = page.Height(page.Toggle(kTrueUltrawideKey, true));
    CHECK(size < aspect && aspect < view);
    page.Pick(page.Aspect(), "5:4", Input::kMouse); // the same row, at once
    CHECK(page.Shows("True Aspect Ratio") && !page.Shows("True Ultrawide"));
    CHECK(!page.Locate(page.Toggle(kTrueUltrawideKey, true)));
    CHECK(page.Height(page.Toggle(kTrueAspectRatioKey, true)) > page.Height(page.Aspect()));

    const std::string launcher = LauncherSource();
    CHECK(DisplayRowsInOrder(launcher) && GraphicsPageWithout(launcher));
    CHECK(MonitorLeavesTheShape(launcher)); // another monitor chooses no shape or size
}
void TrueControl() {
    const struct {
        const char* aspect;
        bool offered;
    } cases[] = {{"16:9", false}, {"21:9", true}, {"32:9", true}, {"16:10", true}, {"4:3", true}, {"5:4", true}};
    for (const auto& [aspect, offered] : cases) {
        const About about(aspect);
        const Session session(aspect);
        Launcher page(session.ini, Screen(3440, 1440));
        const bool taller = TsrOptions::TallerAspect(aspect);
        const char* const key = taller ? kTrueAspectRatioKey : kTrueUltrawideKey;
        const char* const other = taller ? kTrueUltrawideKey : kTrueAspectRatioKey;
        CHECK(page.Shows(taller ? "True Aspect Ratio" : "True Ultrawide") && !page.Shows(taller ? "True Ultrawide" : "True Aspect Ratio"));
        CHECK(!page.Locate(page.Toggle(other, true)));
        CHECK(page.Enabled(page.Toggle(key, true)) == offered && page.Disabled(page.Toggle(key, true)) == !offered);
        page.Press(page.Toggle(key, true), Input::kMouse);
        CHECK(page.settings.GetBool(key, false) == offered && !page.settings.GetBool(other, false));
    }
    // Each preference outlives the shapes that cannot use it, and applies to none of them.
    const Session both("21:9", true, true);
    {
        Launcher page(both.ini, Screen(3440, 1440));
        for (const char* label : {"16:9 Original", "5:4", "32:9 Super Ultrawide", "16:9 Original"}) {
            page.Pick(page.Aspect(), label, Input::kMouse);
            CHECK(page.settings.GetBool(kTrueUltrawideKey, false) && page.settings.GetBool(kTrueAspectRatioKey, false));
        }
        CHECK(page.Disabled(page.Toggle(kTrueUltrawideKey, true)));
        page.Save();
    }
    const TsrViewChoice saved = both.Choice();
    CHECK(tsr_view_select(&saved, &tsr_resolutions[tsr_resolution_index("native")], {3440, 1440}, {}).kind == TSR_ASPECT_NONE);

    // Every supported build has the code both need, so the shape alone decides.
    REQUIRE(SupportedBuilds().size() == 9);
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(std::string(build.title_id) + " " + build.version);
        CHECK(wide_view_known(CodeBuildKey(build).c_str()) && !RestrictedToNativeResolution(&build));
    }
}
const std::pair<const char*, const char*> kAspects[] = {{"16:9", "16:9 Original"}, {"16:10", "16:10"}, {"21:9", "21:9 Ultrawide"},
                                                        {"32:9", "32:9 Super Ultrawide"}, {"4:3", "4:3"}, {"5:4", "5:4"}};
void AspectOptions() {
    const TempFolder temp;
    Launcher page(temp.path() / "tsr.ini", Screen(1920, 1080));
    const std::string offered = page.Offered(page.Aspect(), "16:9 Original"); // without a file: the original
    CHECK(page.settings.Get(kDisplayAspectKey, kOriginalAspect) == kOriginalAspect);
    CHECK(!page.settings.GetBool(kTrueUltrawideKey, false) && !page.settings.GetBool(kTrueAspectRatioKey, false));
    CHECK(!Tells(offered, "Automatic") && !Tells(offered, "Match Display"));
    CHECK(TsrOptions::SettingOf(TsrOptions::Id::AspectRatio).choices.size() == std::size(kAspects));
    CHECK(TSR_ASPECT_COUNT == std::size(kAspects) && TsrOptions::ChoiceIndex(TsrOptions::SettingOf(TsrOptions::Id::AspectRatio), "auto") < 0);
    CHECK(tsr_aspect_index("auto") == TSR_ASPECT_ORIGINAL);
    for (const auto& [key, label] : kAspects) {
        const About about(label);
        CHECK(Tells(offered, label));
        const int choice = TsrOptions::ChoiceIndex(TsrOptions::SettingOf(TsrOptions::Id::AspectRatio), key); // the same in the game
        REQUIRE(choice >= 0);
        CHECK(TsrOptions::SettingOf(TsrOptions::Id::AspectRatio).choices[size_t(choice)].label == label);
        const TsrAspect& aspect = tsr_aspects[tsr_aspect_index(key)];
        const TsrAspectKind kind = tsr_aspect_kind(aspect.width, aspect.height);
        CHECK(TsrOptions::WiderAspect(key) == (kind == TSR_ASPECT_WIDER) && TsrOptions::TallerAspect(key) == (kind == TSR_ASPECT_TALLER));
    }
}
void Resolutions() {
    using Sizes = std::vector<WindowSize>;
    const struct {
        Display screen;
        const char *aspect, *label;
        WindowSize chosen; // what the 1920 x 1080 window becomes
        Sizes offered, hidden;
    } cases[] = {
        {Screen(3440, 1440), "16:9", "16:9 Original", {1920, 1080}, {{1280, 720}, {1600, 900}, {1920, 1080}}, {{2560, 1440}, {3840, 2160}, {2560, 1080}}},
        {Screen(3440, 1440), "21:9", "21:9 Ultrawide", {2560, 1080}, {{2560, 1080}}, {{3440, 1440}, {3840, 1600}, {1920, 1080}}},
        {Screen(3840, 2160), "21:9", "21:9 Ultrawide", {2560, 1080}, {{2560, 1080}, {3440, 1440}, {3840, 1600}}, {{5120, 2160}, {1920, 1080}}},
        {Screen(5120, 1440), "32:9", "32:9 Super Ultrawide", {3840, 1080}, {{3840, 1080}}, {{5120, 1440}, {7680, 2160}}},
        {Screen(1920, 1200), "16:10", "16:10", {1280, 800}, {{1280, 800}}, {{1920, 1200}, {2560, 1600}}},
        {Screen(3440, 1440), "16:10", "16:10", {1920, 1200}, {{1280, 800}, {1920, 1200}}, {{2560, 1600}, {3840, 2400}}},
        {Screen(3440, 1440), "4:3", "4:3", {1280, 960}, {{1024, 768}, {1280, 960}, {1600, 1200}}, {{1920, 1080}}},
        {Screen(3440, 1440), "5:4", "5:4", {1280, 1024}, {{1280, 1024}}, {{1280, 720}}},
    };
    for (const auto& [screen, aspect, label, chosen, offered, hidden] : cases) {
        const About about(std::string(label) + " on " + WindowSizeLabel({screen.bounds.w, screen.bounds.h}));
        const Session session(std::string_view(aspect) == "16:9" ? "5:4" : "16:9");
        Launcher page(session.ini, screen);
        page.Pick(page.Aspect(), label, Input::kMouse);
        CHECK(page.Window() == chosen);
        const std::string list = page.Offered(page.Size(), WindowSizeLabel(page.Window()));
        for (const WindowSize size : offered) {
            CHECK(Tells(list, WindowSizeLabel(size)));
        }
        for (const WindowSize size : hidden) {
            CHECK(!Tells(list, WindowSizeLabel(size)));
        }
    }
    const Session session; // a display that is not there: nothing to go by
    Launcher page(session.ini, std::nullopt);
    page.Pick(page.Aspect(), "21:9 Ultrawide", Input::kMouse);
    CHECK(page.Window() == (WindowSize{2560, 1080}));
    CHECK(Tells(page.Offered(page.Size(), WindowSizeLabel({2560, 1080})), WindowSizeLabel({5120, 2160})));
}

// ---------------------------------------------------------------------- the game ---

constexpr uint32_t kPad = 7;
using TsrOptions::Id;

// The Options menu over the running game: its settings file and its window's events. Each one is another start of the game.
class InGame {
public:
    explicit InGame(const Session& session, ImVec2 size = {1920, 1080}) : session_(session), ui_(size) {
        const std::string font = Utf8(PathFromUtf8(TSR_SOURCE_DIR) / "gpu" / "third_party" / "fonts" / "DejaVuSans.ttf");
        REQUIRE(ImGui::GetIO().Fonts->AddFontFromFileTTF(font.c_str()) != nullptr);
        TsrSettings::Get().circle_confirms = false;
        TsrSettings::Get().display_aspect = "16:9";
        TsrSettings::Get().true_ultrawide = TsrSettings::Get().true_aspect_ratio = false;
        TsrSettings::Load(Utf8(session.ini));
        TsrOptionsUi::SettingsLoaded();
        if (Open()) { // the last one was left with it
            F1();
        }
        SDL_Event unplugged{};
        unplugged.type = SDL_EVENT_GAMEPAD_REMOVED;
        unplugged.gdevice.which = kPad;
        TsrOptionsInput::HandleEvent(unplugged, false);
        Frames(2);
        REQUIRE(!Open());
    }

    bool Open() const { return TsrOptionsInput::Open(); }
    void F1() {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.scancode = SDL_SCANCODE_F1;
        event.key.key = SDLK_F1;
        event.key.down = true;
        TsrOptionsInput::HandleEvent(event, false);
        Frames(2);
    }
    void Sticks() {
        for (const bool down : {true, false}) {
            Button(SDL_GAMEPAD_BUTTON_LEFT_STICK, down);
            Button(SDL_GAMEPAD_BUTTON_RIGHT_STICK, down);
        }
        Frames(30);
    }
    void Press(SDL_Keycode key) {
        for (const bool down : {true, false}) {
            SDL_Event event{};
            event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            event.key.key = key;
            event.key.down = down;
            TsrOptionsInput::HandleEvent(event, false);
            Frames(2);
        }
    }
    void Button(SDL_GamepadButton button, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
        event.gbutton.which = kPad;
        event.gbutton.button = Uint8(button);
        event.gbutton.down = down;
        TsrOptionsInput::HandleEvent(event, false);
        Frames(2);
    }
    void Press(SDL_GamepadButton button) {
        Button(button, true);
        Button(button, false);
    }
    bool Shows(std::string_view part) {
        DrawReadable([this] { Frames(1); });
        const ImGuiWindow* const window = Menu();
        return window && Tells(LettersInView(*window), part);
    }
    void ToPage(TsrOptions::Page page, Input input = Input::kKeyboard) {
        for (size_t i = 0; !Shows(TsrOptions::PageNote(page)); ++i) {
            REQUIRE(i < TsrOptions::kPages.size());
            input == Input::kController ? Press(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) : Press(SDLK_E);
        }
    }
    bool OnRow(Id id) { return Shows(TsrOptions::SettingOf(id).help); }
    // Whether the Display page has the row, walking down it.
    bool HasRow(Id id) {
        ToPage(TsrOptions::Page::Display);
        bool found = false;
        for (size_t i = 0; i < std::size(TsrOptions::kSettings) && !found; ++i) {
            found = OnRow(id);
            if (!found) {
                Press(SDLK_DOWN);
            }
        }
        return found;
    }
    // The next choice of a setting, chosen as a player does.
    void Next(Id id, Input input) {
        ToPage(TsrOptions::SettingOf(id).page, input);
        if (input == Input::kMouse) {
            if (OnRow(id)) { // only the mouse may choose it
                Press(SDLK_DOWN);
            }
            const ImRect box = Menu()->InnerRect;
            for (float y = box.Min.y; y < box.Max.y; y += 6) {
                Move({box.GetCenter().x, y});
                if (OnRow(id) && ui_.context().HoveredId) {
                    Click();
                    return;
                }
            }
            throw Unprepared("the mouse does not find the row");
        }
        for (size_t i = 0; !OnRow(id); ++i) {
            REQUIRE(i < std::size(TsrOptions::kSettings));
            input == Input::kController ? Press(SDL_GAMEPAD_BUTTON_DPAD_DOWN) : Press(SDLK_DOWN);
        }
        input == Input::kController ? Press(SDL_GAMEPAD_BUTTON_SOUTH) : Press(SDLK_RETURN);
    }
    void Put(Id id, std::string_view value, Input input = Input::kKeyboard) {
        const TsrOptions::Setting& setting = TsrOptions::SettingOf(id);
        for (size_t i = 0; session_.Get(setting.key) != value; ++i) {
            REQUIRE(i < setting.choices.size());
            Next(id, input);
        }
    }
    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            ui_.Frame([this] {
                if (Open()) {
                    TsrOptionsInput::Frame();
                }
            });
        }
    }

private:
    std::string State() const {
        const TsrSettings::Values& running = TsrSettings::Get();
        const auto flag = [](bool on) { return on ? "1" : "0"; };
        const auto saved = [&](const char* key) {
            const std::string value = session_.Get(key);
            return value.empty() ? std::string("none") : value;
        };
        return "the game runs with " + running.display_aspect + ", True Ultrawide " + flag(running.true_ultrawide) + ", True Aspect Ratio " +
               flag(running.true_aspect_ratio) + "\nsaved: " + saved(kDisplayAspectKey) + ", " + saved(kTrueUltrawideKey) + ", " + saved(kTrueAspectRatioKey) +
               "\nthe menu is " + (Open() ? "open" : "closed") + "\n";
    }
    const ImGuiWindow* Menu() const { return ui_.Window("tsr_options_menu"); }
    void Move(ImVec2 at) {
        mouse_ = at;
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.x = at.x;
        event.motion.y = at.y;
        TsrOptionsInput::HandleEvent(event, false);
        Frames(2);
    }
    void Click() {
        for (const bool down : {true, false}) {
            SDL_Event event{};
            event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            event.button.button = SDL_BUTTON_LEFT;
            event.button.down = down;
            event.button.x = mouse_.x;
            event.button.y = mouse_.y;
            TsrOptionsInput::HandleEvent(event, false);
            Frames(2);
        }
        Frames(60); // no double click with the next one
    }

    const Session& session_;
    HeadlessUi ui_;
    ImVec2 mouse_;
    const About about_{"the running game", [this] { return State(); }};
};
bool Waits(InGame& game) { return game.Shows(TsrOptions::kRestartNote); }
bool Runs(std::string_view aspect, bool ultrawide, bool tall) {
    const TsrSettings::Values& running = TsrSettings::Get();
    return running.display_aspect == aspect && running.true_ultrawide == ultrawide && running.true_aspect_ratio == tall;
}

// In a game that started with the original picture nothing waits once it is chosen again.
void PutBack(InGame& game) {
    REQUIRE(Runs("16:9", false, false));
    game.Put(Id::AspectRatio, "16:9");
    CHECK(!Waits(game));
}

void ChooseWith(Input input) {
    const Session session;
    {
        Launcher page(session.ini, Screen(3840, 2160));
        for (const auto& [key, label] : kAspects) {
            const About about(label);
            page.Pick(page.Aspect(), label, input);
            CHECK(page.settings.Get(kDisplayAspectKey) == key);
        }
        page.Pick(page.Aspect(), "21:9 Ultrawide", input);
        page.Pick(page.Size(), WindowSizeLabel({3440, 1440}), input);
        CHECK(page.Window() == (WindowSize{3440, 1440}));
        page.Press(page.Toggle(kTrueUltrawideKey, true), input);
        CHECK(page.settings.GetBool(kTrueUltrawideKey, false));
        page.Press(page.Toggle(kTrueUltrawideKey, false), input);
        CHECK(!page.settings.GetBool(kTrueUltrawideKey, true));
        page.Press(page.Toggle(kTrueUltrawideKey, true), input);
        CHECK(session.Get(kDisplayAspectKey) == "16:9"); // nothing is stored before the player saves
        page.Save();
        CHECK(session.Get(kDisplayAspectKey) == "21:9" && session.Get(kWindowWidthKey) == "3440");
        CHECK(session.Choice() == (TsrViewChoice{tsr_aspect_index("21:9"), 1, 0}));
    }
    {
        Launcher page(session.ini, Screen(3840, 2160)); // opened again
        CHECK(page.Shows("21:9 Ultrawide") && page.Enabled(page.Toggle(kTrueUltrawideKey, true)));
        CHECK(page.Window() == (WindowSize{3440, 1440}));
    }
    const Session other;
    InGame game(other);
    game.F1();
    const auto choices = TsrOptions::SettingOf(Id::AspectRatio).choices;
    for (size_t i = 1; i <= choices.size(); ++i) {
        const TsrOptions::Choice& next = choices[i % choices.size()];
        const About about(std::string(next.label));
        game.Next(Id::AspectRatio, input);
        CHECK(other.Get(kDisplayAspectKey) == next.value && game.Shows(next.label));
    }
    game.Next(Id::TrueUltrawide, input); // 16:9 is chosen: the row does nothing
    CHECK(other.Get(kTrueUltrawideKey) == "0" && !Waits(game));
    game.Put(Id::AspectRatio, "21:9", input);
    game.Next(Id::TrueUltrawide, input);
    CHECK(other.Get(kTrueUltrawideKey) == "1" && Waits(game));
    CHECK(!TsrSettings::Get().true_ultrawide); // the running game keeps its picture
    game.Put(Id::AspectRatio, "4:3", input);
    game.Next(Id::TrueAspectRatio, input);
    CHECK(other.Get(kTrueAspectRatioKey) == "1" && other.Get(kTrueUltrawideKey) == "1");
    PutBack(game);
}
void Layout(float scale, std::span<const ImVec2> sizes = kWindowSizes) {
    for (const ImVec2& size : sizes) {
        for (const char* aspect : {"21:9", "5:4", "16:9"}) {
            const About about(Named(size) + " " + aspect);
            const Session session(aspect);
            Launcher page(session.ini, Screen(3440, 1440), scale, size);
            const std::string readable = page.Readable();
            CHECK(page.TextsFit() && Tells(readable, "Aspect Ratio") && Tells(readable, "Window size"));
            CHECK(Tells(readable, kAspectHelp) && Tells(readable, "other window shapes get black bars."));
            float above = 0;
            for (const ImGuiID control : page.Controls()) {
                const float height = page.Height(control);
                CHECK(height > above);
                above = height;
            }
            page.Pick(page.Aspect(), "32:9 Super Ultrawide", Input::kMouse);
            page.Pick(page.Aspect(), "16:10", Input::kController);
            CHECK(page.settings.Get(kDisplayAspectKey) == "16:10" && page.TextsFit());
            CHECK(page.Enabled(page.Toggle(kTrueAspectRatioKey, true)));
        }
    }
}
void SmallWindow() {
    const ImVec2 small[] = {{853, 440}};
    for (const float scale : {1.0f, 1.25f, 1.5f}) {
        const About about(std::to_string(int(scale * 100)) + "%");
        Layout(scale, small);
    }
    for (const ImVec2 size : {ImVec2{853, 480}, ImVec2{1280, 800}, ImVec2{3440, 1440}, ImVec2{5120, 1440}, ImVec2{1280, 1024}}) {
        const About about("in the game, " + Named(size));
        const Session session;
        InGame game(session, size);
        game.F1();
        // 16:10 brings True Aspect Ratio, 21:9 True Ultrawide.
        for (const Id id : {Id::AspectRatio, Id::TrueAspectRatio, Id::AspectRatio, Id::TrueUltrawide}) {
            game.Next(id, Input::kKeyboard);
            CHECK(game.Shows(TsrOptions::SettingOf(id).label) && game.OnRow(id));
        }
        PutBack(game);
    }
}
void ByF1() {
    const Session session;
    InGame game(session);
    game.F1();
    REQUIRE(game.Open());
    CHECK(game.Shows("Aspect Ratio") && game.Shows("16:9 Original") && game.Shows("or True Aspect Ratio apply after a restart."));
    CHECK(game.HasRow(Id::TrueUltrawide) && !game.HasRow(Id::TrueAspectRatio));
    game.ToPage(TsrOptions::Page::Graphics);
    CHECK(game.Shows("Render resolution") && !game.Shows("True Ultrawide") && !game.Shows("True Aspect Ratio"));
    game.F1();
    CHECK(!game.Open());
    TsrSettings::Get().features = 0; // the shape alone decides, not the build
    game.F1();
    game.ToPage(TsrOptions::Page::Display);
    CHECK(game.Shows("16:9 Original") && game.HasRow(Id::TrueUltrawide));
    TsrSettings::Get().features = TsrSettings::AllFeatures;
    game.F1();
    CHECK(!game.Open());
}
void ByTheSticks() {
    const Session session;
    InGame game(session);
    game.Button(SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
    CHECK(!game.Open());
    game.Button(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
    REQUIRE(game.Open());
    game.Button(SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
    game.Button(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
    game.Put(Id::AspectRatio, "21:9", Input::kController);
    game.Put(Id::TrueUltrawide, "1", Input::kController);
    CHECK(session.Choice() == (TsrViewChoice{tsr_aspect_index("21:9"), 1, 0}));
    game.Press(SDL_GAMEPAD_BUTTON_DPAD_LEFT); // back by a step
    CHECK(session.Get(kTrueUltrawideKey) == "0");
    game.Put(Id::AspectRatio, "4:3", Input::kController);
    game.Put(Id::TrueAspectRatio, "1", Input::kController);
    CHECK(session.Choice() == (TsrViewChoice{tsr_aspect_index("4:3"), 0, 1}));
    PutBack(game);
    game.Button(SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
    game.Button(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
    game.Frames(30);
    game.Button(SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
    game.Button(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
    game.Frames(30);
    CHECK(!game.Open());
}
void Kept() {
    const Session session;
    {
        std::ofstream(session.ini, std::ios::app) << "aspect_ratio = 32:9\n"; // of an older version
    }
    {
        Launcher page(session.ini, Screen(3440, 1440));
        CHECK(page.Shows("16:9 Original"));
        page.Pick(page.Aspect(), "21:9 Ultrawide", Input::kKeyboard);
        page.Press(page.Toggle(kTrueUltrawideKey, true), Input::kKeyboard);
        page.Save();
    }
    CHECK(session.Choice() == (TsrViewChoice{tsr_aspect_index("21:9"), 1, 0}));
    const TsrViewChoice choice = session.Choice();
    const TsrView view = tsr_view_select(&choice, &tsr_resolutions[tsr_resolution_index("native")], {3440, 1440}, {});
    CHECK(view.kind == TSR_ASPECT_WIDER && view.target.width == 2580 && view.target.height == 1080);
    {
        InGame game(session); // started again
        CHECK(TsrSettings::Get().display_aspect == "21:9" && TsrSettings::Get().true_ultrawide);
        game.F1();
        CHECK(game.Shows("21:9 Ultrawide"));
        game.Put(Id::TrueUltrawide, "0");
        game.Put(Id::AspectRatio, "32:9");
        CHECK(TsrSettings::Get().display_aspect == "21:9" && TsrSettings::Get().true_ultrawide && Waits(game));
        TsrSettings::Values next;
        CHECK(TsrSettings::Read(Utf8(session.ini), next) && next.display_aspect == "32:9" && !next.true_ultrawide);
    }
    {
        Launcher page(session.ini, Screen(3440, 1440));
        CHECK(page.Shows("32:9 Super Ultrawide"));
    }
    const std::string text = Read(session.ini);
    CHECK(text.find("# mine") != std::string::npos && text.find("aspect_ratio = 32:9") != std::string::npos);
    {
        InGame game(session); // 32:9 is what runs now, so 16:9 is the change that waits
        game.F1();
        CHECK(Runs("32:9", false, false) && !Waits(game));
        game.Put(Id::AspectRatio, "16:9");
        CHECK(Waits(game));
        game.Put(Id::AspectRatio, "32:9");
        CHECK(!Waits(game));
        game.Put(Id::AspectRatio, "16:9");
        CHECK(Waits(game) && Runs("32:9", false, false));
    }
    InGame game(session);
    game.F1();
    CHECK(Runs("16:9", false, false) && game.Shows("16:9 Original") && !Waits(game));
}

// ------------------------------------------------- what waits for a restart ---

void NoteAfterAChange() {
    const struct {
        const char* running;
        Id id;
        const char* value;
    } cases[] = {{"16:9", Id::AspectRatio, "21:9"}, {"21:9", Id::TrueUltrawide, "1"}, {"16:10", Id::TrueAspectRatio, "1"}};
    for (const auto& [running, id, value] : cases) {
        const TsrOptions::Setting& setting = TsrOptions::SettingOf(id);
        const About about(setting.label);
        const Session session(running);
        InGame game(session);
        game.F1();
        CHECK(Runs(running, false, false) && !Waits(game));
        const std::string before = session.Get(setting.key);
        game.Put(id, value);
        CHECK(session.Get(setting.key) == value && Waits(game) && Runs(running, false, false));
        for (const TsrOptions::Page page : {TsrOptions::Page::Display, TsrOptions::Page::Gameplay}) {
            game.ToPage(page);
            CHECK(Waits(game)); // whatever page is looked at
        }
        game.Put(id, before);
        CHECK(!Waits(game));
    }
}
void NoteGoneAfterTheRestart() {
    const Session session;
    {
        InGame game(session);
        game.F1();
        game.Put(Id::AspectRatio, "21:9");
        game.Put(Id::TrueUltrawide, "1");
        CHECK(Waits(game) && Runs("16:9", false, false));
        for (int again = 0; again < 2; ++again) { // closing the menu is no restart
            game.F1();
            REQUIRE(!game.Open());
            game.F1();
            CHECK(Waits(game));
        }
    }
    {
        InGame game(session);
        game.F1();
        CHECK(Runs("21:9", true, false) && game.Shows("21:9 Ultrawide") && !Waits(game));
        game.Put(Id::TrueUltrawide, "0");
        CHECK(Waits(game) && Runs("21:9", true, false));
        game.Put(Id::TrueUltrawide, "1");
        CHECK(!Waits(game));
    }
    // The counterproof: choices that outlived the start of the game would go on waiting.
    TsrOptions::Options kept(TsrSettings::Get());
    CHECK(!kept.RestartPending() && kept.Choose(Id::AspectRatio, "32:9").saved && kept.RestartPending());
    TsrSettings::Load(Utf8(session.ini));
    CHECK(Runs("32:9", true, false) && kept.RestartPending());
    kept.Restarted();
    CHECK(!kept.RestartPending() && kept.Shown(Id::AspectRatio) == "32:9");
}
void RevertedBeforeTheRestart() {
    for (const Input input : {Input::kKeyboard, Input::kController, Input::kMouse}) {
        const About about(input == Input::kKeyboard ? "keyboard" : input == Input::kController ? "controller" : "mouse");
        const Session session;
        {
            InGame game(session);
            input == Input::kController ? game.Sticks() : game.F1();
            REQUIRE(game.Open());
            game.Put(Id::AspectRatio, "32:9", input);
            game.Put(Id::TrueUltrawide, "1", input);
            CHECK(Waits(game));
            game.Put(Id::AspectRatio, "16:9", input);
            CHECK(!Waits(game) && session.Get(kTrueUltrawideKey) == "1"); // kept, with nothing to apply to
            game.Put(Id::AspectRatio, "32:9", input);
            CHECK(Waits(game));
            game.Put(Id::TrueUltrawide, "0", input);
            game.Put(Id::AspectRatio, "16:9", input);
            CHECK(!Waits(game) && session.Choice() == (TsrViewChoice{TSR_ASPECT_ORIGINAL, 0, 0}));
        }
        InGame game(session);
        game.F1();
        CHECK(Runs("16:9", false, false) && !Waits(game));
    }
    const Session wide("21:9", true);
    InGame game(wide);
    game.F1();
    CHECK(Runs("21:9", true, false) && !Waits(game));
    game.Put(Id::AspectRatio, "16:9");
    CHECK(Waits(game));
    game.Put(Id::AspectRatio, "21:9");
    CHECK(!Waits(game));
}
TsrView ViewOn(const Session& session, TsrSize display) {
    const TsrViewChoice choice = session.Choice();
    return tsr_view_select(&choice, &tsr_resolutions[tsr_resolution_index("native")], display, {});
}
void AutomaticMigrated() {
    for (const bool sticks : {false, true}) {
        const About about(sticks ? "opened with L3 + R3" : "opened with F1");
        const Session session("auto", true, true);
        const std::string before = Read(session.ini);
        CHECK(session.Choice() == (TsrViewChoice{TSR_ASPECT_ORIGINAL, 1, 1}));
        for (const TsrSize display : {TsrSize{3440, 1440}, TsrSize{1920, 1200}, TsrSize{5120, 1440}}) {
            CHECK(ViewOn(session, display).kind == TSR_ASPECT_NONE);
        }
        InGame game(session);
        sticks ? game.Sticks() : game.F1();
        REQUIRE(game.Open());
        CHECK(Runs("16:9", true, true) && game.Shows("16:9 Original") && !game.Shows("Automatic") && !Waits(game));
        CHECK(Read(session.ini) == before);
    }
    // A window shaped for the display gets a size of the original shape; the rest of the file stays.
    const Session session;
    Write(session.ini, "# mine\nwindow_width = 2580\nwindow_height = 1080\ndisplay_aspect = auto\nskip_intro = 1\n");
    {
        Launcher page(session.ini, Screen(3440, 1440));
        CHECK(page.Shows("16:9 Original") && !page.Shows("Automatic") && page.Window() == (WindowSize{1920, 1080}));
        CHECK(page.Disabled(page.Toggle(kTrueUltrawideKey, true)));
        page.Save();
    }
    const std::string text = Read(session.ini);
    for (const char* line : {"# mine", "skip_intro = 1", "display_aspect = 16:9", "window_width = 1920"}) {
        CHECK(text.find(line) != std::string::npos);
    }
    CHECK(text.find("auto") == std::string::npos);
    Write(session.ini, "display_aspect = 3:1\ntrue_ultrawide = 1\n"); // not a shape at all
    CHECK(ViewOn(session, {5120, 1440}).kind == TSR_ASPECT_NONE);
}
void OldSettingsKept() {
    constexpr char kOld[] = "# mine\nwindow_width = 1920\nwindow_height = 1080\naspect_ratio = 32:9\nskip_intro = 1\n";
    for (const bool sticks : {false, true}) {
        const About about(sticks ? "opened with L3 + R3" : "opened with F1");
        const Session session;
        Write(session.ini, kOld);
        CHECK(session.Choice() == (TsrViewChoice{TSR_ASPECT_ORIGINAL, 0, 0}) && ViewOn(session, {5120, 1440}).kind == TSR_ASPECT_NONE);
        {
            InGame game(session);
            sticks ? game.Sticks() : game.F1();
            REQUIRE(game.Open());
            CHECK(Runs("16:9", false, false) && game.Shows("16:9 Original") && !Waits(game));
            CHECK(Read(session.ini) == kOld); // looking changes nothing
            game.Put(Id::AspectRatio, "21:9", sticks ? Input::kController : Input::kKeyboard);
            CHECK(Waits(game));
        }
        const std::string text = Read(session.ini);
        for (const char* line : {"# mine", "window_width = 1920", "aspect_ratio = 32:9", "skip_intro = 1", "display_aspect = 21:9"}) {
            CHECK(text.find(line) != std::string::npos);
        }
        CHECK(session.Choice() == (TsrViewChoice{tsr_aspect_index("21:9"), 0, 0}) && ViewOn(session, {5120, 1440}).kind == TSR_ASPECT_NONE);
    }
}
void SessionsApart() {
    const Session first("21:9", true), second;
    {
        InGame game(first);
        game.F1();
        game.Put(Id::AspectRatio, "4:3");
        game.Put(Id::TrueAspectRatio, "1");
        CHECK(Waits(game) && Runs("21:9", true, false));
    }
    const std::string kept = Read(first.ini);
    {
        InGame game(second);
        game.F1();
        CHECK(Runs("16:9", false, false) && game.Shows("16:9 Original") && !Waits(game));
        game.Put(Id::AspectRatio, "32:9");
        CHECK(Waits(game) && Read(first.ini) == kept);
    }
    {
        InGame game(first);
        game.F1();
        CHECK(Runs("4:3", true, true) && !Waits(game) && second.Get(kDisplayAspectKey) == "32:9");
    }
    LauncherSettings defaults(first.ini); // Reset to defaults in the launcher, then the game starts
    defaults.ResetToDefaults();
    CHECK(defaults.Save());
    InGame game(first);
    game.F1();
    CHECK(Runs("16:9", false, false) && game.Shows("16:9 Original") && !Waits(game) && ViewOn(first, {5120, 1440}).kind == TSR_ASPECT_NONE);
}

constexpr Scenario kScenarios[] = {
    {146, "Display page", DisplayPage},
    {147, "one True row for the shape, and none on Graphics", TrueControl},
    {148, "Aspect Ratio options", AspectOptions},
    {149, "filtered window sizes", Resolutions},
    {150, "mouse", [] { ChooseWith(Input::kMouse); }},
    {151, "keyboard", [] { ChooseWith(Input::kKeyboard); }},
    {152, "controller", [] { ChooseWith(Input::kController); }},
    {153, "DPI 100%", [] { Layout(1.0f); }},
    {154, "DPI 125%", [] { Layout(1.25f); }},
    {155, "DPI 150%", [] { Layout(1.5f); }},
    {156, "DPI 225%", [] { Layout(2.25f); }},
    {157, "853x440 window", SmallWindow},
    {158, "F1", ByF1},
    {159, "L3 + R3", ByTheSticks},
    {160, "choices kept after a restart", Kept},
    {218, "a change waits for a restart, and the menu says so", NoteAfterAChange},
    {219, "nothing waits after the restart", NoteGoneAfterTheRestart},
    {220, "changed back without a restart", RevertedBeforeTheRestart},
    {221, "settings that chose Automatic", AutomaticMigrated},
    {222, "settings of an older version kept", OldSettingsKept},
    {223, "sessions apart, and Reset to defaults", SessionsApart},
    {229, "counterproofs: each fault of the Display page is seen", Counterproofs},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("ultrawide interface", argc, argv); }
