// The Graphics card row in TRG's launcher while Vulkan is being detected, is missing or has failed, used with a
// simulated mouse, keyboard and controller at three DPI scales. The frames are never shown and no process starts.
// The other scenarios of the group are in launcher_no_vulkan_tests.cpp.
#include "install_fixture.h"

#include <chrono>
#include <memory>
#include <set>
#include <thread>

#include "graphics_card_row.h"
#include "headless_ui.h"
#include "scripted_probe.h"
#include "settings.h"
#include "trg/launcher.h"
#include "trg/platform.h"

using namespace fixture;
using namespace tsr;
using namespace std::chrono_literals;
using TsrGpuProbe::Status;
using Renderer = TsrRenderer::Choice;

namespace {

constexpr std::uint32_t kVulkan13 = (1u << 22) | (3u << 12);
constexpr char kSkippedNote[] = "Not checked: the last graphics card detection did not finish.";
constexpr char kPendingNote[] = "Detecting graphics cards...";
constexpr char kSystemNote[] = "The system chooses the card. This setting applies to the Vulkan renderer.";

TsrGpuProbe::Report Cards(std::vector<std::pair<std::string, std::string>> cards) {
    TsrGpuProbe::Report report;
    report.runtime = kVulkan13;
    report.status = Status::Incompatible;
    report.cause = "No graphics card here supports Vulkan 1.3 with the features the game needs.";
    report.advice = "Update your graphics driver and try again.";
    for (auto& [name, missing] : cards) {
        if (missing.empty()) {
            report.status = Status::Usable;
            report.cause.clear();
            report.advice.clear();
        }
        report.devices.push_back({name, kVulkan13, missing});
    }
    return report;
}

// The Display page around the row, over the launcher's own settings file and a detection of scripted processes.
class DisplayPage {
public:
    explicit DisplayPage(std::deque<Script> scripts, std::string_view ini = {}, float scale = 1.0f, bool skipped = false,
                         ImVec2 logical_size = {1280, 720})
        : scripts_(std::move(scripts)), ui_(logical_size, scale) {
        const fs::path file = folder_.path() / "tsr.ini";
        Write(file, ini);
        settings.emplace(file);
        GraphicsDetection::Options options;
        options.spawn = [this] {
            Script script = scripts_.front();
            if (scripts_.size() > 1) {
                scripts_.pop_front();
            }
            return std::make_unique<ScriptedProbe>(std::move(script));
        };
        options.marker.emplace(folder_.path(), kProbeMarkerName);
        options.timeout = 10min;
        if (skipped) {
            Write(options.marker->PathOf({0x7ffffffe, 1}), "pending\n"); // no process has that number
        }
        detection.emplace(std::move(options));

        trg::LauncherConfig config;
        config.settings = &*settings;
        config.theme = trg::Theme::Midnight();
        config.fonts = trg::LoadSystemFonts(trg::layout::kTextBody);
        trg::Page page;
        page.name = "Display";
        page.blurb = "Window, renderer and graphics card.";
        page.draw = [this](trg::Ui& ui) { Draw(ui); };
        config.pages.push_back(std::move(page));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(3);
    }

    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            detection->Poll();
            ui_.Frame([this] { launcher_->Frame(); });
        }
    }
    void Finish() {
        detection->Wait();
        Frames(3);
    }
    std::vector<std::string> Notes() const {
        return GraphicsCardNotes(*detection, settings->Get(kGraphicsCardKey), renderer);
    }
    bool Said(std::string_view part) const {
        const auto notes = Notes();
        return std::any_of(notes.begin(), notes.end(),
                           [part](const std::string& note) { return note.find(part) != std::string::npos; });
    }
    std::string Saved() const { return settings->Get(kGraphicsCardKey); }

    void Key(ImGuiKey key) {
        ImGui::GetIO().AddKeyEvent(key, true);
        Frames(2);
        ImGui::GetIO().AddKeyEvent(key, false);
        Frames(2);
    }
    ImGuiID HoveredAt(ImVec2 at) {
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        Frames(2);
        return ui_.context().HoveredId;
    }
    void ClickAt(ImVec2 at) {
        HoveredAt(at);
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        Frames(2);
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        Frames(3);
    }
    void ClickButton() {
        CHECK(HoveredAt(last.GetCenter()) == last_id);
        ClickAt(last.GetCenter());
    }
    void FocusControl() {
        focus_ = true;
        Frames(3);
    }
    // Not with Escape, which the launcher also reads as leaving.
    void CloseList() {
        if (ui_.Popup()) {
            ui_.Frame([this] {
                launcher_->Frame();
                ImGui::ClosePopupToLevel(0, true);
            });
            Frames(2);
        }
    }
    // Opens the list and clicks at one height of it; false below its end.
    bool PickAt(float below_top) {
        ClickAt(ImVec2(origin.x + 20, origin.y + ImGui::GetFrameHeight() / 2));
        ImGuiWindow* popup = ui_.Popup();
        if (!popup || below_top >= popup->Size.y) {
            CloseList();
            return false;
        }
        ClickAt(ImVec2(popup->Pos.x + popup->Size.x / 2, popup->Pos.y + below_top));
        CloseList();
        return true;
    }
    bool ListOpens() {
        ClickAt(ImVec2(origin.x + 20, origin.y + ImGui::GetFrameHeight() / 2));
        const bool opened = ui_.Popup() != nullptr;
        CloseList();
        return opened;
    }
    // Every choice the list gives by clicking somewhere in it.
    std::set<std::string> Choices(const std::string& from) {
        std::set<std::string> chosen;
        for (float y = 2; y < 400; y += 4) {
            settings->Set(kGraphicsCardKey, from);
            if (!PickAt(y)) {
                break;
            }
            chosen.insert(Saved());
        }
        return chosen;
    }
    // Nothing is wider than the page, and the row's last item is inside it.
    void Fits() const {
        CHECK(widest_ <= view.Max.x + 1.0f);
        CHECK(origin.x >= view.Min.x - 1.0f);
        CHECK(last.Min.x >= view.Min.x - 1.0f && last.Max.x <= view.Max.x + 1.0f);
        CHECK(last.GetHeight() > 0 && last.Min.y >= origin.y - 1.0f);
    }

    Renderer renderer = TsrRenderer::Vulkan;
    std::optional<LauncherSettings> settings;
    std::optional<GraphicsDetection> detection;
    ImVec2 origin{};     // where the control starts
    ImRect last, view;   // its last item and the page's inner area
    ImGuiID last_id = 0;

private:
    void Draw(trg::Ui& ui) {
        ui.Row("Graphics card", "The card the game draws with.");
        origin = ImGui::GetCursorScreenPos();
        view = ImGui::GetCurrentWindow()->WorkRect;
        if (focus_) {
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
            focus_ = false;
        }
        ImGui::BeginGroup();
        GraphicsCardControl(*settings, *detection, renderer);
        last_id = ImGui::GetItemID();
        last = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        ImGui::EndGroup();
        widest_ = ImGui::GetItemRectMax().x;
        ui.EndRows();
    }

    TempFolder folder_;
    std::deque<Script> scripts_;
    HeadlessUi ui_;
    std::unique_ptr<trg::Launcher> launcher_;
    float widest_ = 0;
    bool focus_ = false;
};

const Script kNoDriver{[] {
    TsrGpuProbe::Report report;
    report.status = Status::NoDriver;
    report.cause = "No Vulkan graphics driver was found.";
    report.advice = "Install or update your graphics driver and try again.";
    return report;
}()};
const Script kTwoCards{Cards({{"A card", ""}, {"Old card", "Vulkan 1.3"}, {"B card", ""}})};

void SkippedOffersDetect() {
    DisplayPage page({kTwoCards}, {}, 1.0f, true);
    CHECK(page.detection->state() == GraphicsDetection::State::kSkipped);
    CHECK(page.Said(kSkippedNote) && page.detection->started() == 0);
    page.ClickButton();
    CHECK(page.detection->started() == 1);
    page.Finish();
    CHECK(!page.Said(kSkippedNote) && page.detection->result()->report.usable());
}

// The longest texts the row can show, at one DPI scale.
void LaidOut(float scale) {
    const std::string name(70, 'W');
    DisplayPage page({Script{Cards({{name, "VK_EXT_robustness2"}, {name, "VK_EXT_robustness2"}, {"Old card", "Vulkan 1.3"}})}},
                     "graphics_card=Gone card\n", scale);
    page.Fits();
    CHECK(page.Said(kPendingNote));
    page.detection->Begin();
    page.Finish();
    CHECK(page.Said("lacks required Vulkan features") && page.Said("(x2)") && page.Said("OpenGL"));
    page.Fits();
    page.ClickButton();
    CHECK(page.detection->started() == 2);
}
void Dpi100() {
    LaidOut(1.0f);
}
void Dpi150() {
    LaidOut(1.5f);
}
void Dpi225() {
    LaidOut(2.25f);
}

void MissingCardStaysSaved() {
    DisplayPage page({kTwoCards}, "graphics_card=Gone card\n");
    page.detection->Begin();
    page.Finish();
    page.Frames(30);
    CHECK(page.Saved() == "Gone card");
    CHECK(page.Said("The saved card cannot be used now; the game uses A card."));
}

void UsableCardsCanBeChosen() {
    DisplayPage page({kTwoCards}, "graphics_card=A card\n");
    page.detection->Begin();
    page.Finish();
    CHECK(page.Notes().empty());
    const std::set<std::string> chosen = page.Choices("A card");
    CHECK(chosen.contains("B card"));
    CHECK(!chosen.contains("Old card"));
}

void RendererSwitchedWhilePending() {
    DisplayPage page({Script{kTwoCards.report, 0, 10min}}, "graphics_card=B card\n");
    page.detection->Begin();
    page.Frames(3);
    CHECK(page.Said(kPendingNote) && !page.ListOpens());
    page.renderer = TsrRenderer::OpenGL;
    page.Frames(3);
    CHECK(page.Said(kSystemNote) && !page.Said(kPendingNote));
    page.renderer = TsrRenderer::Direct3D11;
    page.Frames(3);
    CHECK(page.Said(kSystemNote));
    page.renderer = TsrRenderer::Auto;
    page.Frames(3);
    CHECK(page.Said(kPendingNote) && page.Saved() == "B card" && page.detection->started() == 1);
    page.detection->Shutdown();
}

void RetryByMouse() {
    DisplayPage page({kNoDriver, kTwoCards});
    page.detection->Begin();
    page.Finish();
    CHECK(page.Said("No Vulkan graphics driver") && page.Said("OpenGL"));
    page.ClickButton();
    CHECK(page.detection->started() == 2);
    page.Finish();
    CHECK(page.detection->result()->report.usable() && page.Notes().empty());
}

void RetryByKeyboardAndController() {
    for (const ImGuiKey key : {ImGuiKey_Enter, ImGuiKey_GamepadFaceDown}) {
        DisplayPage page({kNoDriver, kTwoCards});
        page.detection->Begin();
        page.Finish();
        page.FocusControl();
        page.Key(key);
        CHECK(page.detection->started() == 2);
        page.Finish();
        CHECK(page.detection->result()->report.usable());
    }
}

void SavedCardErasedWhilePending() {
    // The row as it is, and a row that drops a saved card the list does not (yet) hold.
    const auto kept = [](bool normalizes) {
        DisplayPage page({Script{kTwoCards.report, 0, 10min}}, "graphics_card=B card\n");
        page.detection->Begin();
        for (int i = 0; i < 5; ++i) {
            page.Frames(1);
            if (normalizes) {
                const ProbeResult* result = page.detection->result();
                const auto names = result ? result->report.UsableNames() : std::vector<std::string>();
                if (std::find(names.begin(), names.end(), page.Saved()) == names.end()) {
                    page.settings->Set(kGraphicsCardKey, "");
                }
            }
        }
        const bool same = page.Saved() == "B card";
        page.detection->Shutdown();
        return same;
    };
    CHECK(kept(false));
    CHECK(!kept(true));
}

const Scenario kScenarios[] = {
    {82, "a skipped detection offers Detect", SkippedOffersDetect},
    {83, "the row at 100% DPI", Dpi100},
    {84, "the row at 150% DPI", Dpi150},
    {85, "the row at 225% DPI", Dpi225},
    {86, "a saved card that is gone stays saved", MissingCardStaysSaved},
    {87, "only usable cards can be chosen", UsableCardsCanBeChosen},
    {88, "the renderer changed during a detection", RendererSwitchedWhilePending},
    {89, "Try again with the mouse", RetryByMouse},
    {90, "Try again with keyboard and controller", RetryByKeyboardAndController},
    {112, "counterproof: the saved card erased while detecting", SavedCardErasedWhilePending},
};

} // namespace

int main() {
    return RunScenarios("launcher without Vulkan, Graphics card row", kScenarios);
}
