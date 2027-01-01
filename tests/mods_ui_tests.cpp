// Issue 2: the Mods page and the Text Language row in TRG's launcher, used with a simulated mouse, keyboard and controller
// on made-up games and mods. The frames are never shown and no dialog opens.
#include "mod_lab.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <set>
#include <thread>

#include "announced.h"
#include "drawn_text.h"
#include "file_browser.h"
#include "headless_ui.h"
#include "install_lock.h"
#include "install_source.h"
#include "language_support.h"
#include "launcher_quit.h"
#include "localization/text_corpus.h"
#include "localization/ui_text.h"
#include "mods_page.h"
#include "package_browser.h"
#include "ptbr_defects/defects.h"
#include "text_language_row.h"
#include "trg/launcher.h"
#include "trg/platform.h"

using namespace lab;

extern "C" {
int ptbr_page_defect = PTBR_PAGE_SOUND;
}

namespace {

enum class Input { kMouse, kKeyboard, kController };
constexpr Input kInputs[] = {Input::kMouse, Input::kKeyboard, Input::kController};
constexpr ImVec2 kWindowSizes[] = {{1280, 720}, {900, 560}, {853, 440}};
constexpr char kEurope100[] = "CUSA19620-1.00", kEurope101[] = "CUSA19620-1.01", kUsa100[] = "CUSA19610-1.00";

ImGuiKey Confirm(Input input) { return input == Input::kController ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter; }
ImGuiKey Down(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow; }
ImGuiKey Up(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadUp : ImGuiKey_UpArrow; }
ImGuiKey Right(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadRight : ImGuiKey_RightArrow; }

std::vector<std::string>* drawn_texts = nullptr;
const char* Record(const char* text) {
    if (drawn_texts) {
        drawn_texts->push_back(text);
    }
    return text;
}

std::string Describe(const Drawn& drawn) {
    char line[128];
    std::snprintf(line, sizeof(line), "frame %d, scrolled to %.1f of %.1f", drawn.frame, drawn.scroll, drawn.bottom);
    std::string texts = drawn.texts;
    std::erase(texts, '\r');
    return line + std::string(", focus on ") + drawn.focus + (drawn.readable ? "" : ", its letters cannot be told") + "\nits texts:\n" + texts +
           "\nas compared:\n" + WithoutSpaces(drawn.texts) + "\nin view:\n" + drawn.letters + "\n";
}

// For About: the frames a message is looked for in, as they were, and what is found of it.
std::string Explain(std::initializer_list<std::string> expected, const Drawn& ended, const Drawn& after) {
    std::string text;
    for (const std::string& part : expected) {
        text += "expected \"" + part + "\", compared as \"" + WithoutSpaces(part) + "\": " + ended.Place(part) + " in frame " + std::to_string(ended.frame) + ", " +
                after.Place(part) + " in frame " + std::to_string(after.frame) + "\n";
    }
    return text + "the result was taken in " + Describe(ended) + "after it, " + Describe(after);
}

// The Mods page, or the Text Language row, and the launcher's frame loop around them, as in launcher.cpp.
class ModsLauncher {
public:
    explicit ModsLauncher(const ModPort& from, std::string_view key = kEurope100, float scale = 1.0f, ImVec2 size = {1280, 720})
        : settings(from.port.folder() / "user" / "tsr.ini"),
          mods(from.mods, settings,
               {[this] { return blocked; }, [this](const std::string& text, double) { statuses.push_back(text); },
                [this](const std::string& line) { log += "frame " + std::to_string(frame()) + ": " + line + "\n"; }},
               All()),
          from_(from), scale_(scale), ui_(size, scale), fonts_(trg::LoadSystemFonts(trg::layout::kTextBody)) {
        SetGame(key);
        trg::LauncherConfig config;
        config.settings = &settings;
        config.theme = theme_;
        config.fonts = fonts_;
        trg::Page page;
        page.name = "Mods";
        page.blurb = "Translations and other changes to the game's texts and pictures.";
        page.draw = [this](trg::Ui& ui) { DrawPage(ui); };
        config.pages.push_back(std::move(page));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Settle();
    }
    ~ModsLauncher() { trg::SetTranslator(nullptr); }

    void SetGame(std::string_view key) {
        const GameBuild* build = key.empty() ? nullptr : &Build(key);
        languages_ = LanguagesOf(build ? from_.port.Paths(*build).app0 : fs::path(), build);
        mods.SetGame(build, build ? from_.port.Paths(*build) : GamePaths());
    }

    void Frames(int count = 1) {
        for (int i = 0; i < count; ++i) {
            const bool changing = mods.changing();
            if (changing && !changing_) {
                ended = after = {};
                steps_ = "a change was asked for before frame " + std::to_string(frame() + 1);
            }
            const bool follows = ended.frame && !after.frame;
            record_ = asked_ || changing || follows;
            bool taken = false;
            const int texture = FontTexture();
            ui_.Frame([&] {
                mods.Poll(idle);
                changing_ = mods.changing();
                taken = changing && !changing_;
                NoteWorker();
                if (taken) {
                    Note("its result was taken");
                }
                if (const auto step = std::exchange(after_poll, {})) {
                    step();
                }
                const trg::Result result = launcher_->Frame();
                if (const std::optional<fs::path> picked = browser.Draw(fonts_.regular, fonts_.size, theme_)) {
                    mods.Import(browser.source(), *picked);
                }
                plays += result == trg::Result::kPlay;
                quits += result == trg::Result::kQuit && LauncherQuitAllowed(ImGui::IsKeyPressed(ImGuiKey_Escape, false));
            });
            NoteWorker();
            if (!record_) {
                continue;
            }
            last_ = {frame(), page_text_, LettersInView(*page_), texture == FontTexture(), page_->Scroll.y, page_->ScrollMax.y,
                     NameOf(Focused())};
            if (taken) {
                ended = last_;
            } else if (follows && last_.readable) {
                after = last_;
            }
        }
    }
    int frame() const { return ui_.context().FrameCount; }
    // The last frame whose texts were recorded: each one while a change is in progress, and the frames PageText asks for.
    const Drawn& last() const { return last_; }
    // Until the change's worker has ended, without a frame in between.
    void AwaitWorker() const {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (mods.working() && std::chrono::steady_clock::now() < limit) {
            std::this_thread::yield();
        }
    }
    template <typename Condition> void Until(Condition&& condition) {
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (!condition()) {
            if (std::chrono::steady_clock::now() > limit) {
                throw std::runtime_error("the page's work did not end");
            }
            Frames();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    // Until the page's work and the check after it are done.
    void Settle() {
        int quiet = 0;
        Until([&] { return (quiet = mods.running() ? 0 : quiet + 1) > 3; });
    }

    void Key(ImGuiKey key, int held = 2) {
        ImGui::GetIO().AddKeyEvent(key, true);
        Frames(held);
        ImGui::GetIO().AddKeyEvent(key, false);
        Frames(2);
    }
    void MoveMouse(ImVec2 at) {
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        Frames();
    }
    void Click(ImVec2 at) {
        MoveMouse(at);
        Frames();
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        Frames(2);
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        Frames(2);
    }
    ImGuiID Focused() const { return ui_.context().NavId; }
    ImGuiWindow& Opened() const {
        ImGuiWindow* window = ui_.Popup();
        if (!window) {
            throw std::runtime_error("nothing is open");
        }
        return *window;
    }
    bool AnyOpen() const { return ui_.context().OpenPopupStack.Size > 0; }

    // The controls by the group of rows they are in: "Install a mod" is the first, then one group for each mod in id order.
    ImGuiID InstallButton() const { return Named("Install mod...", ImHashStr("Install mod...", 0, Rows(0, page_->ID))); }
    ImGuiID CancelButton() const { return Named("Cancel", ImHashStr("Cancel##task", 0, Rows(0, page_->ID))); }
    ImGuiID ButtonOf(const std::string& id, const char* label) const {
        const std::vector<InstalledMod> installed = ListMods(from_.mods);
        const auto mod = std::find_if(installed.begin(), installed.end(), [&](const InstalledMod& m) { return m.id == id; });
        if (mod == installed.end()) {
            throw std::runtime_error("not installed: " + id);
        }
        const ImGuiID rows = Rows(int(mod - installed.begin()) + 1, ImHashStr(id.c_str(), 0, page_->ID));
        const char* drawn = std::string_view(label) == "Disable" ? Tr(label) : label; // the one button that is not trg's
        return Named(id + "/" + label, ImHashStr(drawn, 0, std::string_view(label) == "Remove..." ? ImHashStr("Remove this mod", 0, rows) : rows));
    }
    ImGuiID LanguageBox() const { return Named("Text Language", ImHashStr("##language", 0, ImHashStr("text_language", 0, Rows(0, page_->ID)))); }
    std::string NameOf(ImGuiID id) const {
        const auto name = names_.find(id);
        return name != names_.end() ? name->second : id ? "another control" : "nothing";
    }

    void Wheel(float steps) {
        MoveMouse(page_->InnerRect.GetCenter());
        ImGui::GetIO().AddMouseWheelEvent(0, steps);
        Frames(3);
    }
    std::optional<ImVec2> Locate(ImGuiID id) {
        Wheel(1000);
        // A wheel step is five lines; two thirds of the page at a time.
        const float steps = std::max(1.0f, std::floor(page_->InnerRect.GetHeight() * 0.66f / (5 * trg::layout::kTextBody * scale_)));
        for (;;) {
            const ImRect view = page_->InnerRect;
            const float x = view.Max.x - 50 * scale_;
            std::optional<ImVec2> found = Scan(id, {x, view.Min.y + 1}, {x, view.Max.y - 1});
            const float before = page_->Scroll.y;
            if (found || (Wheel(-steps), page_->Scroll.y == before)) {
                return found;
            }
        }
    }
    std::optional<ImVec2> LocateIn(const ImGuiWindow& window, ImGuiID id) {
        for (float x = window.Pos.x + 6 * scale_; x < window.Pos.x + window.Size.x; x += 40 * scale_) {
            if (const auto found = Scan(id, {x, window.Pos.y + 1}, {x, window.Pos.y + window.Size.y - 1})) {
                return found;
            }
        }
        return std::nullopt;
    }
    bool Disabled(ImGuiID id) {
        const bool there = Locate(id).has_value();
        const bool disabled = there && ui_.context().HoveredIdIsDisabled;
        return disabled;
    }

    void FocusPage() {
        focus_ = true;
        Frames(3);
    }
    // Down or up, and to the side when there is nothing there, until the control has the focus.
    bool Reach(ImGuiID id, Input input, bool up = false) {
        ImGui::SetNavCursorVisible(true);
        std::set<ImGuiID> met;
        walked_ = NameOf(Focused());
        while (Focused() != id && met.insert(Focused()).second) {
            const ImGuiID before = Focused();
            Key(up ? Up(input) : Down(input));
            if (Focused() == before) {
                Key(Right(input));
            }
            walked_ += " > " + NameOf(Focused());
        }
        return Focused() == id;
    }
    // How many pixels of the focused control are beyond what is shown of the page.
    float FocusOutOfView() const {
        const ImRect box = ImGui::WindowRectRelToAbs(page_, page_->NavRectRel[0]), view = page_->InnerRect;
        return std::max({0.0f, view.Min.x - box.Min.x, view.Min.y - box.Min.y, box.Max.x - view.Max.x, box.Max.y - view.Max.y});
    }
    bool FocusInView() const { return FocusOutOfView() <= 2.0f; }

    void Press(ImGuiID id, Input input) {
        if (input == Input::kMouse) {
            const std::optional<ImVec2> at = Locate(id);
            REQUIRE(at.has_value());
            Click(*at);
            return;
        }
        FocusPage();
        REQUIRE(Reach(id, input));
        Key(Confirm(input), 3);
    }
    // The rows of the open box are named in the launcher's language.
    void Pick(const char* label, Input input) {
        ImGuiWindow& window = Opened();
        const ImGuiID id = window.GetID(Tr(label));
        if (input == Input::kMouse) {
            const std::optional<ImVec2> at = LocateIn(window, id);
            REQUIRE(at.has_value());
            Click(*at);
        } else {
            REQUIRE(Reach(id, input));
            Key(Confirm(input), 3);
        }
    }
    void Do(const std::string& id, const char* button, Input input) {
        Press(ButtonOf(id, button), input);
        if (std::string_view(button) != "Remove...") {
            Settle();
        }
    }

    // What the page gives to TRG's functions, text by text.
    std::vector<std::string> Texts() {
        std::vector<std::string> texts;
        drawn_texts = &texts;
        trg::SetTranslator(&Record);
        Frames(1);
        trg::SetTranslator(nullptr);
        drawn_texts = nullptr;
        return texts;
    }
    // Every text ImGui is given for the page, wherever the page is scrolled to.
    std::string PageText() {
        asked_ = true;
        Frames(1);
        asked_ = false;
        return page_text_;
    }
    bool Shows(std::string_view part) { return Tells(WithoutSpaces(PageText()), part); }
    // The player can read it now: it is neither cut off nor scrolled away.
    bool InView(std::string_view part) const { return Tells(LettersInView(*page_), part); }
    void ScrollTo(float y) {
        ImGui::SetScrollY(page_, y);
        Frames(3);
    }
    float Bottom() const { return page_->ScrollMax.y; }

    // For About: what the page is doing and showing, as its last frames left it. It draws none.
    std::string State() const {
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        char line[256];
        std::string text = "after frame " + std::to_string(frame()) + ", work: " +
                           (mods.changing() ? "a change is in progress" : mods.running() ? "the mods are being checked" : "none") + ", its worker is " +
                           (mods.working() ? "running" : "not running") + "\nsteps: " + (steps_.empty() ? "no change was asked for" : steps_) + "\nenabled: \"" +
                           SavedMods() + "\", in the mods folder:";
        for (const InstalledMod& mod : ListMods(from_.mods)) {
            text += " " + mod.id + (mod.usable() ? "" : " (" + mod.problem + ")");
        }
        std::snprintf(line, sizeof(line), "\nwindow %.0fx%.0f, scale %.2f, page %.1f high, scrolled to %.1f of %.1f\n", screen.x, screen.y, scale_,
                      page_->InnerRect.GetHeight(), page_->Scroll.y, page_->ScrollMax.y);
        text += line;
        std::snprintf(line, sizeof(line), ", %.2f pixels out of view\n", FocusOutOfView());
        text += "focus on " + NameOf(Focused()) + line + "focus went " + walked_ + "\n";
        text += "last status: " + (statuses.empty() ? "none" : statuses.back()) + "\nlog:\n" + log + "in view now:\n" + LettersInView(*page_) + "\n";
        return text + "the last frame recorded, " + Describe(last_);
    }
    bool Offers(const char* label) { return LocateIn(Opened(), Opened().GetID(Tr(label))).has_value(); }
    std::string StateOf(const std::string& name) {
        const std::vector<std::string> texts = Texts();
        auto at = std::find(texts.begin(), texts.end(), name);
        at = std::find(at, texts.end(), "Use this mod");
        return at == texts.end() || at + 1 == texts.end() ? "" : at[1];
    }
    // No text of the page's rows is cut off by its column.
    bool TextsFit() const {
        bool fit = true;
        ImPool<ImGuiTable>& tables = ui_.context().Tables;
        for (int i = 0; i < tables.GetMapSize(); ++i) {
            const ImGuiTable* table = tables.TryGetMapData(i);
            if (table && table->LastFrameActive == ui_.context().FrameCount && table->OuterWindow == page_) {
                fit = fit && table->Columns[0].ContentMaxXUnfrozen <= table->Columns[0].WorkMaxX + 1;
            }
        }
        return fit && page_->DC.CursorMaxPos.x <= page_->WorkRect.Max.x + 1;
    }
    bool OnScreen(const ImGuiWindow& window) const {
        const ImVec2 screen = ImGui::GetIO().DisplaySize;
        return window.Pos.x >= 0 && window.Pos.y >= 0 && window.Pos.x + window.Size.x <= screen.x && window.Pos.y + window.Size.y <= screen.y;
    }

    std::string SavedMods() const { return LauncherSettings(settings.file()).Get(kEnabledModsKey); }
    bool Quiet() const { return plays == 0 && quits == 0 && !AnyOpen(); }

    ImGuiID EntryOfChooser(const fs::path& folder, const std::string& name) {
        ImGuiWindow* files = ui_.Window("/files_");
        const FolderListing listing = ListFolder(folder, ".pkg", false);
        for (size_t i = 0; files && i < listing.entries.size(); ++i) {
            if (listing.entries[i].name == name) {
                return ImHashStr(name.c_str(), 0, files->GetID(int(i)));
            }
        }
        throw std::runtime_error("not listed: " + name);
    }
    ImGuiWindow& Files() const {
        ImGuiWindow* files = ui_.Window("/files_");
        if (!files) {
            throw std::runtime_error("no chooser");
        }
        return *files;
    }

    LauncherSettings settings;
    ModsPage mods;
    PackageBrowser browser;
    const char* blocked = nullptr;
    bool idle = true;
    bool away = false;          // another page is shown
    bool language_page = false; // the Gameplay page's row instead of the Mods page
    fs::path packages;          // where the package chooser opens; a request opens nothing while it is empty
    std::vector<InstallRequest> requests;
    std::vector<std::string> statuses;
    std::string log;
    Drawn ended; // the frame that took the last change's result
    Drawn after; // the next one whose letters can be told
    std::function<void()> after_poll; // done once in the next frame, before the page is drawn
    trg::Task* shown_task = nullptr;  // its progress in place of the page
    int plays = 0, quits = 0;

private:
    void Note(const char* step) { steps_ += std::string(", ") + step + " in frame " + std::to_string(frame()); }
    void NoteWorker() {
        if (const bool working = mods.working(); std::exchange(working_, working) != working) {
            Note(working ? "its worker was running" : "its worker had ended");
        }
    }
    static int FontTexture() {
        const ImTextureData* texture = ImGui::GetIO().Fonts->TexData;
        return texture ? texture->UniqueID : -1;
    }
    ImGuiID Named(const std::string& name, ImGuiID id) const {
        names_[id] = name;
        return id;
    }
    static ImGuiID Rows(int index, ImGuiID scope) { return ImHashStr(("##rows" + std::to_string(index)).c_str(), 0, scope); }

    std::optional<ImVec2> Scan(ImGuiID id, ImVec2 from, ImVec2 to) {
        std::optional<float> first;
        float last = 0;
        for (float y = from.y; y <= to.y; y += 8 * scale_) {
            MoveMouse({from.x, y});
            if (ui_.context().HoveredId == id) {
                first = first.value_or(y);
                last = y;
            } else if (first) {
                break;
            }
        }
        if (!first) {
            return std::nullopt;
        }
        const ImVec2 middle(from.x, (*first + last) * 0.5f);
        MoveMouse(middle);
        return middle;
    }

    void DrawPage(trg::Ui& ui) {
        page_ = ImGui::GetCurrentWindow();
        if (record_) {
            ImGui::LogToBuffer();
        }
        DrawContents(ui);
        if (record_) {
            page_text_ = ui_.context().LogBuffer.c_str();
            ImGui::LogFinish();
        }
    }
    void DrawContents(trg::Ui& ui) {
        if (focus_) {
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
            focus_ = false;
        }
        if (shown_task) {
            ui.TaskProgress(*shown_task);
        } else if (away) {
            ui.Paragraph("Another page.");
        } else if (language_page) {
            TextLanguageRow(ui, settings, languages_, mods);
            ui.EndRows();
        } else if (const std::optional<InstallRequest> request = mods.Draw(ui)) {
            requests.push_back(*request);
            if (!packages.empty()) {
                browser.Open(packages, request->source, request->kind);
            }
        }
    }

    const ModPort& from_;
    const trg::Theme theme_ = trg::Theme::Midnight();
    float scale_;
    HeadlessUi ui_;
    trg::Fonts fonts_;
    LanguageSupport languages_;
    std::unique_ptr<trg::Launcher> launcher_;
    ImGuiWindow* page_ = nullptr;
    bool focus_ = false;
    bool asked_ = false, record_ = false, changing_ = false, working_ = false;
    std::string page_text_, walked_, steps_;
    Drawn last_;
    mutable std::map<ImGuiID, std::string> names_;
};

// Holds the page's background work at one file while it exists; the work has ended when it is gone.
class Gate {
public:
    Gate(ModsLauncher& launcher, std::string operation, std::string file)
        : launcher_(launcher), faults_([this, operation = std::move(operation), file = std::move(file)](std::string_view done, const fs::path& path) {
              if (done == operation && path.filename() == file) {
                  reached_ = true;
                  opened_.wait();
              }
              return std::error_code();
          }) {}
    ~Gate() {
        Open();
        try {
            launcher_.Settle();
        } catch (const std::exception& e) {
            CHECK(!e.what());
        }
    }
    void Wait() {
        launcher_.Until([this] { return reached_.load(); });
        launcher_.Frames(3);
    }
    void Open() {
        if (!std::exchange(open_, true)) {
            opening_.set_value();
        }
    }

private:
    ModsLauncher& launcher_;
    std::atomic<bool> reached_{false};
    bool open_ = false;
    std::promise<void> opening_;
    const std::shared_future<void> opened_ = opening_.get_future().share();
    Faults faults_;
};

// The game and the player's saves and trophies; the settings file is the launcher's to write.
struct Kept {
    explicit Kept(const ModPort& port) : port_(port), before_(Now()) {}
    bool Same() const { return Now() == before_; }

private:
    std::pair<Snapshot, Files> Now() const {
        const fs::path user = port_.port.folder() / "user";
        return {Take(port_.port.folder() / "game"), lab::Overlay(ReadTree(user / "savedata"), ReadTree(user / "trophies"))};
    }
    const ModPort& port_;
    std::pair<Snapshot, Files> before_;
};

// What a refused change leaves as it was, each part checked by itself.
class Untouched {
public:
    Untouched(const ModPort& port, const ModsLauncher& launcher)
        : port_(port), launcher_(launcher), settings_(Read(launcher.settings.file())), enabled_(launcher.SavedMods()), files_(ReadTree(port.mods)),
          state_(State()) {}
    void Verify() const {
        CHECK(launcher_.SavedMods() == enabled_);
        CHECK(Read(launcher_.settings.file()) == settings_);
        CHECK(ReadTree(port_.mods) == files_);
        CHECK(State() == state_);
        for (const char* leftover : {".staging", ".old", ".removed", kModsLockFile}) {
            const About about(leftover);
            CHECK(!Exists(port_.mods / leftover));
        }
        {
            const FileLock lock(port_.mods / kModsLockFile);
            CHECK(lock.held());
        }
        for (const InstalledMod& mod : ListMods(port_.mods)) {
            const About about(mod.id);
            CHECK(mod.usable() && CheckModFiles(mod).problem.empty());
        }
    }

private:
    // Times, attributes and links too. The mods folder's own time is left out: its lock file comes and goes.
    Snapshot State() const {
        Snapshot state = Take(port_.mods);
        state.erase(".");
        return state;
    }
    const ModPort& port_;
    const ModsLauncher& launcher_;
    std::string settings_, enabled_;
    Files files_;
    Snapshot state_;
};

// A change ends with this message: the page is given it in the frame that takes the result, and has scrolled to it in the
// next one. It stays until something else is done.
void EndsWithMessage(ModsLauncher& launcher, const std::string& title, const std::string& text) {
    launcher.Settle();
    const Drawn ended = std::exchange(launcher.ended, {}), after = std::exchange(launcher.after, {});
    const About about("the message \"" + title + "\"", [&] { return Explain({title, text}, ended, after) + launcher.State(); });
    CHECK(ended.frame > 0);
    CHECK(ended.Given(title));
    CHECK(ended.Given(text));
    CHECK(after.InView(title));
    CHECK(after.InView(text));
    CHECK(launcher.InView(title));
    CHECK(launcher.InView(text));
    launcher.MoveMouse({1, 1});
    launcher.Frames(120);
    CHECK(launcher.InView(title));
    CHECK(launcher.InView(text));
}

ModSource Picture(const std::string& id, const std::string& art = "drawn by a player") {
    ModSource mod = EmptyMod(id);
    AddFile(mod, kButtons, Texture(art), Texture("buttons"));
    return mod;
}

const std::string kTranslationId = "made-up-translation", kTranslationName = "Mod made-up-translation";

// ------------------------------------------------------------------ the page ---

void ThePage() {
    const ModPort port;
    ModsLauncher launcher(port);
    CHECK(launcher.Shows("No mods are installed.") && launcher.Shows("The installed game is not changed"));
    CHECK(launcher.Locate(launcher.InstallButton()).has_value());
    CHECK(!launcher.mods.needs_attention() && launcher.mods.Translations().empty());

    launcher.away = true;
    launcher.Frames(3);
    PutMod(port.mods, MadeUpTranslation());
    ModSource other = Picture("other-region");
    other.manifest.builds = {kUsa100};
    other.manifest.resources[0].sources.clear();
    other.manifest.description = "Made for a test.";
    PutMod(port.mods, other);
    Write(port.mods / "broken" / kManifestFile, "{");
    launcher.away = false;
    launcher.Settle();

    CHECK(!launcher.Shows("No mods are installed."));
    CHECK(launcher.Shows(kTranslationName) && launcher.Shows("Version 1.0") && launcher.Shows("by Nobody") && launcher.Shows("Made-up"));
    CHECK(launcher.Shows("for " + std::string(Build(kEurope100).label)) && launcher.Shows("for " + std::string(Build(kUsa100).label)));
    CHECK(launcher.Shows("Made for a test."));
    CHECK(Has(launcher.StateOf(kTranslationName), "Off. It can be used with"));
    CHECK(Has(launcher.StateOf("Mod other-region"), "cannot be enabled now"));
    CHECK(launcher.Disabled(launcher.ButtonOf("other-region", "Enable")) && !launcher.Disabled(launcher.ButtonOf(kTranslationId, "Enable")));
    CHECK(launcher.Shows("This folder cannot be used: manifest.json is not valid JSON."));
    CHECK(!launcher.Locate(launcher.ButtonOf("broken", "Enable")) && launcher.Locate(launcher.ButtonOf("broken", "Remove...")).has_value());
    CHECK(launcher.mods.Translations().size() == 1 && launcher.mods.Translations()[0].name == kTranslationName);
    CHECK(launcher.SavedMods().empty() && launcher.Quiet());
}

void ImportPackageBy(Input input) {
    const ModPort port;
    const Kept kept(port);
    const std::string file = "translation \xC3\xA7 1.pkg";
    const fs::path package = port.WritePackage(PathFromUtf8(file), TranslationPackage());
    ModsLauncher launcher(port);
    launcher.packages = package.parent_path();
    launcher.Press(launcher.InstallButton(), input);
    launcher.Pick(InstallSourceLabel(InstallSource::kPackage), input);
    REQUIRE(launcher.requests.size() == 1);
    CHECK(launcher.requests[0].source == InstallSource::kPackage && launcher.requests[0].kind == PackageKind::kMod);
    launcher.Frames(4);
    REQUIRE(launcher.browser.active());
    const ImGuiID entry = launcher.EntryOfChooser(package.parent_path(), file);
    if (input == Input::kMouse) {
        const std::optional<ImVec2> at = launcher.LocateIn(launcher.Files(), entry);
        REQUIRE(at.has_value());
        launcher.Click(*at);
    } else {
        REQUIRE(launcher.Reach(entry, input));
        launcher.Key(Confirm(input));
    }
    EndsWithMessage(launcher, "Mod installed", "Press Enable to use it.");
    CHECK(!launcher.browser.active());
    const std::vector<InstalledMod> installed = ListMods(port.mods);
    REQUIRE(installed.size() == 1 && installed[0].usable());
    CHECK(launcher.SavedMods().empty());

    launcher.Do(installed[0].id, "Enable", input);
    CHECK(launcher.SavedMods() == installed[0].id);
    CHECK(launcher.StateOf(installed[0].manifest.name) == "On. The game uses it the next time it starts.");
    CHECK(!launcher.mods.needs_attention() && launcher.Quiet() && port.Clean() && kept.Same());
}
void ImportPackage() {
    for (const Input input : kInputs) {
        ImportPackageBy(input);
    }
}

void ImportFolder() {
    for (const Input input : kInputs) {
        const ModPort port;
        const Kept kept(port);
        const fs::path mod = port.port.Source("made-up", ModFiles(MadeUpTranslation())), package = port.port.Source("extracted", TranslationPackage());
        ModsLauncher launcher(port);
        launcher.Press(launcher.InstallButton(), input);
        launcher.Pick(InstallSourceLabel(InstallSource::kFolder), input);
        REQUIRE(launcher.requests.size() == 1);
        CHECK(launcher.requests[0].source == InstallSource::kFolder && launcher.requests[0].kind == PackageKind::kMod);
        for (const fs::path& folder : {mod, package}) {
            launcher.mods.Import(InstallSource::kFolder, folder);
            EndsWithMessage(launcher, "Mod installed", "Press Enable to use it.");
        }
        const Files installed = ReadTree(port.mods);
        launcher.mods.Import(InstallSource::kFolder, mod);
        EndsWithMessage(launcher, "Already installed", "its files are complete.");
        CHECK(ReadTree(port.mods) == installed);
        CHECK(ListMods(port.mods).size() == 2);
        CHECK(launcher.SavedMods().empty());
        CHECK(launcher.Quiet() && kept.Same());
    }
}

// ----------------------------------------------------- mouse, keyboard, controller ---

void WholeUse(Input input) {
    const ModPort port;
    const Kept kept(port);
    PutMod(port.mods, MadeUpTranslation());
    PutMod(port.mods, Picture("picture"));
    ModsLauncher launcher(port);
    launcher.settings.SaveNow({{kSkipIntroKey, "1"}, {kTextLanguageKey, "french"}});
    launcher.SetGame(kEurope100);
    launcher.Settle();
    for (int round = 0; round < 2; ++round) {
        launcher.Do("picture", "Enable", input);
        CHECK(launcher.SavedMods() == "picture");
        launcher.Do(kTranslationId, "Enable", input);
        CHECK(ParseModList(launcher.SavedMods()).size() == 2);
        CHECK(Has(launcher.StateOf(kTranslationName), "On. The game uses it") && Has(launcher.StateOf("Mod picture"), "On. The game uses it"));
        CHECK(launcher.mods.EnabledTranslation() == kTranslationId && !launcher.mods.needs_attention());
        launcher.Do("picture", "Disable", input);
        CHECK(launcher.SavedMods() == kTranslationId);
        launcher.Do(kTranslationId, "Disable", input);
        CHECK(launcher.SavedMods().empty() && launcher.mods.EnabledTranslation().empty());
    }
    launcher.Do("picture", "Enable", input);
    launcher.Do("picture", "Remove...", input);
    launcher.Pick("Remove", input);
    launcher.Settle();
    CHECK(!Exists(port.mods / "picture") && Exists(port.mods / kTranslationId) && launcher.SavedMods().empty());
    CHECK(!launcher.Shows("Mod picture") && launcher.Shows(kTranslationName));
    const LauncherSettings saved(launcher.settings.file());
    CHECK(saved.Get(kTextLanguageKey) == "french" && saved.GetBool(kSkipIntroKey, false));
    CHECK(launcher.Quiet() && port.Clean() && kept.Same());
}

// ------------------------------------------------------------------- layouts ---

// A page that is longer than any window, with a mod of each kind.
void PutLongPage(const ModPort& port) {
    ModSource wordy = MadeUpTranslation("a-wordy-one");
    wordy.manifest.name = "The whole community translation, with new fonts and pictures";
    CHECK(wordy.manifest.name.size() == 60); // as long as it may be
    wordy.manifest.author = "Somebody with a long name and " + std::string(30, 'x');
    for (int i = 0; i < 12; ++i) {
        wordy.manifest.description += "A long description that says what the mod changes. ";
    }
    PutMod(port.mods, wordy);
    PutMod(port.mods, Picture("picture"));
    ModSource needy = Picture("needs-another");
    needy.manifest.requires_mods = {"a-mod-that-is-not-installed"};
    PutMod(port.mods, needy);
    Write(port.mods / "unusable" / kManifestFile, "{");
}

std::string SizeName(ImVec2 size) { return std::to_string(int(size.x)) + "x" + std::to_string(int(size.y)); }

void Layout(float scale) {
    const ModPort port;
    PutLongPage(port);
    for (const ImVec2& size : kWindowSizes) {
        const About about(SizeName(size));
        ModsLauncher launcher(port, kEurope100, scale, size);
        launcher.mods.Enable("needs-another");
        launcher.Settle();
        CHECK(launcher.InView("Mod needs-another cannot be enabled"));
        const std::vector<ImGuiID> controls = {launcher.InstallButton(), launcher.ButtonOf("a-wordy-one", "Enable"), launcher.ButtonOf("a-wordy-one", "Remove..."),
                                    launcher.ButtonOf("needs-another", "Remove..."), launcher.ButtonOf("picture", "Enable"),
                                    launcher.ButtonOf("picture", "Remove..."), launcher.ButtonOf("unusable", "Remove...")};
        for (const Input input : {Input::kKeyboard, Input::kController}) {
            const auto visit = [&](ImGuiID control, bool up) {
                const About to("to " + launcher.NameOf(control) + (up ? ", going up" : ", going down") + (input == Input::kKeyboard ? ", keyboard" : ", controller"),
                               [&] { return launcher.State(); });
                CHECK(launcher.Reach(control, input, up));
                CHECK(launcher.FocusInView());
            };
            launcher.FocusPage();
            for (const ImGuiID control : controls) {
                visit(control, false);
            }
            for (size_t i = controls.size() - 1; i-- > 0;) {
                visit(controls[i], true);
            }
        }
        for (const ImGuiID control : controls) {
            const About to("the mouse on " + launcher.NameOf(control), [&] { return launcher.State(); });
            CHECK(launcher.Locate(control).has_value());
        }
        CHECK(launcher.TextsFit());

        launcher.Press(launcher.InstallButton(), Input::kKeyboard);
        CHECK(launcher.OnScreen(launcher.Opened()));
        launcher.Key(ImGuiKey_Escape);
        CHECK(!launcher.AnyOpen());
        launcher.Press(launcher.ButtonOf("a-wordy-one", "Remove..."), Input::kMouse);
        launcher.Frames(3);
        ImGuiWindow& question = launcher.Opened();
        CHECK(launcher.OnScreen(question) && question.DC.CursorMaxPos.x <= question.WorkRect.Max.x + 1);
        for (const char* button : {"Remove", "Cancel"}) {
            CHECK(launcher.LocateIn(question, question.GetID(button)).has_value());
        }
        launcher.Pick("Cancel", Input::kMouse);
        CHECK(launcher.Quiet() && ListMods(port.mods).size() == 4);
    }
}

// The message is at the top of the page and the button that led to it may be at its end.
void MessagesInView() {
    const ModPort port;
    PutLongPage(port);
    const fs::path nothing = port.port.Source("nothing", {{"readme.txt", "no mod"}}), good = port.port.Source("good", ModFiles(MadeUpTranslation()));
    for (const float scale : {1.0f, 2.25f}) {
        const About about("scale " + std::to_string(scale));
        ModsLauncher launcher(port, kEurope100, scale, kWindowSizes[2]);
        const auto at_the_bottom = [&] {
            launcher.ScrollTo(launcher.Bottom());
            CHECK(!launcher.InView("Install a mod"));
        };
        at_the_bottom();
        launcher.mods.Enable("needs-another");
        launcher.Frames(3);
        CHECK(launcher.InView("Mod needs-another cannot be enabled"));
        // It is brought into view once, and the page can be scrolled on.
        at_the_bottom();
        launcher.Frames(30);
        CHECK(!launcher.InView("Mod needs-another cannot be enabled") && launcher.Shows("Mod needs-another cannot be enabled"));
        launcher.mods.Import(InstallSource::kFolder, nothing);
        EndsWithMessage(launcher, "Not a mod", "no mod the port can read");
        at_the_bottom();
        launcher.mods.Import(InstallSource::kFolder, good);
        EndsWithMessage(launcher, "Mod installed", "Press Enable to use it.");
        launcher.mods.Remove(kTranslationId);
        launcher.Settle();
        CHECK(!Exists(port.mods / kTranslationId) && !launcher.Shows("Mod installed"));
    }
}

// The checks above notice a control that is a few pixels out of view and a message that is scrolled away or cut.
void WhatIsOutOfView() {
    const ModPort port;
    PutLongPage(port);
    ModsLauncher launcher(port, kEurope100, 2.25f, kWindowSizes[2]);
    launcher.FocusPage();
    REQUIRE(launcher.Reach(launcher.ButtonOf("unusable", "Remove..."), Input::kKeyboard));
    CHECK(launcher.FocusInView());
    const float whole = launcher.Bottom();
    float away = 0;
    while (launcher.FocusInView() && away < whole) {
        launcher.ScrollTo(whole - (away += 1));
    }
    CHECK(launcher.FocusOutOfView() > 2.0f && launcher.FocusOutOfView() < 4.0f);
    launcher.ScrollTo(0);
    CHECK(launcher.InView("Install a mod") && !launcher.InView("Install a mood"));
    launcher.ScrollTo(whole);
    CHECK(!launcher.InView("Install a mod") && launcher.Shows("Install a mod"));
    float cut = 0;
    while (!launcher.InView("Install a mod") && cut < whole) {
        launcher.ScrollTo(whole - (cut += 4));
    }
    CHECK(launcher.InView("Install a mod") && cut < whole);
}

// ------------------------------------------------------- states and messages ---

void States() {
    const ModPort port({kEurope100, kEurope101});
    PutMod(port.mods, MadeUpTranslation());
    PutMod(port.mods, MadeUpTranslation("second-translation", "Second"));
    PutMod(port.mods, Picture("picture"));
    PutMod(port.mods, Picture("same-picture", "another drawing"));
    ModSource needy = Picture("needy");
    needy.manifest.resources.clear();
    needy.files.clear();
    AddFile(needy, kFontFile, FontFile("new"), FontFile("game"));
    needy.manifest.requires_mods = {"picture"};
    PutMod(port.mods, needy);
    ModsLauncher launcher(port);

    CHECK(Has(launcher.StateOf("Mod needy"), "Off. It cannot be enabled now: ") && launcher.Disabled(launcher.ButtonOf("needy", "Enable")));
    launcher.Do("picture", "Enable", Input::kMouse);
    launcher.Do("needy", "Enable", Input::kMouse);
    launcher.Do(kTranslationId, "Enable", Input::kMouse);
    CHECK(ParseModList(launcher.SavedMods()).size() == 3 && !launcher.mods.needs_attention());
    for (const char* rival : {"same-picture", "second-translation"}) {
        const About about(rival);
        const std::string state = launcher.StateOf("Mod " + std::string(rival));
        CHECK(Has(state, "Off. It cannot be enabled now: ") && Has(state, "Mod "));
        CHECK(launcher.Disabled(launcher.ButtonOf(rival, "Enable")));
    }

    // Another build of the game was made the active one.
    launcher.SetGame(kEurope101);
    launcher.Settle();
    CHECK(Has(launcher.StateOf(kTranslationName), "On, but not used: ") && launcher.mods.needs_attention());
    CHECK(ParseModList(launcher.SavedMods()).size() == 3);
    launcher.SetGame({});
    launcher.Settle();
    CHECK(Has(launcher.StateOf(kTranslationName), "the game is not installed") && !launcher.mods.needs_attention());
    CHECK(launcher.StateOf("Mod same-picture") == "Off. Install the game to use it.");
    launcher.SetGame(kEurope100);
    launcher.Settle();
    CHECK(Has(launcher.StateOf(kTranslationName), "On. The game uses it") && !launcher.mods.needs_attention());

    // A file of a mod in use was changed outside of the launcher.
    launcher.away = true;
    launcher.Frames(3);
    Write(port.mods / kTranslationId / "resources" / kTips, Table({"changed by hand"}));
    launcher.away = false;
    launcher.Settle();
    CHECK(Has(launcher.StateOf(kTranslationName), "is not the file the mod was installed with") && launcher.mods.needs_attention());
    CHECK(Has(launcher.StateOf("Mod picture"), "On. The game uses it"));
    CHECK(Has(launcher.log, "mod " + kTranslationId + " is not used: "));
}

void Messages() {
    const ModPort port;
    const Kept kept(port);
    PutMod(port.mods, Picture("picture"));
    ModsLauncher launcher(port);
    launcher.Do("picture", "Enable", Input::kMouse);
    REQUIRE(launcher.SavedMods() == "picture");
    const Untouched before(port, launcher);
    const Files package = TranslationPackage();
    const fs::path here = port.port.temp() / "player";
    Write(here / "text.pkg", "not a package");
    const std::string whole = FakePackage(package);
    Write(here / "cut.pkg", std::string_view(whole).substr(0, whole.size() / 2));
    struct Case {
        const char* title;
        std::string says;
        InstallSource source;
        fs::path path;
    };
    ModSource american = Picture("american");
    american.manifest.builds = {kUsa100};
    american.manifest.resources[0].sources.clear();
    ModSource damaged = Picture("damaged");
    damaged.files.begin()->second += "x";
    ModSource future = Picture("future");
    const std::string format = WriteManifest(future.manifest);
    Files newer = ModFiles(future);
    newer[kManifestFile] = std::string(format).replace(format.find("\"format\": 1"), 11, "\"format\": 9");
    const Case cases[] = {
        {"Not a mod", "The package is no mod the port can read.", InstallSource::kPackage, here / "text.pkg"},
        {"Not a mod", "The folder is no mod the port can read.", InstallSource::kFolder, port.port.Source("empty", {{"readme.txt", "nothing"}})},
        {"Not a mod", "manifest format 9", InstallSource::kFolder, port.port.Source("newer", newer)},
        {"Mod for another region", "Install the USA game to use it.", InstallSource::kPackage,
         port.WritePackage("american.pkg", TranslationPackage(TranslatedEntries(), "CUSA19610-1.01"))},
        {"Mod for another version", "the installed game is " + std::string(Build(kEurope100).label), InstallSource::kFolder,
         port.port.Source("american", ModFiles(american))},
        {"Damaged mod", "has damaged files. Nothing was changed.", InstallSource::kFolder, port.port.Source("damaged", ModFiles(damaged))},
        {"Incomplete mod", "is not complete. Download it again.", InstallSource::kPackage, here / "cut.pkg"},
    };
    for (const Case& bad : cases) {
        const About about("refusing " + Utf8(bad.path.filename()), [&] { return launcher.State(); });
        launcher.mods.Import(bad.source, bad.path);
        EndsWithMessage(launcher, bad.title, bad.says);
        CHECK(!launcher.Shows(Utf8(port.port.temp())));
        before.Verify();
        CHECK(Has(launcher.StateOf("Mod picture"), "On. The game uses it"));
    }
    CHECK(kept.Same());
    // The next good result takes the message's place, and a refusal after it leaves what it installed.
    const fs::path good = port.port.Source("good", ModFiles(MadeUpTranslation()));
    launcher.mods.Import(InstallSource::kFolder, good);
    EndsWithMessage(launcher, "Mod installed", "Press Enable to use it.");
    CHECK(!launcher.Shows("Incomplete mod"));
    CHECK(launcher.SavedMods() == "picture");
    const Untouched installed(port, launcher);
    launcher.mods.Import(InstallSource::kFolder, good);
    EndsWithMessage(launcher, "Already installed", "its files are complete.");
    installed.Verify();
    launcher.mods.Import(InstallSource::kPackage, here / "cut.pkg");
    EndsWithMessage(launcher, "Incomplete mod", "Nothing was changed.");
    installed.Verify();

    // Settings that cannot be written leave the mod off, and the page says so.
    launcher.Do("picture", "Disable", Input::kMouse);
    const fs::path ini = launcher.settings.file();
    const std::string kept_settings = Read(ini);
    fs::remove(ini);
    fs::create_directories(ini / "in the way");
    launcher.Do("picture", "Enable", Input::kMouse);
    EndsWithMessage(launcher, "Mod picture was not enabled", "The settings file cannot be written.");
    CHECK(Has(launcher.StateOf("Mod picture"), "Off."));
    fs::remove_all(ini);
    Write(ini, kept_settings);
    launcher.Do("picture", "Enable", Input::kMouse);
    CHECK(launcher.SavedMods() == "picture");
    CHECK(kept.Same());
}

// ------------------------------------------------------- progress and cancel ---

void Progress() {
    const ModPort port;
    PutMod(port.mods, Picture("picture"));
    const fs::path mod = port.port.Source("made-up", ModFiles(MadeUpTranslation()));
    ModsLauncher launcher(port);
    {
        Gate gate(launcher, "write", "tips.fms");
        launcher.mods.Import(InstallSource::kFolder, mod);
        gate.Wait();
        const About about("copying", [&] { return launcher.State(); });
        CHECK(launcher.mods.changing() && launcher.mods.working() && launcher.mods.running());
        CHECK(launcher.Shows("Copying the mod..."));
        CHECK(launcher.Locate(launcher.CancelButton()).has_value() && !launcher.Locate(launcher.InstallButton()));
        CHECK(launcher.Disabled(launcher.ButtonOf("picture", "Enable")) && launcher.Disabled(launcher.ButtonOf("picture", "Remove...")));

        // Nothing else is started meanwhile, whoever asks for it.
        launcher.statuses.clear();
        launcher.mods.Import(InstallSource::kFolder, mod);
        launcher.mods.Enable("picture");
        launcher.mods.Disable("picture");
        launcher.mods.Remove("picture");
        CHECK(launcher.statuses == std::vector<std::string>(4, "Wait for the change to the mods to finish."));
        launcher.language_page = true;
        {
            const About row("the Text Language row", [&] { return launcher.State(); });
            CHECK(launcher.Shows("Copying the mod..."));
            CHECK(launcher.Shows("Text Language"));
            CHECK(launcher.Locate(launcher.CancelButton()).has_value());
            CHECK(!launcher.Locate(launcher.LanguageBox()));
        }
        launcher.language_page = false;
    }
    EndsWithMessage(launcher, "Mod installed", "Press Enable to use it.");
    CHECK(ListMods(port.mods).size() == 2);
    CHECK(launcher.SavedMods().empty());
    {
        Gate gate(launcher, "write", "tips.fms");
        launcher.mods.Import(InstallSource::kFolder, port.port.Source("extracted", TranslationPackage()));
        gate.Wait();
        const About about("extracting", [&] { return launcher.State(); });
        CHECK(launcher.Shows("Extracting the mod..."));
    }
    EndsWithMessage(launcher, "Mod installed", "Press Enable to use it.");
    CHECK(ListMods(port.mods).size() == 3);

    // While the game's files are being changed the mods stay as they are.
    launcher.statuses.clear();
    launcher.blocked = "Wait for the game file changes to finish.";
    launcher.Press(launcher.InstallButton(), Input::kMouse);
    CHECK(!launcher.AnyOpen() && launcher.requests.empty());
    launcher.Do("picture", "Enable", Input::kMouse);
    CHECK(launcher.SavedMods().empty() && launcher.statuses == std::vector<std::string>(2, launcher.blocked));
    launcher.blocked = nullptr;

    // A check waits until nothing else uses the game's archives.
    launcher.idle = false;
    launcher.SetGame(kEurope100);
    launcher.Frames(10);
    CHECK(!launcher.mods.running());
    launcher.idle = true;
    launcher.Frames();
    launcher.Settle();
    launcher.Do("picture", "Enable", Input::kMouse);
    CHECK(launcher.SavedMods() == "picture");
}

// The label of the work, whatever its length.
void ProgressLabels() {
    const ModPort port;
    ModsLauncher launcher(port);
    trg::Task task;
    std::promise<void> over;
    task.Start("", [done = over.get_future().share()](trg::Task&) {
        done.wait();
        return std::string();
    });
    launcher.shown_task = &task;
    for (const size_t length : {8, 15, 16, 22, 23, 40, 120}) {
        const About about(std::to_string(length) + " letters", [&] { return launcher.State(); });
        std::string label;
        while (label.size() < length) {
            label += char('A' + label.size() % 26);
        }
        task.SetLabel(label);
        task.Progress(0, 0);
        CHECK(launcher.Shows(label));
        task.Progress(1, 4);
        CHECK(launcher.Shows(label + " 25%"));
    }
    launcher.shown_task = nullptr;
}

// A worker ends at any moment. Until its result is taken the page still says nothing, and nothing else may be changed.
void EndsAtAnyMoment() {
    const std::string wait = "Wait for the change to the mods to finish.";
    for (const bool in_a_frame : {false, true}) {
        const ModPort port;
        PutMod(port.mods, Picture("picture"));
        const fs::path mod = port.port.Source("made-up", ModFiles(MadeUpTranslation()));
        ModsLauncher launcher(port);
        const About about(in_a_frame ? "the worker ends within a frame" : "the worker ends between two frames", [&] { return launcher.State(); });
        launcher.Do("picture", "Enable", Input::kMouse);
        const auto end = [&](Gate& gate) {
            const auto open = [&] {
                gate.Open();
                launcher.AwaitWorker();
            };
            if (in_a_frame) {
                launcher.after_poll = open;
                launcher.Frames();
            } else {
                open();
            }
            CHECK(launcher.mods.changing() && !launcher.mods.working() && !launcher.ended.frame);
        };
        {
            Gate gate(launcher, "write", "tips.fms");
            launcher.mods.Import(InstallSource::kFolder, mod);
            gate.Wait();
            end(gate);
            CHECK(launcher.last().frame == launcher.frame() && !launcher.last().Given("Mod installed"));
            launcher.statuses.clear();
            launcher.mods.Disable("picture");
            CHECK(launcher.statuses == std::vector<std::string>{wait});
            launcher.Frames();
            CHECK(!launcher.mods.changing());
            CHECK(launcher.ended.frame == launcher.frame() && launcher.ended.Given("Mod installed"));
        }
        EndsWithMessage(launcher, "Mod installed", "Press Enable to use it.");

        fs::remove_all(port.mods / ".cache"); // its files are read again
        {
            Gate gate(launcher, "read", "sysmsg.fms");
            launcher.mods.Enable(kTranslationId);
            gate.Wait();
            end(gate);
            launcher.statuses.clear();
            launcher.mods.Disable("picture");
            CHECK(launcher.statuses == std::vector<std::string>{wait});
            CHECK(launcher.SavedMods() == "picture");
        }
        CHECK((ParseModList(launcher.SavedMods()) == std::vector<std::string>{"picture", kTranslationId}));

        // As fast as a worker can be: it ends in the frame that starts it.
        {
            const FileLock another_window(port.mods / kModsLockFile);
            REQUIRE(another_window.held());
            launcher.mods.Remove(kTranslationId);
            launcher.after_poll = [&] { launcher.AwaitWorker(); };
            launcher.Frames();
            CHECK(launcher.mods.changing() && !launcher.mods.working() && !launcher.ended.frame);
            launcher.Frames();
            CHECK(launcher.ended.frame == launcher.frame());
            EndsWithMessage(launcher, kTranslationName + " was not removed", "Another window of the launcher is changing the mods.");
        }
        CHECK(ParseModList(launcher.SavedMods()).size() == 2 && Exists(port.mods / kTranslationId));
    }
}

// The checks above tell a message that is shown from one that is not there, is somewhere else or was not recorded.
void WhatIsAMessage(float scale) {
    const ModPort port;
    PutLongPage(port);
    const fs::path good = port.port.Source("good", ModFiles(MadeUpTranslation()));
    const std::string title = "Already installed", text = "its files are complete.";
    ModsLauncher launcher(port, kEurope100, scale, scale > 1.0f ? kWindowSizes[0] : kWindowSizes[2]);
    launcher.mods.Import(InstallSource::kFolder, good);
    EndsWithMessage(launcher, "Mod installed", "Press Enable to use it.");
    launcher.mods.Import(InstallSource::kFolder, good);
    EndsWithMessage(launcher, title, text);

    const auto import = [&] {
        launcher.mods.Import(InstallSource::kFolder, good);
        launcher.Until([&] {
            launcher.AwaitWorker();
            return !launcher.mods.changing();
        });
        launcher.Frames();
        REQUIRE(launcher.ended.frame && launcher.ended.readable && launcher.after.frame == launcher.ended.frame + 1);
    };
    const auto place = [](const Drawn& drawn, const std::string& part) { return std::string(drawn.Place(part)); };
    launcher.ScrollTo(0);
    import();
    const Drawn at_the_top = launcher.ended;
    CHECK(place(at_the_top, title) == "shown" && place(at_the_top, text) == "shown");
    for (const char* other : {"Mod installed", "Already  removed", "", " \n"}) {
        CHECK(place(at_the_top, other) == "absent");
    }
    Drawn not_recorded = at_the_top;
    not_recorded.texts.clear();
    CHECK(place(not_recorded, title) == "in view, not recorded");

    launcher.ScrollTo(launcher.Bottom());
    import();
    CHECK(launcher.ended.scroll > 0 && place(launcher.ended, title) == "out of view" && place(launcher.after, title) == "shown");

    // Describing the page changes nothing on it. The check that follows a change ends whenever its worker does, so it is
    // waited for: a description made while it runs tells of a worker that is still at it.
    const Drawn ended = launcher.ended, after = launcher.after;
    launcher.Settle();
    const int frame = launcher.frame();
    const Drawn last = launcher.last();
    const std::string state = launcher.State(), explained = Explain({title, text}, ended, after);
    CHECK(Has(state, "work: none"));
    CHECK(state == launcher.State() && launcher.frame() == frame && launcher.last().frame == last.frame && launcher.last().texts == last.texts);
    CHECK(Has(state, "after frame " + std::to_string(frame)) && Has(state, "its result was taken in frame " + std::to_string(ended.frame)));
    CHECK(Has(explained, "compared as \"Alreadyinstalled\": out of view in frame " + std::to_string(ended.frame) + ", shown in frame " +
                             std::to_string(ended.frame + 1)));

    // The list is read again when the page is opened again, and the message stays.
    launcher.away = true;
    launcher.Frames(3);
    CHECK(!launcher.InView(title));
    PutMod(port.mods, Picture("put-there-meanwhile"));
    launcher.away = false;
    launcher.Settle();
    CHECK(launcher.Shows("Mod put-there-meanwhile") && launcher.InView(title) && launcher.InView(text));
    launcher.mods.Enable("needs-another");
    launcher.Frames(3);
    CHECK(!launcher.Shows(title) && launcher.InView("Mod needs-another cannot be enabled"));
}

void Cancelling() {
    for (const Input input : kInputs) {
        const ModPort port;
        const Kept kept(port);
        const fs::path mod = port.port.Source("made-up", ModFiles(MadeUpTranslation()));
        ModsLauncher launcher(port);
        {
            Gate gate(launcher, "write", "tips.fms");
            launcher.mods.Import(InstallSource::kFolder, mod);
            gate.Wait();
            launcher.Press(launcher.CancelButton(), input);
        }
        CHECK(launcher.ended.frame && !launcher.ended.Given("Mod installed"));
        CHECK(launcher.statuses.size() == 1 && Has(launcher.statuses.back(), "Cancelled. The mod was not installed."));
        CHECK(ListMods(port.mods).empty() && port.Clean() && launcher.Shows("No mods are installed."));

        launcher.mods.Import(InstallSource::kFolder, mod);
        launcher.Settle();
        CHECK(ListMods(port.mods).size() == 1);
        launcher.statuses.clear();
        fs::remove_all(port.mods / ".cache"); // its files are read again
        {
            Gate gate(launcher, "read", "sysmsg.fms");
            launcher.Press(launcher.ButtonOf(kTranslationId, "Enable"), Input::kMouse);
            gate.Wait();
            launcher.Press(launcher.CancelButton(), input);
        }
        CHECK(launcher.statuses.size() == 1 && Has(launcher.statuses.back(), "Cancelled. ") && Has(launcher.statuses.back(), "was not enabled"));
        CHECK(launcher.SavedMods().empty() && Has(launcher.StateOf(kTranslationName), "Off."));
        launcher.Do(kTranslationId, "Enable", input);
        CHECK(launcher.SavedMods() == kTranslationId && launcher.Quiet() && kept.Same());
    }
}

void ConfirmRemoval() {
    for (const Input input : kInputs) {
        const ModPort port;
        const Kept kept(port);
        PutMod(port.mods, MadeUpTranslation());
        ModsLauncher launcher(port);
        launcher.Do(kTranslationId, "Enable", input);
        const Files before = ReadTree(port.mods / kTranslationId);
        launcher.Do(kTranslationId, "Remove...", input);
        launcher.Frames(2);
        const std::vector<std::string> texts = launcher.Texts();
        CHECK(std::any_of(texts.begin(), texts.end(), [](const std::string& text) {
            return Has(text, "Remove " + kTranslationName + "?") && Has(text, "your saves and your settings are kept");
        }));
        CHECK(ReadTree(port.mods / kTranslationId) == before);
        launcher.Pick("Cancel", input);
        launcher.Settle();
        CHECK(!launcher.AnyOpen() && ReadTree(port.mods / kTranslationId) == before && launcher.SavedMods() == kTranslationId);

        launcher.Do(kTranslationId, "Remove...", input);
        launcher.Frames(2);
        launcher.Key(ImGuiKey_Escape);
        launcher.Settle();
        CHECK(launcher.Quiet() && ReadTree(port.mods / kTranslationId) == before);

        launcher.Do(kTranslationId, "Remove...", input);
        launcher.Frames(2);
        launcher.Pick("Remove", input);
        launcher.Settle();
        CHECK(ListMods(port.mods).empty() && launcher.SavedMods().empty() && port.Clean() && kept.Same());
        CHECK(launcher.statuses.back() == kTranslationName + " was removed.");
    }
    // A mod that cannot be deleted stays whole and enabled.
    const ModPort port;
    PutMod(port.mods, MadeUpTranslation());
    ModsLauncher launcher(port);
    launcher.Do(kTranslationId, "Enable", Input::kMouse);
    const Untouched before(port, launcher);
    const auto refused = [&](const char* why) {
        launcher.Do(kTranslationId, "Remove...", Input::kMouse);
        launcher.Pick("Remove", Input::kMouse);
        EndsWithMessage(launcher, kTranslationName + " was not removed", why);
    };
    {
        const Faults faults([](std::string_view operation, const fs::path&) {
            return operation == "rename" ? Error(std::errc::permission_denied) : std::error_code();
        });
        refused("Its files are in use or cannot be deleted.");
    }
    before.Verify();
    CHECK(Has(launcher.StateOf(kTranslationName), "On. The game uses it"));
    {
        const FileLock another_window(port.mods / kModsLockFile);
        REQUIRE(another_window.held());
        refused("Another window of the launcher is changing the mods.");
    }
    before.Verify();
    CHECK(Has(launcher.StateOf(kTranslationName), "On. The game uses it"));
}

void Persistence() {
    const ModPort port;
    PutMod(port.mods, MadeUpTranslation());
    PutMod(port.mods, Picture("picture"));
    {
        ModsLauncher launcher(port);
        launcher.settings.Set(kSkipIntroKey, "1"); // an edit that was not saved
        launcher.Do(kTranslationId, "Enable", Input::kKeyboard);
        CHECK(!LauncherSettings(launcher.settings.file()).GetBool(kSkipIntroKey, false) && launcher.settings.GetBool(kSkipIntroKey, false));
    }
    {
        ModsLauncher launcher(port);
        CHECK(launcher.SavedMods() == kTranslationId && Has(launcher.StateOf(kTranslationName), "On. The game uses it"));
        CHECK(Has(launcher.StateOf("Mod picture"), "Off."));
        launcher.settings.ResetToDefaults();
        launcher.settings.Save();
        CHECK(launcher.SavedMods() == kTranslationId);
        launcher.Do(kTranslationId, "Disable", Input::kKeyboard);
    }
    const ModsLauncher launcher(port);
    CHECK(launcher.SavedMods().empty() && ListMods(port.mods).size() == 2);
}

// Another launcher changes the list of mods while this one shows its own.
void AnotherLauncherEnables() {
    const ModPort port;
    PutMod(port.mods, MadeUpTranslation());
    PutMod(port.mods, Picture("picture"));
    ModsLauncher launcher(port);
    LauncherSettings other(launcher.settings.file());
    REQUIRE(other.SaveNow({{kEnabledModsKey, "picture"}}));
    launcher.Do(kTranslationId, "Enable", Input::kKeyboard);
    CHECK(ParseModList(launcher.SavedMods()) == std::vector<std::string>({"picture", kTranslationId}));
    REQUIRE(LauncherSettings(launcher.settings.file()).SaveNow({{kEnabledModsKey, std::string(kTranslationId)}}));
    launcher.Do(kTranslationId, "Disable", Input::kKeyboard);
    CHECK(launcher.SavedMods().empty()); // what the other one disabled does not come back
}

// ------------------------------------------------------ the Text Language row ---

void LanguageRow() {
    for (const Input input : kInputs) {
        const ModPort port;
        const Kept kept(port);
        PutMod(port.mods, MadeUpTranslation());
        PutMod(port.mods, MadeUpTranslation("second-translation", "Second"));
        PutMod(port.mods, Picture("picture"));
        ModSource american = MadeUpTranslation("american");
        american.manifest.builds = {kUsa100};
        for (ModResource& resource : american.manifest.resources) {
            resource.sources.clear();
        }
        PutMod(port.mods, american);
        ModsLauncher launcher(port);
        launcher.Do("picture", "Enable", input);
        launcher.language_page = true;
        launcher.Frames(3);
        const auto choose = [&](const char* label) {
            launcher.Press(launcher.LanguageBox(), input);
            launcher.Pick(label, input);
            launcher.Settle();
        };
        launcher.Press(launcher.LanguageBox(), Input::kMouse);
        CHECK(launcher.Offers("Mod second-translation (mod)") && launcher.Offers("Mod made-up-translation (mod)") && launcher.Offers("French"));
        CHECK(!launcher.Offers("Mod american (mod)") && !launcher.Offers("Mod picture (mod)"));
        launcher.Key(ImGuiKey_Escape);

        choose("French");
        CHECK(launcher.settings.Get(kTextLanguageKey) == "french" && launcher.SavedMods() == "picture");
        choose("Mod made-up-translation (mod)");
        CHECK(launcher.mods.EnabledTranslation() == kTranslationId && launcher.settings.Get(kTextLanguageKey) == "french");
        choose("Mod second-translation (mod)");
        CHECK((ParseModList(launcher.SavedMods()) == std::vector<std::string>{"picture", "second-translation"}));
        choose("English");
        CHECK(launcher.SavedMods() == "picture" && LauncherSettings(launcher.settings.file()).Get(kTextLanguageKey) == "english");

        // A translation that stops working is named, and the game's language is shown.
        choose("Mod made-up-translation (mod)");
        Write(port.mods / kTranslationId / "resources" / kTips, Table({"changed by hand"}));
        launcher.SetGame(kEurope100);
        launcher.Settle();
        CHECK(launcher.Shows("The translation that is on is not used: ") && launcher.Shows("See the Mods page."));
        CHECK(launcher.Quiet() && kept.Same());
    }
}

// ------------------------------------------------------ Portuguese (Brazil) ---

// A made-up corpus in place of the program's own, as finished or not as the test wants it.
class MadeUpCorpus {
public:
    explicit MadeUpCorpus(bool released) {
        corpus_.released = released;
        corpus_.texts[kTips]["tips-0000000000-0"] = {"made up", "translated", {}};
        localization::UseCorpusForTests(&corpus_);
    }
    ~MadeUpCorpus() {
        localization::UseCorpusForTests(nullptr);
        localization::SetActiveLanguage("");
    }

private:
    localization::TextCorpus corpus_;
};
constexpr char kPortuguese[] = "portuguese_brazil", kPortugueseLabel[] = "Portugu\xC3\xAAs (Brasil)";

void PortugueseRow(float scale) {
    for (const ImVec2& size : kWindowSizes) {
        const About about(SizeName(size));
        const ModPort port;
        const Kept kept(port);
        PutMod(port.mods, MadeUpTranslation());
        PutMod(port.mods, Picture("picture"));
        {
            // The program's own corpus is not finished: nothing is offered, and a choice made elsewhere is kept.
            const MadeUpCorpus unfinished(false);
            ModsLauncher launcher(port, kEurope100, scale, size);
            launcher.settings.SaveNow({{kTextLanguageKey, kPortuguese}, {kSkipIntroKey, "1"}});
            launcher.language_page = true;
            launcher.Frames(3);
            launcher.Press(launcher.LanguageBox(), Input::kMouse);
            CHECK(!launcher.Offers(kPortugueseLabel) && launcher.Offers("English"));
            launcher.Key(ImGuiKey_Escape);
            CHECK(launcher.Shows("is not installed for this version") && launcher.settings.Get(kTextLanguageKey) == kPortuguese);
            launcher.settings.SaveNow({{kTextLanguageKey, "french"}});
        }
        const MadeUpCorpus finished(true);
        for (const Input input : kInputs) {
            ModsLauncher launcher(port, kEurope100, scale, size);
            const About state("the row", [&] { return launcher.State(); });
            launcher.Do("picture", "Enable", Input::kMouse);
            launcher.language_page = true;
            launcher.Frames(3);
            const auto choose = [&](const char* label) {
                launcher.Press(launcher.LanguageBox(), input);
                CHECK(launcher.OnScreen(launcher.Opened()));
                launcher.Pick(label, input);
                launcher.Settle();
            };
            choose(kPortugueseLabel);
            CHECK(launcher.settings.Save() && LauncherSettings(launcher.settings.file()).Get(kTextLanguageKey) == kPortuguese && launcher.Shows(kPortugueseLabel));
            CHECK(launcher.settings.GetBool(kSkipIntroKey, false) && launcher.SavedMods() == "picture");
            CHECK(!launcher.Shows("is not installed for this version") && launcher.TextsFit());
            choose("Mod made-up-translation (mod)");
            CHECK(launcher.mods.EnabledTranslation() == kTranslationId);
            choose(kPortugueseLabel);
            CHECK(launcher.mods.EnabledTranslation().empty() && launcher.SavedMods() == "picture");
            choose("French");
            CHECK(launcher.settings.Get(kTextLanguageKey) == "french" && !launcher.Shows(kPortugueseLabel));
            choose(kPortugueseLabel);
            launcher.language_page = false;
            launcher.Frames(3);
            launcher.Do("picture", "Disable", Input::kMouse);
            CHECK(launcher.Quiet() && launcher.settings.Save());
        }
        ModsLauncher again(port, kEurope100, scale, size);
        again.language_page = true;
        CHECK(again.Shows(kPortugueseLabel) && again.settings.GetBool(kSkipIntroKey, false) && kept.Same());
        again.settings.SaveNow({{kTextLanguageKey, "english"}});
    }
}

// Portuguese takes the place of the text language that was chosen before it. The Asian edition has two that it can take.
void PortugueseOverBothChinese() {
    constexpr char kAsia[] = "CUSA18093-1.00";
    const MadeUpCorpus finished(true);
    const ModPort port({kAsia});
    PutMod(port.mods, Picture("picture"));
    for (const Input input : kInputs) {
        ModsLauncher launcher(port, kAsia);
        launcher.language_page = true;
        launcher.Frames(3);
        const auto choose = [&](const char* label) {
            launcher.Press(launcher.LanguageBox(), input);
            launcher.Pick(label, input);
            launcher.Settle();
        };
        for (const auto& [label, key] : {std::pair("Simplified Chinese", "schinese"), std::pair("Traditional Chinese", "tchinese")}) {
            const About about(label);
            choose(label);
            choose(kPortugueseLabel);
            choose(kPortugueseLabel); // a second time changes nothing
            CHECK(launcher.settings.Save());
            const LauncherSettings saved(launcher.settings.file());
            CHECK(saved.Get(kTextLanguageKey) == kPortuguese && saved.Get(kReplacedLanguageKey) == key && GameLanguagePreference(saved) == key);
            choose(label);
            CHECK(launcher.settings.Get(kReplacedLanguageKey).empty() && GameLanguagePreference(launcher.settings) == key);
        }
    }
}

// A made-up game whose one letter page Portuguese knows, and the mod "fonts" with a font that cannot take its letters.
class UnfitFont {
public:
    UnfitFont(const ModPort& port, const char* key) {
        const std::string page(kGlyphPageSize, '\0');
        std::string boot(kBootImageMagic);
        AppendLe(boot, uint64_t(page.size()));
        Write(port.port.Paths(Build(key)).image_dir / "boot.bin", boot + page);
        places_ = {{kLetters, 0, Sha256(page), {56, 7, 0}}};
        localization::UseFontPlacesForTests(&places_);
        ModSource fonts = EmptyMod("fonts", ModType::kResources, {key});
        AddFile(fonts, kLetters, Texture("other letters"), Texture("letters"));
        PutMod(port.mods, fonts);
    }
    ~UnfitFont() { localization::UseFontPlacesForTests(nullptr); }

private:
    std::vector<localization::FontPlace> places_;
};

// How often the log has said so after each step; nothing else may be said about a font.
size_t FontsTold(const ModsLauncher& launcher) {
    const auto count = [&](std::string_view part) {
        size_t found = 0;
        for (size_t at = launcher.log.find(part); at != std::string::npos; at = launcher.log.find(part, at + 1)) ++found;
        return found;
    };
    const size_t told = count("mod Mod fonts: Portuguese (Brazil) does not use its other/font.ftx: ");
    CHECK(count("does not use its") == told);
    return told;
}

void Choose(ModsLauncher& launcher, const char* label) {
    launcher.language_page = true;
    launcher.Frames(3);
    launcher.Press(launcher.LanguageBox(), Input::kMouse);
    launcher.Pick(label, Input::kMouse);
    launcher.Settle();
}

// english fonts on, PT, PT again, French, PT, English, PT, a translation mod, PT, then a new launcher in PT and in English.
std::vector<size_t> FontLogSteps() {
    const MadeUpCorpus finished(true);
    const ModPort port;
    const UnfitFont unfit(port, kEurope100);
    PutMod(port.mods, MadeUpTranslation());
    std::vector<size_t> told;
    {
        ModsLauncher launcher(port);
        const About state("the log", [&] { return launcher.State() + "\n" + launcher.log; });
        launcher.Do("fonts", "Enable", Input::kMouse);
        told.push_back(FontsTold(launcher));
        for (const char* label : {kPortugueseLabel, kPortugueseLabel, "French", kPortugueseLabel, "English", kPortugueseLabel,
                                  "Mod made-up-translation (mod)", kPortugueseLabel}) {
            Choose(launcher, label);
            told.push_back(FontsTold(launcher));
        }
        CHECK(launcher.settings.Save());
    }
    const LauncherSettings saved(port.port.folder() / "user" / "tsr.ini");
    CHECK(saved.Get(kTextLanguageKey) == kPortuguese && saved.Get(kReplacedLanguageKey) == "english");
    for (const char* language : {kPortuguese, "english"}) {
        localization::SetActiveLanguage(language); // as the launcher does when it starts
        LauncherSettings(saved.file()).SaveNow({{kTextLanguageKey, language}, {kReplacedLanguageKey, ""}});
        ModsLauncher again(port);
        told.push_back(FontsTold(again));
    }
    return told;
}

void PortugueseFontLog() {
    const std::vector<size_t> wanted = {0, 1, 1, 1, 2, 2, 3, 3, 4, 1, 0};
    CHECK(FontLogSteps() == wanted);
}

// The Asian edition's two Chinese, each on its own, with archives of its own texts.
void PortugueseFontLogInChinese() {
    constexpr char kAsia[] = "CUSA18093-1.00";
    const MadeUpCorpus finished(true);
    const ModPort port({kAsia});
    for (const auto& file : fs::directory_iterator(port.port.Paths(Build(kAsia)).app0)) {
        if (file.path().extension() == ".CPK") Write(file.path(), Archive(TextEntries("Chinese")));
    }
    const UnfitFont unfit(port, kAsia);
    ModsLauncher launcher(port, kAsia);
    const About state("the log", [&] { return launcher.State() + "\n" + launcher.log; });
    launcher.Do("fonts", "Enable", Input::kMouse);
    std::vector<size_t> told = {FontsTold(launcher)};
    for (const char* label : {"Simplified Chinese", kPortugueseLabel, "Traditional Chinese", kPortugueseLabel, "Simplified Chinese", kPortugueseLabel}) {
        Choose(launcher, label);
        told.push_back(FontsTold(launcher));
    }
    CHECK(told == std::vector<size_t>({0, 0, 1, 1, 2, 2, 3}));
}

// Each defect is seen by the very count it spoils. A step that could not run fails the scenario and proves nothing.
void PortugueseFontLogCounterproofs() {
    struct Sound {
        ~Sound() { ptbr_page_defect = PTBR_PAGE_SOUND; }
    } sound;
    const auto steps = [](PtbrPageDefect defect) {
        const About about("page defect " + std::to_string(int(defect)));
        ptbr_page_defect = defect;
        std::vector<size_t> told = FontLogSteps();
        CHECK(told.size() == 11);
        told.resize(11);
        return told;
    };
    CHECK(steps(PTBR_PAGE_TELLS_ANY_LANGUAGE)[0] == 1);  // told in English
    CHECK(steps(PTBR_PAGE_TELLS_ONLY_AT_THE_END)[1] == 0); // Portuguese chosen after the check says nothing
    const std::vector<size_t> kept = steps(PTBR_PAGE_KEEPS_THE_CHECK);
    CHECK(kept[1] == 1 && kept[4] == 1);
    CHECK(steps(PTBR_PAGE_TELLS_EVERY_FRAME)[2] > 1);
}

// The row names the mod whose font cannot take the letters of Portuguese, only while it is so.
void PortugueseWithoutItsFont() {
    const MadeUpCorpus finished(true);
    const ModPort port;
    const UnfitFont unfit(port, kEurope100);
    PutMod(port.mods, Picture("picture"));
    ModsLauncher launcher(port);
    const About state("the row", [&] { return launcher.State(); });
    const auto told = [&](const char* language) {
        launcher.settings.SaveNow({{kTextLanguageKey, language}});
        launcher.language_page = true;
        launcher.Frames(3);
        launcher.Settle();
        const bool shown = launcher.Shows("is shown in the game's own font: the font of Mod fonts cannot take its letters");
        launcher.language_page = false;
        launcher.Frames(3);
        return shown;
    };
    launcher.Do("picture", "Enable", Input::kMouse);
    CHECK(!told(kPortuguese));
    launcher.Do("fonts", "Enable", Input::kMouse);
    CHECK(told(kPortuguese) && !told("english"));
    launcher.Do("fonts", "Disable", Input::kMouse);
    CHECK(!told(kPortuguese));
}

// What the page says about a mod is in Portuguese to the last word: the next step after an import and the reason of a refusal.
void MessagesInPortuguese(float scale) {
    const MadeUpCorpus finished(true);
    const ModPort port;
    PutLongPage(port);
    const fs::path good = port.port.Source("good", ModFiles(MadeUpTranslation()));
    localization::SetActiveLanguage(kPortuguese);
    trg::SetTranslator(&localization::TranslateLauncherText);
    ModsLauncher launcher(port, kEurope100, scale, kWindowSizes[2]);
    launcher.mods.Import(InstallSource::kFolder, good);
    EndsWithMessage(launcher, "Mod instalado", "Aperte Ativar para us\xC3\xA1-lo.");
    CHECK(!launcher.Shows("Press Enable"));
    launcher.mods.Enable("needs-another");
    launcher.Settle();
    CHECK(launcher.InView("N\xC3\xA3o foi poss\xC3\xADvel ativar Mod needs-another"));
    CHECK(launcher.InView("Ele precisa do mod \"a-mod-that-is-not-installed\", que n\xC3\xA3o est\xC3\xA1 em uso."));
    CHECK(!launcher.Shows("It requires"));
}

// The launcher speaks the language its settings have after a reset, before it is started again.
void ResetLeavesPortuguese() {
    const MadeUpCorpus finished(true);
    const TempFolder temp;
    LauncherSettings settings(temp.path() / "tsr.ini");
    settings.SaveNow({{kTextLanguageKey, kPortuguese}, {kReplacedLanguageKey, "french"}});
    localization::SetActiveLanguage(kPortuguese);
    const std::string english = "Reset all settings";
    CHECK(localization::TranslateLauncherText(english.c_str()) != english);
    ResetSettings(settings);
    CHECK(settings.Get(kTextLanguageKey) == "english" && settings.Get(kReplacedLanguageKey).empty());
    CHECK(localization::TranslateLauncherText(english.c_str()) == english);
}

constexpr Scenario kScenarios[] = {
    {131, "the Mods page", ThePage},
    {132, "installing from a PKG file", ImportPackage},
    {133, "installing from a folder", ImportFolder},
    {134, "enabling, disabling and removing with the mouse", [] { WholeUse(Input::kMouse); }},
    {135, "enabling, disabling and removing with the keyboard", [] { WholeUse(Input::kKeyboard); }},
    {136, "enabling, disabling and removing with a controller", [] { WholeUse(Input::kController); }},
    {137, "layout at 100%", [] { Layout(1.0f); }},
    {138, "layout at 150%", [] { Layout(1.5f); }},
    {139, "layout at 225%", [] { Layout(2.25f); }},
    {204, "layout at 125%", [] { Layout(1.25f); }},
    {205, "a message is brought into view wherever the page is", MessagesInView},
    {206, "what is out of view is noticed", WhatIsOutOfView},
    {140, "compatibility and conflicts shown", States},
    {141, "error messages", Messages},
    {142, "progress, and nothing else meanwhile", Progress},
    {212, "a change ends at any moment", EndsAtAnyMoment},
    {213, "what is taken for a message", [] { WhatIsAMessage(1.0f); }},
    {414, "what is taken for a message at 150%", [] { WhatIsAMessage(1.5f); }},
    {415, "what is taken for a message at 225%", [] { WhatIsAMessage(2.25f); }},
    {214, "progress labels of any length", ProgressLabels},
    {143, "cancelling", Cancelling},
    {144, "confirming a removal", ConfirmRemoval},
    {145, "the choice is kept", Persistence},
    {1331, "another launcher enables and disables mods meanwhile", AnotherLauncherEnables},
    {181, "translations in Text Language", LanguageRow},
    {411, "Portuguese (Brazil) in Text Language at 100%", [] { PortugueseRow(1.0f); }},
    {412, "Portuguese (Brazil) in Text Language at 150%", [] { PortugueseRow(1.5f); }},
    {413, "Portuguese (Brazil) in Text Language at 225%", [] { PortugueseRow(2.25f); }},
    {416, "Portuguese (Brazil) in the place of either Chinese", PortugueseOverBothChinese},
    {417, "a mod with the font Portuguese (Brazil) needs", PortugueseWithoutItsFont},
    {941, "messages of the Mods page in Portuguese at 100%", [] { MessagesInPortuguese(1.0f); }},
    {942, "messages of the Mods page in Portuguese at 150%", [] { MessagesInPortuguese(1.5f); }},
    {943, "messages of the Mods page in Portuguese at 225%", [] { MessagesInPortuguese(2.25f); }},
    {418, "Reset all settings leaves Portuguese (Brazil)", ResetLeavesPortuguese},
    {964, "the log of a font Portuguese (Brazil) cannot use, language by language and after a restart", PortugueseFontLog},
    {965, "the same in Simplified and Traditional Chinese", PortugueseFontLogInChinese},
    {966, "counterproof: each defect of that log is seen", PortugueseFontLogCounterproofs},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("mods ui", argc, argv); }
