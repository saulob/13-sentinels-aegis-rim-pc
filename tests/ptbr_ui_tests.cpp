// The launcher's pages in Portuguese (Brazil), drawn without a window: nothing is cut, no letter is missing and no English is
// left, at the resolutions and scales players have.
#include "install_fixture.h"

#include <cctype>
#include <cmath>
#include <functional>
#include <memory>
#include <set>

#include "announced.h"
#include "cheats.h"
#include "cheats_page.h"
#include "drawn_text.h"
#include "graphics_probe.h"
#include "headless_ui.h"
#include "localization/latin_letters.h"
#include "localization/ui_text.h"
#include "problem_dialog.h"
#include "settings.h"
#include "trg/launcher.h"
#include "trg/platform.h"

using namespace fixture;
using namespace tsr;

namespace {

constexpr ImVec2 kScreens[] = {{1280, 720}, {1280, 800}, {1920, 1080}, {1920, 1200}, {2560, 1440}, {3414, 1440}, {3440, 1440}, {3840, 2160}, {5120, 1440}};
constexpr ImVec2 kSmallestWindow = {900, 560};
constexpr float kConfirmButton = 150.0f; // the fixed width of the buttons that answer a question

struct Row {
    const char *label, *help, *button;
};
// The rows of the settings, installation and report pages with the longest texts, and their buttons.
constexpr Row kRows[] = {
    {"Show this launcher", "The base game and save data will not be removed", "Open user folder"},
    {"Remove update", "Returns to the base game; saves are kept.", "Remove Update..."},
    {"Reset settings", "Put the launcher and display settings back to their defaults.", "Reset all settings"},
    {"Keyboard defaults", "Puts the keyboard controls and the port hotkeys back to their defaults.", "Reset to defaults"},
    {"Turn off every cheat", "Experience and Meta-Chips you already gained stay.", "Turn all off"},
    {"Remove this mod", "Deletes the mod's own files.", "Remove..."},
    {"Render resolution in title", "Shows the frame rate and frame time in a corner of the game.", "Show settings file"},
    {"Allow overlay programs", "Open the folder containing session and crash logs", "Open logs folder"},
    {"Japanese Menu Buttons", "Controller: Circle (B) = OK, Cross (A) = cancel", "Install update..."},
    {"Frame rate in title", "Only Japanese voices are available in this version.", "Open Bug Report"},
    {"A report has a new reply", "You confirmed that this issue is fixed", "Send a new report"},
    {"A report has an update", "The report service is not available yet", "Copy report ID"},
    {"Settings file", "Close the game before removing installed updates", "View selected log"},
    {"Anti-aliasing", "Controller icons are not available for this game version", "Open GitHub issues"},
};
constexpr const char* kAnswers[] = {"Remove Update", "Remove", "Turn off", "Reset", "Cancel", "Send report"};

std::string Shown(const char* english) { return localization::TranslateLauncherText(english); }

class Page {
public:
    Page(const fs::path& ini, float scale, ImVec2 size, std::function<void(trg::Ui&)> draw) : settings(ini), ui_(size, scale), draw_(std::move(draw)) {
        trg::SetTranslator(&localization::TranslateLauncherText);
        localization::SetActiveLanguage(localization::kPortugueseBrazilKey);
        trg::LauncherConfig config;
        config.settings = &settings;
        config.fonts = fonts = trg::LoadSystemFonts(trg::layout::kTextBody);
        trg::Page page;
        page.name = "Cheats";
        page.draw = [this](trg::Ui& ui) {
            window = ImGui::GetCurrentWindow();
            if (logging_) ImGui::LogToBuffer();
            draw_(ui);
            if (logging_) {
                given_ = ui_.context().LogBuffer.c_str();
                ImGui::LogFinish();
            }
        };
        config.pages.push_back(std::move(page));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(3);
    }
    ~Page() {
        trg::SetTranslator(nullptr);
        localization::SetActiveLanguage("english");
    }
    void Frames(int count) {
        for (int i = 0; i < count; ++i) ui_.Frame([this] { launcher_->Frame(); });
    }
    // Every text the page is given, in view or not.
    std::string Given() {
        logging_ = true;
        Frames(1);
        logging_ = false;
        return given_;
    }
    // What can be read while the page is scrolled from its top to its end, one view a line.
    std::string Readable() {
        std::string seen;
        ImGui::SetScrollY(window, 0);
        Frames(3);
        for (;;) {
            const auto texture = [] { return ImGui::GetIO().Fonts->TexData ? ImGui::GetIO().Fonts->TexData->UniqueID : -1; };
            for (int before = texture() - 1; before != texture();) { // new letters may replace the texture they are known by
                before = texture();
                Frames(1);
            }
            seen += LettersInView(*window) + "\n";
            const float before = window->Scroll.y;
            ImGui::SetScrollY(window, before + window->InnerRect.GetHeight() * 0.3f);
            Frames(3);
            if (window->Scroll.y == before) return seen;
        }
    }
    bool Fits() const {
        bool fit = window->DC.CursorMaxPos.x <= window->WorkRect.Max.x + 1;
        ImPool<ImGuiTable>& tables = ui_.context().Tables;
        for (int i = 0; i < tables.GetMapSize(); ++i) {
            const ImGuiTable* table = tables.TryGetMapData(i);
            if (table && table->LastFrameActive == ui_.context().FrameCount && table->OuterWindow == window) {
                fit = fit && table->Columns[0].ContentMaxXUnfrozen <= table->Columns[0].WorkMaxX + 1;
            }
        }
        return fit;
    }

    LauncherSettings settings;
    trg::Fonts fonts;
    ImGuiWindow* window = nullptr;

private:
    HeadlessUi ui_;
    std::function<void(trg::Ui&)> draw_;
    std::unique_ptr<trg::Launcher> launcher_;
    bool logging_ = false;
    std::string given_;
};

// A window as large as the screen, in the units of the layout; the port never opens a smaller one than its least.
ImVec2 WindowOn(ImVec2 screen, float scale) { return {std::max(screen.x / scale, kSmallestWindow.x), std::max(screen.y / scale, kSmallestWindow.y)}; }

// What is cut of the rows and answers, or nothing.
std::string CutTexts(std::span<const Row> rows, std::span<const char* const> answers, float scale, ImVec2 size) {
    const TempFolder temp;
    std::string cut;
    const auto button = [&](const std::string& text, float room) {
        const float needed = ImGui::CalcTextSize(text.c_str()).x + ImGui::GetStyle().FramePadding.x * 2;
        if (needed > room + 1) cut = "button \"" + text + "\" needs " + std::to_string(int(needed)) + " of " + std::to_string(int(room));
    };
    Page page(temp.path() / "tsr.ini", scale, size, [&](trg::Ui& ui) {
        for (const Row& row : rows) {
            ui.RowLeft(row.label, row.help);
            ui.RowControl();
            const std::string text = Shown(row.button);
            button(text, ImGui::GetContentRegionAvail().x);
            ImGui::PushID(row.label);
            ImGui::Button(text.c_str(), ImVec2(-FLT_MIN, 0));
            ImGui::PopID();
        }
        ui.EndRows();
        for (const char* answer : answers) button(Shown(answer), kConfirmButton * ui.scale());
    });
    if (cut.empty() && !page.Fits()) cut = "a label is wider than its column";
    return cut;
}

void Rows(float scale) {
    for (const ImVec2& screen : kScreens) {
        const std::string cut = CutTexts(kRows, kAnswers, scale, WindowOn(screen, scale));
        const About about(std::to_string(int(screen.x)) + "x" + std::to_string(int(screen.y)) + ": " + cut);
        CHECK(cut.empty());
    }
}

// Pairs of words of `text` that cannot be read anywhere on the page, the last word included.
std::vector<std::string> Unread(const std::string& text, const std::string& readable) {
    std::vector<std::string> words, missing;
    std::string word;
    for (const char c : text + " ") {
        if (static_cast<unsigned char>(c) > ' ') word += c;
        else if (!word.empty()) words.push_back(std::exchange(word, {}));
    }
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string pair = (i ? words[i - 1] : "") + words[i];
        if (!Tells(readable, pair)) missing.push_back(pair);
    }
    return missing;
}

// Every text the Cheats page has can be read in full by scrolling, and none is in English.
void CheatsPageIsRead(float scale) {
    for (const ImVec2& screen : kScreens) {
        const TempFolder temp;
        Page page(temp.path() / "tsr.ini", scale, WindowOn(screen, scale), [](trg::Ui& ui) { CheatsPage(ui, &SupportedBuilds().front()); });
        const std::string readable = page.Readable(), given = WithoutSpaces(page.Given());
        CHECK(page.Fits());
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            const CheatInfo& cheat = *cheat_info(CheatId(id));
            for (const char* english : {cheat.name, cheat.description}) {
                const std::string text = Shown(english);
                const std::vector<std::string> missing = Unread(text, readable);
                const About about(std::to_string(int(screen.x)) + "x" + std::to_string(int(screen.y)) + ": " + text + (missing.empty() ? "" : ", not read: " + missing.front()));
                CHECK(Tells(given, text) && missing.empty());
                CHECK(text == english || !Tells(given, english));
            }
        }
        for (const char* english : {"Turn off every cheat", "Turn all off", "In the game only", "Off", "On"}) {
            const About about(english);
            CHECK(Shown(english) != english && Unread(Shown(english), readable).empty() && !Tells(given, "In the game only"));
        }
    }
}

// What the launcher's own library draws around the port's pages is in Portuguese: the button that starts the game, the key
// that is waited for and the file chooser's last filter.
void LibraryTexts(float scale) {
    const TempFolder temp;
    bool pressed = false;
    float room = 0;
    Page page(temp.path() / "tsr.ini", scale, WindowOn(kScreens[0], scale), [&](trg::Ui& ui) {
        ui.RowLeft("Cheats key", "");
        ui.RowControl();
        room = ImGui::GetContentRegionAvail().x;
        ImGui::PushID("key");
        if (std::exchange(pressed, false)) ImGui::ActivateItemByID(ImGui::GetID("F10"));
        ImGui::PopID();
        (void)ui.KeyCapture("key", "F10", room);
        ui.EndRows();
    });
    const std::string waiting = "Aperte uma tecla (Esc cancela)", before = WithoutSpaces(page.Given());
    CHECK(Tells(before, "F10") && !Tells(before, waiting));
    pressed = true;
    page.Frames(3);
    const std::string after = WithoutSpaces(page.Given());
    CHECK(Tells(after, waiting) && !Tells(after, "Press a key"));
    CHECK(page.fonts.bold->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0, waiting.c_str()).x + ImGui::GetStyle().FramePadding.x * 2 <= room + 1);
    CHECK(Shown("PLAY") == "JOGAR" && Shown("All files") == "Todos os arquivos" && Shown("Cancelled.") == "Cancelado.");
}

// Why the game cannot start here, as graphics_probe.cpp and src/loader.c say it.
void ProblemsAreExplained(float scale) {
    const std::string other_renderer = RendererAlternatives();
    const auto trouble = [&](ProbeEnd end) {
        ProbeResult result;
        result.end = end;
        const VulkanTrouble found = TroubleOf(result);
        return std::pair(found.cause, found.advice + " " + other_renderer);
    };
    const std::pair<std::string, std::string> problems[] = {
        trouble(ProbeEnd::kCrashed),
        trouble(ProbeEnd::kTimedOut),
        {"No Vulkan graphics driver was found.", "Install or update your graphics driver and try again. " + other_renderer},
        {"This processor lacks AVX, BMI1, which the game's PS4 code needs.",
         "The game needs an Intel Core 2nd generation (Sandy Bridge), AMD FX or newer processor."},
        {"The system does not enable AVX, which this processor has and the game's PS4 code needs.", "Turn AVX on in the system or in the settings of the virtual machine."},
    };
    for (const auto& [cause, advice] : problems) {
        for (const ImVec2 size : {ImVec2(640, 300), ImVec2(1280, 720)}) {
            const About about(cause);
            HeadlessUi ui(size, scale);
            const trg::Fonts fonts = trg::LoadSystemFonts(18.0f);
            ProblemDialog dialog;
            dialog.Show(cause, advice);
            const auto given = [&](std::string_view language) {
                localization::SetActiveLanguage(language);
                std::string texts;
                for (int frame = 0; frame < 4; ++frame) {
                    ui.Frame([&] {
                        ImGui::LogToBuffer();
                        dialog.Draw(fonts, trg::Theme());
                        texts = WithoutSpaces(ui.context().LogBuffer.c_str());
                        ImGui::LogFinish();
                    });
                }
                localization::SetActiveLanguage("english");
                return texts;
            };
            const std::string english = given("english");
            CHECK(Tells(english, cause) && Tells(english, advice));
            const std::string portuguese = given(localization::kPortugueseBrazilKey);
            for (const char* piece : {"processor", "graphics", "driver was", "You can also", "Turn AVX", "needs", "cannot run"}) CHECK(!Tells(portuguese, piece));
            CHECK(Tells(portuguese, "não roda neste sistema") && Tells(portuguese, "OK"));
            const ImGuiWindow* window = ui.Popup();
            REQUIRE(window != nullptr);
            CHECK(window->Pos.x >= 0 && window->Pos.y >= 0 && window->Pos.x + window->Size.x <= size.x * scale + 1 && window->ScrollMax.x == 0);
        }
    }
}

// The fonts have every letter and sign of the port's rows.
void LettersAreThere() {
    const TempFolder temp;
    Page page(temp.path() / "tsr.ini", 1.0f, {1280, 720}, [](trg::Ui&) {});
    if (!page.fonts.regular || page.fonts.regular == page.fonts.bold) return Skip("the letters of the launcher's fonts: neither Segoe UI nor DejaVu Sans is installed");
    std::set<uint32_t> letters;
    for (const localization::UiTextRow& row : localization::PortugueseBrazilUiText().rows) {
        const auto codes = localization::CodePoints(row.text).value_or(std::vector<uint32_t>());
        letters.insert(codes.begin(), codes.end());
    }
    CHECK(letters.size() > 80 && letters.contains(0xE3));
    for (const uint32_t code : letters) {
        const About about("U+" + std::to_string(code));
        CHECK(code <= ' ' || (page.fonts.regular->IsGlyphInFont(ImWchar(code)) && page.fonts.bold->IsGlyphInFont(ImWchar(code))));
    }
}

// The checks notice a long label, a long answer and a word that is not on the page.
void CutTextsAreSeen() {
    constexpr Row kLongLabel[] = {{"A label that goes on and on until no column of any page of this launcher could ever hold the whole of it", "", "OK"}};
    constexpr Row kLongButton[] = {{"OK", "", "A button that says far more than any button of this launcher has room for"}};
    constexpr const char* kLongAnswer[] = {"Remover atualização instalada"};
    CHECK(!CutTexts(kLongLabel, {}, 1.0f, kSmallestWindow).empty());
    CHECK(!CutTexts(kLongButton, {}, 1.0f, kSmallestWindow).empty());
    CHECK(!CutTexts({}, kLongAnswer, 1.0f, kSmallestWindow).empty());
    CHECK(Unread("o texto inteiro", "otextointeiro").empty() && Unread("o texto inteiro", "otextointei\nro").size() == 1 && Unread("fim", "").size() == 1);
}

constexpr Scenario kScenarios[] = {
    {1, "rows, buttons and answers at 100%", [] { Rows(1.0f); }},
    {2, "rows, buttons and answers at 150%", [] { Rows(1.5f); }},
    {3, "rows, buttons and answers at 225%", [] { Rows(2.25f); }},
    {4, "the Cheats page at 100%", [] { CheatsPageIsRead(1.0f); }},
    {5, "the Cheats page at 150%", [] { CheatsPageIsRead(1.5f); }},
    {6, "the Cheats page at 225%", [] { CheatsPageIsRead(2.25f); }},
    {7, "every letter is in the fonts", LettersAreThere},
    {9, "texts of the launcher's library at 100%", [] { LibraryTexts(1.0f); }},
    {10, "texts of the launcher's library at 150%", [] { LibraryTexts(1.5f); }},
    {11, "texts of the launcher's library at 225%", [] { LibraryTexts(2.25f); }},
    {12, "why the game cannot start, at 100%", [] { ProblemsAreExplained(1.0f); }},
    {13, "why the game cannot start, at 150%", [] { ProblemsAreExplained(1.5f); }},
    {14, "why the game cannot start, at 225%", [] { ProblemsAreExplained(2.25f); }},
    {8, "what is cut is noticed", CutTextsAreSeen},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("ptbr ui", argc, argv); }
