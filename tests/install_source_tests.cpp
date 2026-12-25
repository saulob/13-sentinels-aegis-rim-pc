// Issue 12: choosing what to install. TRG's launcher and the real buttons, menu and folder chooser run on simulated mouse,
// keyboard and controller input; the frames are never shown and no dialog opens.
#include "install_fixture.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <optional>
#include <set>
#include <thread>

#ifdef _WIN32
#include <shobjidl.h>
#endif

#include <imgui.h>
#include <imgui_internal.h>

#include "file_browser.h"
#include "folder_dialog.h"
#include "game_install_ui.h"
#include "install_source.h"
#include "launcher_quit.h"
#include "package_browser.h"

using namespace fixture;
using namespace tsr;

namespace {

constexpr PackageKind kBase = PackageKind::kBase, kUpdate = PackageKind::kUpdate;
constexpr InstallSource kPackage = InstallSource::kPackage, kFolder = InstallSource::kFolder;
constexpr InstallSource kSources[] = {kPackage, kFolder};
constexpr PackageKind kKinds[] = {kBase, kUpdate};

enum class Input { kMouse, kKeyboard, kController };
constexpr Input kInputs[] = {Input::kMouse, Input::kKeyboard, Input::kController};

ImGuiKey Confirm(Input input) { return input == Input::kController ? ImGuiKey_GamepadFaceDown : ImGuiKey_Enter; }
ImGuiKey Cancel(Input input) { return input == Input::kController ? ImGuiKey_GamepadFaceRight : ImGuiKey_Escape; }
ImGuiKey Down(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadDown : ImGuiKey_DownArrow; }
ImGuiKey Right(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadRight : ImGuiKey_RightArrow; }
ImGuiKey Up(Input input) { return input == Input::kController ? ImGuiKey_GamepadDpadUp : ImGuiKey_UpArrow; }

class Environment {
public:
    Environment(const char* name, const std::optional<std::string>& value) : name_(name) {
        if (const char* old = std::getenv(name)) {
            saved_ = old;
        }
        Set(value);
    }
    ~Environment() { Set(saved_); }
    Environment(const Environment&) = delete;
    Environment& operator=(const Environment&) = delete;

private:
    void Set(const std::optional<std::string>& value) {
#ifdef _WIN32
        _putenv_s(name_, value ? value->c_str() : "");
#else
        if (value) {
            setenv(name_, value->c_str(), 1);
        } else {
            unsetenv(name_);
        }
#endif
    }

    const char* name_;
    std::optional<std::string> saved_;
};

// A button of the page as it was last drawn. `named` is the ID its expected label gives.
struct Control {
    ImGuiID id = 0, named = 0;
    ImVec2 min, max;
    ImVec2 Center() const { return {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f}; }
};

// The Play page's installation rows and the launcher's frame loop around them, as in launcher.cpp.
class TestLauncher {
public:
    explicit TestLauncher(bool game_ready = false, float scale = 1.0f, ImVec2 logical_size = {1280, 720})
        : ready(game_ready), scale_(scale), context_(ImGui::CreateContext()) {
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_HasGamepad;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
        io.DisplaySize = ImVec2(logical_size.x * scale, logical_size.y * scale);
        ImGui::GetStyle().FontScaleDpi = scale;
        fonts_ = trg::LoadSystemFonts(trg::layout::kTextBody);

        trg::LauncherConfig config;
        config.settings = &settings_;
        config.theme = theme;
        config.fonts = fonts_;
        trg::Page page;
        page.name = "Play";
        page.blurb = "Install the game or its update, and start it.";
        page.draw = [this](trg::Ui& ui) { DrawPage(ui); };
        config.pages.push_back(std::move(page));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(3);
    }
    ~TestLauncher() {
        launcher_.reset();
        for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) {
            texture->SetTexID(ImTextureID_Invalid);
            texture->SetStatus(ImTextureStatus_Destroyed);
        }
        ImGui::DestroyContext(context_);
    }
    TestLauncher(const TestLauncher&) = delete;
    TestLauncher& operator=(const TestLauncher&) = delete;

    void Frames(int count = 1) {
        for (int i = 0; i < count; ++i) {
            ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            const trg::Result result = launcher_->Frame();
            if (std::optional<fs::path> path = browser.Draw(fonts_.regular, fonts_.size, theme)) {
                picked = std::move(path);
            }
            plays += result == trg::Result::kPlay;
            quits += result == trg::Result::kQuit && LauncherQuitAllowed(ImGui::IsKeyPressed(ImGuiKey_Escape, false));
            ImGui::Render();
            for (ImTextureData* texture : ImGui::GetPlatformIO().Textures) {
                const bool destroy = texture->Status == ImTextureStatus_WantDestroy;
                texture->SetTexID(destroy ? ImTextureID_Invalid : ImTextureID(1));
                texture->SetStatus(destroy ? ImTextureStatus_Destroyed : ImTextureStatus_OK);
            }
        }
    }

    void Key(ImGuiKey key, int held = 1) {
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

    ImGuiID Focused() const { return context_->NavId; }
    const Control& ButtonOf(PackageKind kind) const { return kind == kUpdate ? update_ : game_; }

    void FocusOn(PackageKind kind) {
        focus_ = kind;
        Frames(3);
        CHECK(Focused() == ButtonOf(kind).id);
    }
    void OpenMenu(PackageKind kind, Input input) {
        if (input == Input::kMouse) {
            Click(ButtonOf(kind).Center());
        } else {
            FocusOn(kind);
            Key(Confirm(input), 3);
        }
    }

    ImGuiWindow* Popup() const {
        const ImVector<ImGuiPopupData>& open = context_->OpenPopupStack;
        return open.Size == 1 ? open[0].Window : nullptr;
    }
    ImGuiWindow& Opened() const {
        ImGuiWindow* window = Popup();
        if (!window) {
            throw std::runtime_error("nothing is open");
        }
        return *window;
    }
    ImGuiWindow& Child(std::string_view name) const {
        for (ImGuiWindow* window : context_->Windows) {
            if (window->Active && std::string_view(window->Name).find(name) != std::string_view::npos) {
                return *window;
            }
        }
        throw std::runtime_error("no window " + std::string(name));
    }

    ImGuiID SourceRow(InstallSource source) const { return Opened().GetID(InstallSourceLabel(source)); }

    // Moves the mouse along a line; the first and the last point where it is over the control.
    std::optional<ImRect> Find(ImGuiID id, ImVec2 from, ImVec2 to) {
        const float length = std::max(std::abs(to.x - from.x), std::abs(to.y - from.y));
        const int steps = static_cast<int>(length / (3.0f * scale_)) + 1;
        std::optional<ImRect> found;
        for (int i = 0; i <= steps; ++i) {
            const float part = static_cast<float>(i) / static_cast<float>(steps);
            const ImVec2 at(from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part);
            MoveMouse(at);
            if (context_->HoveredId == id) {
                found = ImRect(found ? found->Min : at, at);
            }
        }
        return found;
    }
    std::optional<ImRect> FindRow(ImGuiWindow& window, ImGuiID id) {
        const float x = window.Pos.x + window.Size.x * 0.4f;
        return Find(id, {x, window.Pos.y + 1}, {x, window.Pos.y + window.Size.y - 1});
    }
    std::optional<ImRect> FindChooserButton(const char* label) {
        ImGuiWindow &chooser = Opened(), &files = Child("/files_");
        const ImGuiStyle& style = ImGui::GetStyle();
        const float y = files.Pos.y + files.Size.y + style.ItemSpacing.y + style.FramePadding.y + fonts_.size * scale_ * 0.5f;
        return Find(chooser.GetID(label), {chooser.Pos.x + 1, y}, {chooser.Pos.x + chooser.Size.x - 1, y});
    }

    void ClickOn(const std::optional<ImRect>& control) {
        CHECK(control.has_value());
        if (control) {
            Click(control->GetCenter());
        }
    }
    // Down until one of these has the focus. ImGui's popups go on from the top, so a control met twice ends the walk.
    bool WalkTo(std::initializer_list<ImGuiID> wanted, Input input) {
        const auto there = [&] { return std::find(wanted.begin(), wanted.end(), Focused()) != wanted.end(); };
        for (std::set<ImGuiID> met; !there() && met.insert(Focused()).second;) {
            Key(Down(input));
        }
        return there();
    }
    bool Reach(ImGuiID id, Input input) {
        ImGui::SetNavCursorVisible(true);
        return WalkTo({id}, input);
    }
    ImGuiID ChooserButton(const char* label) const { return Opened().GetID(label); }
    // The button is beside Cancel, below the lists: Down may meet either one first.
    bool ReachSelectThisFolder(Input input) {
        ImGui::SetNavCursorVisible(true);
        const ImGuiID button = ChooserButton("Select this folder"), beside = ChooserButton("Cancel");
        if (WalkTo({button, beside}, input) && Focused() == beside) {
            Key(Right(input));
        }
        return Focused() == button;
    }

    void Pick(InstallSource source, Input input) {
        const ImGuiID row = SourceRow(source);
        if (input == Input::kMouse) {
            ClickOn(FindRow(Opened(), row));
            return;
        }
        CHECK(Reach(row, input));
        Key(Confirm(input), 3);
    }

    void OpenBrowser(const fs::path& program, InstallSource source, PackageKind kind) {
        picked.reset();
        browser.Open(program, source, kind);
        Frames(4);
    }
    ImGuiID EntryId(const fs::path& folder, const std::string& name) {
        const FolderListing listing = ListFolder(folder, browser.source() == kFolder ? "" : ".pkg", false);
        for (size_t i = 0; i < listing.entries.size(); ++i) {
            const FolderEntry& entry = listing.entries[i];
            if (entry.name == name) {
                return ImHashStr((name + (entry.directory ? "/" : "")).c_str(), 0, Child("/files_").GetID(static_cast<int>(i)));
            }
        }
        throw std::runtime_error("not listed: " + name);
    }
    ImGuiID PlaceId(const fs::path& program, const fs::path& path) const {
        std::vector<Place> places = StandardPlaces(program);
        const std::vector<Place> drives = DrivePlaces();
        places.insert(places.end(), drives.begin(), drives.end());
        for (size_t i = 0; i < places.size(); ++i) {
            if (places[i].path == path) {
                return ImHashStr(places[i].label.c_str(), 0, Child("/places_").GetID(static_cast<int>(i)));
            }
        }
        throw std::runtime_error("not a place: " + Utf8(path));
    }
    // Where the chooser puts the focus in a folder: on its first subfolder, or on the button when it has none.
    ImGuiID StartOf(const fs::path& folder) {
        const FolderListing listing = ListFolder(folder, "", false);
        return !listing.entries.empty() && listing.entries[0].directory ? EntryId(folder, listing.entries[0].name)
                                                                        : ChooserButton("Select this folder");
    }
    void ChooseEntry(const fs::path& folder, const std::string& name, Input input) {
        const ImGuiID row = EntryId(folder, name);
        if (input == Input::kMouse) {
            ClickOn(FindRow(Child("/files_"), row));
        } else {
            CHECK(Reach(row, input));
            Key(Confirm(input));
        }
        Frames(2);
    }
    void GoUp(Input input) {
        if (input == Input::kMouse) {
            ClickOn(FindRow(Child("/files_"), Child("/files_").GetID("../  (parent folder)")));
        } else {
            CHECK(Reach(ChooserButton("Up"), input));
            Key(Confirm(input));
        }
        Frames(2);
    }
    void SelectThisFolder(Input input) {
        if (input == Input::kMouse) {
            ClickOn(FindChooserButton("Select this folder"));
            return;
        }
        CHECK(ReachSelectThisFolder(input));
        Key(Confirm(input));
    }

    const trg::Theme theme = trg::Theme::Midnight();
    bool ready = false;
    float push_down = 0.0f; // logical pixels above the page's rows
    InstallActivity activity;
    trg::Task task;
    PackageBrowser browser;

    std::vector<InstallRequest> requests;
    std::vector<std::string> refusals;
    std::optional<fs::path> picked;
    bool shows_progress = false;
    float widest_label = 0.0f;
    int plays = 0, quits = 0;

private:
    void DrawPage(trg::Ui& ui) {
        ui.Spacer(push_down);
        ui.StatusCard(ready ? trg::Status::kReady : trg::Status::kAttention, "Game files", "Made-up game files");
        ui.Row("Game files");
        for (const InstallSource source : kSources) {
            widest_label = std::max(widest_label, ImGui::CalcTextSize(InstallSourceLabel(source)).x);
        }
        shows_progress = ui.TaskProgress(task);
        if (!shows_progress) {
            const ImGuiID named = Named(kBase, ready ? "Reinstall game..." : "Install game...");
            Asked(InstallGameButton(ui, ready, [this] { return Allowed(); }));
            game_ = Drawn(named);
        }
        ui.EndRows();
        ui.Help("The game files stay on this computer.");
        if (ready) {
            ui.Row("Update", "Installs a game update over the base game.");
            const ImGuiID named = Named(kUpdate, "Install update...");
            Asked(InstallUpdateButton(task.running(), [this] { return Allowed(); }));
            update_ = Drawn(named);
            ui.EndRows();
        }
        ui.Toggle("Show this launcher", "Opens before the game.", "launcher", true);
        ui.EndRows();
    }
    ImGuiID Named(PackageKind kind, const char* label) {
        if (focus_ == kind) {
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
            focus_.reset();
        }
        return ImGui::GetID(label);
    }
    static Control Drawn(ImGuiID named) { return {ImGui::GetItemID(), named, ImGui::GetItemRectMin(), ImGui::GetItemRectMax()}; }
    void Asked(const std::optional<InstallRequest>& request) {
        if (request) {
            requests.push_back(*request);
        }
    }
    bool Allowed() {
        InstallActivity now = activity;
        now.installing |= task.running();
        now.choosing |= browser.active();
        const char* reason = InstallBlockedReason(now);
        if (reason) {
            refusals.push_back(reason);
            launcher_->SetStatus(reason);
        }
        return !reason;
    }

    float scale_;
    ImGuiContext* context_;
    trg::MemorySettings settings_;
    trg::Fonts fonts_;
    std::unique_ptr<trg::Launcher> launcher_;
    std::optional<PackageKind> focus_;
    Control game_, update_;
};

bool Untouched(const TestLauncher& launcher) {
    return launcher.requests.empty() && !launcher.Popup() && !launcher.task.running() && launcher.plays == 0 && launcher.quits == 0;
}

trg::Task::State Finish(TestLauncher& launcher) {
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (launcher.task.running()) {
        if (std::chrono::steady_clock::now() > limit) {
            throw std::runtime_error("the installation did not end");
        }
        launcher.Frames();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const trg::Task::State state = launcher.task.Finish();
    launcher.Frames(2);
    return state;
}

// --------------------------------------------------------- the source menu ---

void SourceMenu() {
    std::set<std::string> texts;
    for (const InstallSource source : kSources) {
        texts.insert(InstallSourceLabel(source));
        for (const PackageKind kind : kKinds) {
            texts.insert(InstallSourceTitle(source, kind));
        }
    }
    CHECK(texts.size() == 6);
    CHECK(texts.contains("From PKG file..."));
    CHECK(texts.contains("From extracted folder..."));

    TestLauncher launcher(true);
    CHECK(Untouched(launcher));
    for (const Input input : kInputs) {
        std::set<ImGuiID> menus;
        for (const PackageKind kind : kKinds) {
            launcher.OpenMenu(kind, input);
            menus.insert(launcher.Opened().PopupId);
            CHECK(launcher.Focused() == launcher.SourceRow(kPackage));
            const std::optional<ImRect> package = launcher.FindRow(launcher.Opened(), launcher.SourceRow(kPackage));
            const std::optional<ImRect> folder = launcher.FindRow(launcher.Opened(), launcher.SourceRow(kFolder));
            CHECK(package && folder && package->Max.y < folder->Min.y);
            CHECK(launcher.requests.empty());
            launcher.Key(ImGuiKey_Escape);
            CHECK(Untouched(launcher));
        }
        CHECK(menus.size() == 2);
    }

    launcher.FocusOn(kBase);
    launcher.Key(ImGuiKey_Tab);
    CHECK(launcher.Focused() == launcher.ButtonOf(kUpdate).id);
    launcher.FocusOn(kBase);
    launcher.Key(ImGuiKey_GamepadDpadDown);
    CHECK(launcher.Focused() == launcher.ButtonOf(kUpdate).id);
}

void ChooseEverywhere(InstallSource source) {
    for (const Input input : kInputs) {
        for (const PackageKind kind : kKinds) {
            TestLauncher launcher(true);
            launcher.OpenMenu(kind, input);
            launcher.Pick(source, input);
            CHECK(launcher.requests.size() == 1);
            CHECK(!launcher.requests.empty() && launcher.requests[0].source == source && launcher.requests[0].kind == kind);
            CHECK(!launcher.Popup());
            CHECK(launcher.plays == 0 && launcher.quits == 0);
        }
    }
}
void PackageChoice() { ChooseEverywhere(kPackage); }
void FolderChoice() { ChooseEverywhere(kFolder); }

// ------------------------------------------- from the button to the installed game ---

fs::path SourceOf(const Port& port, InstallSource source, const Files& files) {
    if (source == kFolder) {
        return port.Source(PathFromUtf8("meu jogo extraído"), files);
    }
    const fs::path package = port.temp() / "player" / "package.pkg";
    Write(package, FakePackage(files));
    return package;
}

InstallResult InstallThrough(TestLauncher& launcher, const Port& port, PackageKind kind, InstallSource source, const fs::path& path,
                             Input input) {
    launcher.requests.clear();
    launcher.OpenMenu(kind, input);
    launcher.Pick(source, input);
    const InstallRequest request = launcher.requests.at(0);

    std::string shown;
    SourceChoosers choosers;
    choosers.file = [&](const std::string& title, const std::vector<trg::FileFilter>& filters) {
        CHECK(source == kPackage);
        CHECK(filters.size() == 1 && filters[0].patterns == "*.pkg");
        shown = title;
        return Utf8(path);
    };
    choosers.folder = [&](const std::string& title) {
        CHECK(source == kFolder);
        shown = title;
        return Utf8(path);
    };
    const std::string picked = ChooseInstallSource(request.source, request.kind, choosers);
    CHECK(picked == Utf8(path));
    CHECK(shown == InstallSourceTitle(source, kind));

    const auto outcome = std::make_shared<InstallResult>();
    InstallHooks hooks;
    hooks.replace_active = launcher.ready;
    hooks.build_image = MakeImage;
    CHECK(StartInstallTask(launcher.task, request, PathFromUtf8(picked), port.roots(), hooks, outcome, All()));
    CHECK(Finish(launcher) == (outcome->ok() ? trg::Task::State::kDone : trg::Task::State::kFailed));
    CHECK(outcome->source == source);
    CHECK(launcher.plays == 0 && launcher.quits == 0);
    CHECK(port.UserFilesIntact());
    CHECK(port.Clean());
    return *outcome;
}

void InstallTheGame() {
    const GameBuild& base = Build("CUSA19610-1.00");
    const Files files = CompleteGame(base);
    for (const auto& [source, input] : {std::pair(kFolder, Input::kKeyboard), std::pair(kPackage, Input::kMouse)}) {
        const Port port;
        const fs::path path = SourceOf(port, source, files);
        const Snapshot original = Take(path.parent_path());
        TestLauncher launcher;
        CHECK(launcher.ButtonOf(kBase).id == launcher.ButtonOf(kBase).named);
        CHECK(Expect(InstallThrough(launcher, port, kBase, source, path, input), InstallStatus::kInstalled));
        CHECK(port.Holds(base, files));
        CHECK(port.Active() == BuildKey(base));
        CHECK(Take(path.parent_path()) == original);
    }
}

void ReinstallTheGame() {
    const GameBuild& base = Build("CUSA19620-1.00");
    const Files old = Overlay(CompleteGame(base), {{"sce_sys/icon0.png", "an older icon"}}), files = CompleteGame(base);
    for (const auto& [source, input] : {std::pair(kFolder, Input::kController), std::pair(kPackage, Input::kKeyboard)}) {
        const Port port;
        CHECK(Expect(port.Install(port.Source("old", old), kBase), InstallStatus::kInstalled));
        CHECK(port.Holds(base, old));
        TestLauncher launcher(true);
        CHECK(launcher.ButtonOf(kBase).id == launcher.ButtonOf(kBase).named);
        CHECK(Expect(InstallThrough(launcher, port, kBase, source, SourceOf(port, source, files), input), InstallStatus::kInstalled));
        CHECK(port.Holds(base, files));
    }
}

void InstallTheUpdate() {
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    for (const auto& [source, input] : {std::pair(kFolder, Input::kMouse), std::pair(kPackage, Input::kController)}) {
        const Port port;
        CHECK(Expect(port.Install(port.Source("base", CompleteGame(base)), kBase), InstallStatus::kInstalled));
        TestLauncher launcher(true);
        CHECK(launcher.ButtonOf(kUpdate).id == launcher.ButtonOf(kUpdate).named);
        // The base game is not an update, whatever the button and the source.
        CHECK(Expect(InstallThrough(launcher, port, kUpdate, source, SourceOf(port, source, CompleteGame(base)), input),
                     InstallStatus::kExpectedUpdatePackage));
        CHECK(port.Active() == BuildKey(base));
        Remove(port.temp() / "player");
        CHECK(Expect(InstallThrough(launcher, port, kUpdate, source, SourceOf(port, source, UpdateAlone(update)), input),
                     InstallStatus::kInstalled));
        CHECK(port.Holds(update, CompleteGame(update)));
        CHECK(port.Holds(base, CompleteGame(base)));
        CHECK(port.Active() == BuildKey(update));
    }
}

// ------------------------------------------------------------------ cancelling ---

void CancelTheMenu() {
    TestLauncher launcher(true);
    const auto usable = [&](PackageKind kind) {
        launcher.OpenMenu(kind, Input::kKeyboard);
        CHECK(launcher.Popup());
        launcher.Key(ImGuiKey_Escape);
        CHECK(Untouched(launcher));
    };
    for (const PackageKind kind : kKinds) {
        for (const Input input : kInputs) {
            for (const Input way : {Input::kKeyboard, Input::kController}) {
                launcher.OpenMenu(kind, input);
                CHECK(launcher.Popup());
                launcher.Key(Cancel(way), 3);
                CHECK(Untouched(launcher));
                CHECK(launcher.Focused() == launcher.ButtonOf(kind).id);
            }
        }
        launcher.OpenMenu(kind, Input::kMouse);
        CHECK(launcher.Popup());
        launcher.Click({20, 20});
        CHECK(Untouched(launcher));
        usable(kind);

        launcher.OpenMenu(kind, Input::kMouse);
        CHECK(launcher.Popup());
        launcher.Click(launcher.ButtonOf(kind).Center());
        CHECK(Untouched(launcher));
        usable(kind);

        // Start plays the game from the page, never from the open menu.
        launcher.OpenMenu(kind, Input::kController);
        launcher.Key(ImGuiKey_GamepadStart);
        CHECK(launcher.Popup() && launcher.plays == 0);
        launcher.Key(ImGuiKey_Escape);
        CHECK(Untouched(launcher));
    }
    launcher.Key(ImGuiKey_GamepadStart);
    CHECK(launcher.plays == 1);
}

void CancelTheChooser() {
    const Port port;
    const Files before = port.GameFiles();
    const fs::path started = fs::current_path();
    for (const InstallSource source : kSources) {
        for (const PackageKind kind : kKinds) {
            int asked = 0;
            const auto cancelled = [&] {
                ++asked;
                fs::current_path(port.temp());
                return std::string();
            };
            SourceChoosers choosers;
            choosers.file = [&](const std::string&, const std::vector<trg::FileFilter>&) { return cancelled(); };
            choosers.folder = [&](const std::string&) { return cancelled(); };
            CHECK(ChooseInstallSource(source, kind, choosers).empty());
            CHECK(asked == 1);
            CHECK(fs::current_path() == started);
            CHECK(ChooseInstallSource(source, kind, {}).empty());
        }
    }

    const Environment home("HOME", Utf8(port.temp()));
    for (const InstallSource source : kSources) {
        TestLauncher launcher(true);
        for (const Input way : kInputs) {
            launcher.OpenBrowser(port.folder(), source, kUpdate);
            CHECK(launcher.browser.active() && launcher.Popup());
            if (way == Input::kMouse) {
                launcher.ClickOn(launcher.FindChooserButton("Cancel"));
            } else {
                launcher.Key(Cancel(way), 3);
            }
            CHECK(!launcher.browser.active());
            CHECK(!launcher.picked);
            CHECK(Untouched(launcher));
        }
    }
    CHECK(port.GameFiles() == before);
    CHECK(port.UserFilesIntact());
}

// ------------------------------------------------------- one installation at a time ---

void OneInstallAtATime() {
    std::set<std::string> reasons;
    for (int state = 0; state < 16; ++state) {
        const InstallActivity activity{(state & 1) != 0, (state & 2) != 0, (state & 4) != 0, (state & 8) != 0};
        const char* reason = InstallBlockedReason(activity);
        CHECK((reason == nullptr) == (state == 0));
        if (reason) {
            reasons.insert(reason);
        }
    }
    CHECK(reasons.size() == 4);

    const Port port;
    const GameBuild& base = Build("CUSA19610-1.00");
    const fs::path source = port.Source("game", CompleteGame(base));
    std::atomic<bool> preparing{false}, release{false};
    InstallHooks hooks;
    hooks.build_image = [&](const fs::path& app0, const fs::path& image) {
        preparing = true;
        while (!release) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return MakeImage(app0, image);
    };
    const auto outcome = std::make_shared<InstallResult>(), second = std::make_shared<InstallResult>();
    second->detail = "never started";

    TestLauncher launcher(true);
    struct ReleaseAtExit { // before the launcher, whose task waits for it
        std::atomic<bool>& release;
        ~ReleaseAtExit() { release = true; }
    } const release_at_exit{release};

    launcher.activity.changing_files = true;
    for (const PackageKind kind : kKinds) {
        for (const Input input : kInputs) {
            launcher.refusals.clear();
            launcher.OpenMenu(kind, input);
            CHECK(launcher.refusals == std::vector<std::string>{InstallBlockedReason(launcher.activity)});
            CHECK(Untouched(launcher));
        }
    }
    launcher.activity = {};

    CHECK(StartInstallTask(launcher.task, {kFolder, kBase}, source, port.roots(), hooks, outcome, All()));
    while (!preparing && launcher.task.running()) {
        launcher.Frames();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    launcher.Frames(2);
    CHECK(preparing);
    CHECK(launcher.shows_progress);
    CHECK(launcher.task.label() == "Preparing game...");
    CHECK(!StartInstallTask(launcher.task, {kFolder, kBase}, source, port.roots(), hooks, second, All()));
    launcher.refusals.clear();
    launcher.Click(launcher.ButtonOf(kUpdate).Center());
    CHECK(launcher.requests.empty() && !launcher.Popup() && launcher.refusals.empty());

    release = true;
    CHECK(Finish(launcher) == trg::Task::State::kDone);
    CHECK(Expect(*outcome, InstallStatus::kInstalled));
    CHECK(second->detail == "never started" && second->files == 0);
    CHECK(port.Holds(base, CompleteGame(base)));
    CHECK(!launcher.shows_progress);
    launcher.OpenMenu(kBase, Input::kMouse);
    CHECK(launcher.Popup());
}

void PinnedRun() {
    const Port port;
    const GameBuild &base = Build("CUSA19610-1.00"), &update = Build("CUSA19610-1.02");
    CHECK(Expect(port.Install(port.Source("base", CompleteGame(base)), kBase), InstallStatus::kInstalled));
    CHECK(Expect(port.Install(port.Source("update", UpdateAlone(update)), kUpdate), InstallStatus::kInstalled));
    CHECK(port.Active() == BuildKey(update));
    const Files installed = port.GameFiles();
    {
        const Environment pin(kPinnedBuildVariable, BuildKey(base));
        const PinnedBuild pinned = PinnedBuildFromEnvironment(port.roots());
        CHECK(pinned.set && pinned.error.empty());
        CHECK(pinned.build && BuildKey(*pinned.build) == BuildKey(base));
        CHECK(port.Active() == BuildKey(update));

        TestLauncher launcher(true);
        launcher.activity.build_pinned = pinned.set;
        for (const PackageKind kind : kKinds) {
            for (const Input input : kInputs) {
                launcher.OpenMenu(kind, input);
                CHECK(Untouched(launcher));
            }
        }
        CHECK(launcher.refusals.size() == 6);
        CHECK(std::set<std::string>(launcher.refusals.begin(), launcher.refusals.end()).size() == 1);
        CHECK(launcher.refusals.at(0).find("pinned") != std::string::npos);
    }
    for (const char* key : {"CUSA19620-1.00", "CUSA00000-1.00"}) {
        const Environment pin(kPinnedBuildVariable, key);
        const PinnedBuild pinned = PinnedBuildFromEnvironment(port.roots());
        CHECK(pinned.set && !pinned.build && !pinned.error.empty());
    }
    const Environment unpinned(kPinnedBuildVariable, std::nullopt);
    CHECK(!PinnedBuildFromEnvironment(port.roots()).set);
    CHECK(port.GameFiles() == installed);
}

// ------------------------------------------------------------------ the choosers ---

void DesktopChoosers() {
    const auto has = [] { return true; };
    const auto none = [] { return false; };
    CHECK(!UseOwnChooser("", has));
    CHECK(UseOwnChooser("", none));
    for (const auto& desktop : {std::function<bool()>(has), std::function<bool()>(none)}) {
        CHECK(UseOwnChooser("builtin", desktop));
        CHECK(!UseOwnChooser("native", desktop));
    }
    const std::pair<const char*, std::string_view> preferences[] = {
        {"builtin", "builtin"}, {"BuiltIn", "builtin"}, {"native", "native"}, {"another", ""}, {"", ""}};
    for (const auto& [value, preference] : preferences) {
        const Environment chooser("TSR_FILE_CHOOSER", value);
        CHECK(FileChooserPreference() == preference);
    }

#ifdef _WIN32
    CHECK(DesktopHasChooser());
    Skip("zenity and kdialog are the Linux desktop's choosers; the Windows dialog is never opened by a test");
#else
    const TempFolder temp;
    const fs::path programs = temp.path() / "bin", log = temp.path() / "call", answer = temp.path() / "meus jogos" / "十三機兵 防衛圏";
    fs::create_directories(programs);
    const Environment path("PATH", Utf8(programs)), log_variable("TSR_TEST_LOG", Utf8(log)), answer_variable("TSR_TEST_ANSWER", Utf8(answer));
    const Environment preference("TSR_FILE_CHOOSER", std::nullopt);
    const auto program = [&](const std::string& name, int code) {
        const std::string text = "#!/bin/sh\n"
                                 "printf '%s\\n' \"" + name + "\" \"$@\" >> \"$TSR_TEST_LOG\"\n" +
                                 (code ? "" : "printf '%s\\n' \"$TSR_TEST_ANSWER\"\n") + "exit " + std::to_string(code) + "\n";
        Write(programs / name, text);
        fs::permissions(programs / name, fs::perms::owner_all);
    };
    SourceChoosers choosers;
    choosers.file = [](const std::string& title, const std::vector<trg::FileFilter>& filters) { return trg::BrowseForFile(title, filters); };
    choosers.folder = [](const std::string& title) { return trg::BrowseForFolder(title); };
    const auto choose = [&](InstallSource source) {
        Remove(log);
        return ChooseInstallSource(source, kBase, choosers);
    };
    const auto logged = [&](const std::string& text) { return Read(log).find(text) != std::string::npos; };
    const std::string title = InstallSourceTitle(kFolder, kBase);

    CHECK(!DesktopHasChooser());
    CHECK(UseOwnChooser(FileChooserPreference(), DesktopHasChooser));
    CHECK(choose(kFolder).empty());

    program("kdialog", 0);
    CHECK(!UseOwnChooser(FileChooserPreference(), DesktopHasChooser));
    CHECK(choose(kFolder) == Utf8(answer));
    CHECK(logged("kdialog\n") && logged("--getexistingdirectory\n") && logged(title + "\n"));
    CHECK(choose(kPackage) == Utf8(answer));
    CHECK(logged("--getopenfilename\n") && logged("*.pkg"));

    program("zenity", 0);
    CHECK(choose(kFolder) == Utf8(answer));
    CHECK(logged("zenity\n") && logged("--directory\n") && logged("--title=" + title + "\n") && !logged("kdialog\n"));
    CHECK(choose(kPackage) == Utf8(answer));
    CHECK(logged("*.pkg") && !logged("--directory\n"));

    program("zenity", 1);
    CHECK(choose(kFolder).empty());
    CHECK(logged("zenity\n") && !logged("kdialog\n"));
#endif
}

void ChooseTheOpenFolder() {
    const Port port;
    const GameBuild& base = Build("CUSA10602-1.00");
    const std::string games = "Jogos extraídos", name = "十三機兵 防衛圏";
    const fs::path home = port.temp() / "home folder", shelf = home / PathFromUtf8(games), game = shelf / PathFromUtf8(name);
    WriteTree(game, CompleteGame(base));
    fs::create_directories(home / "Another folder");
    Write(home / "notes.txt", "a file");
    const Environment home_variable("HOME", Utf8(home));

    for (const Input input : kInputs) {
        for (const PackageKind kind : kKinds) {
            TestLauncher launcher;
            launcher.OpenBrowser(port.folder(), kFolder, kind);
            CHECK(std::string_view(launcher.Opened().Name) == InstallSourceTitle(kFolder, kind));
            CHECK(launcher.Focused() == launcher.EntryId(home, "Another folder"));
            launcher.ChooseEntry(home, games, input);
            CHECK(launcher.browser.active() && !launcher.picked);
            launcher.ChooseEntry(shelf, name, input);
            CHECK(launcher.browser.active() && !launcher.picked);
            launcher.SelectThisFolder(input);
            CHECK(!launcher.browser.active());
            CHECK(launcher.picked && Utf8(*launcher.picked) == Utf8(fs::weakly_canonical(game)));
            CHECK(launcher.browser.source() == kFolder && launcher.browser.kind() == kind);
            CHECK(Untouched(launcher));

            // It opens again where it was.
            launcher.OpenBrowser(port.folder(), kFolder, kind);
            launcher.ChooseEntry(game, "sce_module", input);
            launcher.SelectThisFolder(input);
            CHECK(launcher.picked && Utf8(*launcher.picked) == Utf8(fs::weakly_canonical(game / "sce_module")));
        }
    }

    TestLauncher launcher;
    launcher.OpenBrowser(port.folder(), kFolder, kBase);
    launcher.ChooseEntry(home, games, Input::kMouse);
    launcher.ClickOn(launcher.FindRow(launcher.Child("/files_"), launcher.Child("/files_").GetID("../  (parent folder)")));
    launcher.Frames(2);
    CHECK(launcher.Focused() == launcher.EntryId(home, "Another folder"));
    launcher.ChooseEntry(home, games, Input::kMouse);
    launcher.ChooseEntry(shelf, name, Input::kMouse);
    launcher.SelectThisFolder(Input::kMouse);
    const auto outcome = std::make_shared<InstallResult>();
    InstallHooks hooks;
    hooks.build_image = MakeImage;
    CHECK(StartInstallTask(launcher.task, {launcher.browser.source(), launcher.browser.kind()}, launcher.picked.value(), port.roots(), hooks,
                           outcome, All()));
    CHECK(Finish(launcher) == trg::Task::State::kDone);
    CHECK(Expect(*outcome, InstallStatus::kInstalled));
    CHECK(port.Holds(base, CompleteGame(base)));
}

void ChooseThePackage() {
    const TempFolder temp;
    const fs::path downloads = temp.path() / "Downloads";
    Write(downloads / "update.pkg", "a package");
    Write(downloads / "readme.txt", "not a package");
    const Environment home("HOME", Utf8(temp.path()));
    for (const Input input : kInputs) {
        TestLauncher launcher(true);
        launcher.OpenBrowser(temp.path(), kPackage, kUpdate);
        launcher.ChooseEntry(downloads, "update.pkg", input);
        CHECK(!launcher.browser.active());
        CHECK(launcher.picked && Utf8(*launcher.picked) == Utf8(fs::weakly_canonical(downloads / "update.pkg")));
        CHECK(launcher.browser.source() == kPackage && launcher.browser.kind() == kUpdate);
        CHECK(Untouched(launcher));
    }
}

// ---------------------------------------------------------------------- layout ---

constexpr float kScales[] = {1.0f, 1.5f, 2.25f};
constexpr ImVec2 kWindowSizes[] = {{1280, 720}, {900, 560}, {853, 440}};

bool Shows(const ImGuiWindow& window, const ImVec4& color) {
    const ImU32 wanted = trg::Col(color);
    return std::any_of(window.DrawList->VtxBuffer.begin(), window.DrawList->VtxBuffer.end(),
                       [&](const ImDrawVert& vertex) { return vertex.col == wanted; });
}

bool Inside(const ImRect& box) {
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    return box.Min.x >= 0 && box.Min.y >= 0 && box.Max.x <= screen.x && box.Max.y <= screen.y;
}

void MenuLayout() {
    for (const float scale : kScales) {
        for (const ImVec2 size : kWindowSizes) {
            for (const PackageKind kind : kKinds) {
                TestLauncher launcher(true, scale, size);
                launcher.OpenMenu(kind, Input::kKeyboard);
                ImGuiWindow& menu = launcher.Opened();
                const Control button = launcher.ButtonOf(kind);
                const ImRect box = menu.Rect();
                CHECK(Inside(box));
                CHECK(box.GetWidth() >= button.max.x - button.min.x - 1);
                CHECK(box.GetWidth() - menu.WindowPadding.x * 2 >= launcher.widest_label);
                CHECK(std::abs(box.Min.x - button.min.x) <= 1 || box.Max.x >= ImGui::GetIO().DisplaySize.x - 1);
                CHECK(box.Min.y >= button.max.y - 1 || box.Max.y <= button.min.y + 1);
                CHECK(menu.ScrollMax.x <= 0 && menu.ScrollMax.y <= 0);
                CHECK(Shows(menu, launcher.theme.popup) && Shows(menu, launcher.theme.text));
                for (const InstallSource source : kSources) {
                    CHECK(launcher.FindRow(menu, launcher.SourceRow(source)).has_value());
                }
            }

            // The end of the page cuts the button: there is no room below it, and the menu opens above.
            TestLauncher launcher(false, scale, size);
            const ImRect page = launcher.Child("/##page_body_").Rect();
            launcher.push_down = (page.Max.y - launcher.ButtonOf(kBase).max.y) / scale + 10;
            launcher.Frames(3);
            const Control button = launcher.ButtonOf(kBase);
            launcher.Click({button.Center().x, button.min.y + 6 * scale});
            const ImRect box = launcher.Opened().Rect();
            CHECK(Inside(box));
            CHECK(box.Max.y <= button.min.y + 1);
        }
    }
}

void ChooserLayout() {
    const TempFolder temp;
    fs::create_directories(temp.path() / "a game" / "sce_sys");
    Write(temp.path() / "package.pkg", "a package");
    const Environment home("HOME", Utf8(temp.path()));
    for (const float scale : kScales) {
        for (const ImVec2 size : kWindowSizes) {
            for (const InstallSource source : kSources) {
                TestLauncher launcher(true, scale, size);
                launcher.OpenBrowser(temp.path(), source, kBase);
                ImGuiWindow& chooser = launcher.Opened();
                CHECK(Inside(chooser.Rect()));
                CHECK(chooser.ScrollMax.x <= 0 && chooser.ScrollMax.y <= 0);
                CHECK(Shows(chooser, launcher.theme.popup) && Shows(chooser, launcher.theme.text) && Shows(chooser, launcher.theme.dim));
                CHECK(launcher.FindChooserButton("Cancel").has_value());
                CHECK(launcher.FindChooserButton("Select this folder").has_value() == (source == kFolder));
            }
        }
    }
}

// ------------------------------------------------------------------ long paths ---

constexpr size_t kPathLengths[] = {259, 260, 261, 320};

std::vector<fs::path> FolderWords() { return {fs::path("game"), fs::path("My  Game (dump)"), PathFromUtf8("十三機兵 防衛圏 édition")}; }

#ifdef _WIN32
template <typename T> struct Released {
    T* object = nullptr;
    ~Released() {
        if (object) {
            object->Release();
        }
    }
};

// The shell's own item for a folder, reached one level at a time as in its window; nullptr when the shell has none.
IShellItem* ShellItemOf(const fs::path& folder) {
    IShellItem* item = nullptr;
    fs::path at = folder.root_path();
    SHCreateItemFromParsingName(at.c_str(), nullptr, IID_PPV_ARGS(&item));
    for (const fs::path& name : folder.relative_path()) {
        const Released<IShellItem> parent{item};
        item = nullptr;
        if (!parent.object || FAILED(SHCreateItemFromRelativeName(parent.object, name.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
            return nullptr;
        }
    }
    return item;
}
#endif

void WindowResult() {
#ifdef _WIN32
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CHECK(SUCCEEDED(apartment));
    size_t restored = 0;
    for (const fs::path& word : FolderWords()) {
        const TempFolder temp;
        for (const size_t length : kPathLengths) {
            const fs::path folder = OfLength(temp.path(), length, word);
            fs::create_directories(Long(folder));
            const Released<IShellItem> item{ShellItemOf(folder)};
            if (!item.object) {
                CHECK(length > 259);
                Skip("the shell reaches no folder of " + std::to_string(length) + " characters here");
                continue;
            }
            wchar_t* raw = nullptr;
            if (SUCCEEDED(item.object->GetDisplayName(SIGDN_FILESYSPATH, &raw)) && raw && folder.native() != raw) {
                const bool whole = installfs::FullName(raw) == folder;
                CHECK(whole);
                restored += whole;
            }
            CoTaskMemFree(raw);
            const auto choice = FolderOfShellItem(*item.object);
            if (!choice.problem.empty()) {
                CHECK(length > 259 && choice.folder.empty());
                Skip("the shell gives no path of " + std::to_string(length) + " characters here: " + choice.problem);
                continue;
            }
            CHECK(choice.folder == Utf8(folder));
        }

        // A path with 8.3 names, as the shell gives a program without long paths, comes back whole.
        const fs::path folder = OfLength(temp.path(), 320, word);
        std::wstring brief(GetShortPathNameW(Long(folder).c_str(), nullptr, 0), L'\0');
        brief.resize(GetShortPathNameW(Long(folder).c_str(), brief.data(), static_cast<DWORD>(brief.size())));
        CHECK(installfs::FullName(brief) == folder);
        if (brief == Long(folder).native() && word.native().size() > 12) {
            Skip("8.3 names (this drive has none)");
        }
    }
    std::printf("paths the shell gave with 8.3 names, each restored in full: %zu\n", restored);
    if (SUCCEEDED(apartment)) {
        CoUninitialize();
    }
#else
    const TempFolder temp;
    const fs::path programs = temp.path() / "bin";
    Write(programs / "zenity", "#!/bin/sh\nprintf '%s\\n' \"$TSR_TEST_ANSWER\"\n");
    fs::permissions(programs / "zenity", fs::perms::owner_all);
    const Environment path("PATH", Utf8(programs));
    for (const fs::path& word : FolderWords()) {
        for (const size_t length : kPathLengths) {
            const std::string answer = Utf8(OfLength(temp.path(), length, word));
            CHECK(answer.size() == length);
            const Environment answer_variable("TSR_TEST_ANSWER", answer);
            const auto choice = BrowseForGameFolder("Select a folder");
            CHECK(choice.folder == answer);
            CHECK(choice.problem.empty());
        }
    }
#endif
}

void ChooseALongFolder() {
    const GameBuild& base = Build("CUSA19610-1.00");
    const Files files = CompleteGame(base);
    for (const fs::path& word : FolderWords()) {
        for (const size_t length : kPathLengths) {
            const Port port;
            const fs::path home = port.temp() / "home", game = OfLength(home, length, word);
            WriteTree(game, files);
            const Environment home_variable("HOME", Utf8(home));
            TestLauncher launcher;
            launcher.OpenBrowser(port.folder(), kFolder, kBase);
            fs::path open = home;
            for (const fs::path& name : game.lexically_relative(home)) {
                launcher.ChooseEntry(open, Utf8(name), Input::kKeyboard);
                open /= name;
            }
            const FolderListing listing = ListFolder(game, "", false);
            CHECK(listing.readable && !listing.entries.empty());
            launcher.SelectThisFolder(Input::kKeyboard);
            CHECK(launcher.picked && Utf8(*launcher.picked) == Utf8(game));
            if (!launcher.picked) {
                continue;
            }

            // It opens again where it was, and hands the installer the whole path.
            launcher.OpenBrowser(port.folder(), kFolder, kBase);
            launcher.SelectThisFolder(Input::kController);
            CHECK(launcher.picked && Utf8(*launcher.picked) == Utf8(game));
            InstallHooks hooks;
            hooks.build_image = MakeImage;
            const auto outcome = std::make_shared<InstallResult>();
            CHECK(StartInstallTask(launcher.task, {kFolder, kBase}, launcher.picked.value_or(game), port.roots(), hooks, outcome, All()));
            CHECK(Finish(launcher) == trg::Task::State::kDone);
            CHECK(Expect(*outcome, InstallStatus::kInstalled));
            CHECK(port.Holds(base, files));
        }
    }
}

// ------------------------------------------------ the keys in the launcher's chooser ---

// With more places than rows in the folder, Down goes from the last subfolder into the places and past the button.
void KeysGoRound() {
    const TempFolder temp;
    const fs::path program = temp.path() / "port", home = temp.path() / "home", game = home / "game";
    for (const fs::path& folder : {program, home / "Desktop", home / "Documents", home / "Downloads"}) {
        fs::create_directories(folder);
    }
    WriteTree(game, CompleteGame(Build("CUSA10602-1.00")));
    const Environment home_variable("HOME", Utf8(home));
    for (const float scale : kScales) {
        for (const ImVec2 size : kWindowSizes) {
            for (const Input input : {Input::kKeyboard, Input::kController}) {
                TestLauncher launcher(false, scale, size);
                launcher.OpenBrowser(program, kFolder, kBase);
                launcher.ChooseEntry(home, "game", input);
                const ImGuiID button = launcher.ChooserButton("Select this folder"), cancel = launcher.ChooserButton("Cancel"),
                              up = launcher.ChooserButton("Up");
                CHECK(launcher.Focused() == launcher.EntryId(game, "sce_module"));

                CHECK(!launcher.WalkTo({button}, input));
                CHECK(launcher.WalkTo({cancel}, input));
                launcher.Key(Down(input));
                CHECK(launcher.Focused() == up);
                launcher.GoUp(input);
                CHECK(launcher.browser.active() && !launcher.picked);
                CHECK(launcher.Focused() == launcher.StartOf(home));

                launcher.ChooseEntry(home, "game", input);
                launcher.Key(Up(input));
                CHECK(launcher.Focused() == launcher.Child("/files_").GetID("../  (parent folder)"));
                launcher.Key(Confirm(input));
                launcher.Frames(2);
                CHECK(launcher.Focused() == launcher.StartOf(home));

                launcher.ChooseEntry(home, "game", input);
                launcher.SelectThisFolder(input);
                CHECK(!launcher.browser.active());
                CHECK(launcher.picked && Utf8(*launcher.picked) == Utf8(game));
            }
        }
    }
}

void ChooseEveryKindOfFolder() {
    const TempFolder temp;
    const fs::path program = temp.path() / "port", home = temp.path() / "home", root = temp.path().root_path();
    const Files files = CompleteGame(Build("CUSA10602-1.00"));
    fs::create_directories(program);
    std::vector<fs::path> folders{home};
    for (const fs::path& word : FolderWords()) {
        WriteTree(home / word, files);
        folders.push_back(home / word);
    }
    folders.push_back(folders.back() / "sce_module");
    folders.push_back(home / "empty");
    folders.push_back(home / "many folders");
    folders.push_back(OfLength(home, 320, "a folder with a name long enough to pass 260 characters in a few steps"));
    for (const fs::path& folder : folders) {
        fs::create_directories(Long(folder));
    }
    for (int i = 0; i < 40; ++i) {
        fs::create_directories(home / "many folders" / ("folder " + std::to_string(i)));
    }
    const Environment home_variable("HOME", Utf8(home));

    for (const float scale : kScales) {
        for (const Input input : kInputs) {
            TestLauncher launcher(false, scale);
            launcher.OpenMenu(kBase, input);
            launcher.Pick(kFolder, input);
            const auto open = [&] { launcher.OpenBrowser(program, launcher.requests.at(0).source, launcher.requests.at(0).kind); };
            const auto starts_at = [&](const fs::path& folder) {
                CHECK(launcher.browser.active() && !launcher.picked);
                CHECK(launcher.Focused() == launcher.StartOf(folder));
                CHECK(input == Input::kMouse || ImGui::GetIO().NavVisible);
            };
            const auto select = [&](const fs::path& folder) {
                launcher.SelectThisFolder(input);
                CHECK(!launcher.browser.active());
                CHECK(launcher.picked && Utf8(*launcher.picked) == Utf8(folder));
                open();
                starts_at(folder);
            };
            open();
            for (const fs::path& folder : folders) {
                starts_at(home);
                fs::path at = home;
                for (const fs::path& name : folder == home ? fs::path() : folder.lexically_relative(home)) {
                    launcher.ChooseEntry(at, Utf8(name), input);
                    at /= name;
                    starts_at(at);
                }
                if (input == Input::kMouse) {
                    launcher.ClickOn(launcher.FindChooserButton("Cancel"));
                } else {
                    launcher.Key(Cancel(input));
                }
                CHECK(!launcher.browser.active() && !launcher.picked);
                open();
                starts_at(folder);
                select(folder);
                for (; at != home; at = at.parent_path()) {
                    launcher.GoUp(input);
                }
            }

            // A drive, or the whole system on Linux, from the places at the left.
            const ImGuiID place = launcher.PlaceId(program, root);
            if (input == Input::kMouse) {
                launcher.ClickOn(launcher.FindRow(launcher.Child("/places_"), place));
            } else {
                CHECK(launcher.Reach(place, input));
                launcher.Key(Confirm(input));
            }
            launcher.Frames(2);
            starts_at(root);
            select(root);
        }
    }
}

void NoButtonToReach() {
    const TempFolder temp;
    const fs::path program = temp.path() / "port", home = temp.path() / "home", gone = home / "gone";
    fs::create_directories(program);
    fs::create_directories(home / "another");
    const Environment home_variable("HOME", Utf8(home));
    for (const Input input : {Input::kKeyboard, Input::kController}) {
        fs::create_directories(gone);
        TestLauncher launcher;
        launcher.OpenBrowser(program, kFolder, kBase);
        const ImGuiID row = launcher.EntryId(home, "gone");
        CHECK(Remove(gone));
        CHECK(launcher.Reach(row, input));
        launcher.Key(Confirm(input));
        CHECK(!launcher.ReachSelectThisFolder(input));
        CHECK(launcher.Focused() == launcher.ChooserButton("Cancel"));
        CHECK(launcher.browser.active() && !launcher.picked);

        launcher.GoUp(input);
        CHECK(launcher.Focused() == launcher.EntryId(home, "another"));
        launcher.SelectThisFolder(input);
        CHECK(launcher.picked && Utf8(*launcher.picked) == Utf8(home));
    }
}

// --------------------------------------------------------------- the documents ---

// Without Markdown's marks and with every run of spaces and line breaks as one space.
std::string Plain(const std::string& text) {
    std::string plain;
    for (const char c : text) {
        if (c == '*' || c == '`') {
            continue;
        }
        const char next = c == '\n' || c == '\r' ? ' ' : c;
        if (next != ' ' || plain.empty() || plain.back() != ' ') {
            plain += next;
        }
    }
    return plain;
}

std::vector<std::string> DocumentProblems(const std::string& document, bool lists_builds) {
    std::vector<std::string> problems;
    const std::string plain = Plain(document);
    const char* const statements[] = {
        InstallSourceLabel(kPackage), InstallSourceLabel(kFolder), "Install game...", "Install update...", "eboot.bin", "param.sfo", "sce_module",
        ".CPK", "of the same region", "already copied over", "can be moved or deleted"};
    for (const char* statement : statements) {
        if (plain.find(statement) == std::string::npos) {
            problems.push_back(std::string("does not say: ") + statement);
        }
    }
    if (plain.find("259 characters") != std::string::npos) {
        problems.push_back("still names the old path limit");
    }

    std::set<std::string> titles;
    for (const GameBuild& build : SupportedBuilds()) {
        titles.insert(build.title_id);
        bool listed = !lists_builds;
        for (size_t begin = 0; begin < document.size() && !listed;) {
            const size_t end = std::min(document.find('\n', begin), document.size());
            const std::string line = document.substr(begin, end - begin);
            listed = line.find(build.title_id) != std::string::npos && line.find(build.version) != std::string::npos;
            begin = end + 1;
        }
        if (!listed) {
            problems.push_back(std::string("does not list ") + build.label);
        }
    }
    for (size_t at = document.find("CUSA"); at != std::string::npos; at = document.find("CUSA", at + 1)) {
        const std::string title = document.substr(at, 9);
        if (title.find_first_not_of("0123456789", 4) == std::string::npos && !titles.contains(title)) {
            problems.push_back("names " + title);
        }
    }
    return problems;
}

void InstallDocuments() {
    const std::pair<const char*, bool> documents[] = {
        {"README.md", true}, {"docs/LINUX.md", false}, {"packaging/README.txt", true}, {"packaging/README-linux.txt", true}};
    for (const auto& [name, lists_builds] : documents) {
        const std::string text = Read(PathFromUtf8(TSR_SOURCE_DIR) / name);
        for (const std::string& problem : DocumentProblems(text, lists_builds)) {
            CHECK(problem.empty());
            std::printf("%s %s\n", name, problem.c_str());
        }

        // Each kind of difference is noticed.
        const auto without = [](std::string from, std::string_view part) {
            for (size_t at; (at = from.find(part)) != std::string::npos;) {
                from.erase(at, part.size());
            }
            return from;
        };
        CHECK(!DocumentProblems(without(Plain(text), "can be moved or deleted"), false).empty());
        CHECK(!DocumentProblems(without(Plain(text), InstallSourceLabel(kFolder)), false).empty());
        CHECK(!DocumentProblems(text + "\nCUSA12345 1.00\n", lists_builds).empty());
        CHECK(!lists_builds || !DocumentProblems(without(text, "CUSA18093"), true).empty());
    }
    const std::string linux_page = Read(PathFromUtf8(TSR_SOURCE_DIR) / "docs/LINUX.md");
    CHECK(linux_page.find("(../README.md#supported-versions)") != std::string::npos);
    CHECK(linux_page.find("(../README.md#installing-from-an-extracted-folder)") != std::string::npos);
    const std::string readme = Read(PathFromUtf8(TSR_SOURCE_DIR) / "README.md");
    CHECK(readme.find("\n## Supported versions\n") != std::string::npos);
    CHECK(readme.find("\n### Installing from an extracted folder\n") != std::string::npos);
}

// ------------------------------------------------------------------ the runner ---

struct Output {
    std::vector<std::string> lines;
    int code = -1;
};

Output RunCommand(const std::string& command) {
#ifdef _WIN32
    FILE* pipe = _popen(command.c_str(), "r");
#else
    FILE* pipe = popen(command.c_str(), "r");
#endif
    if (!pipe) {
        throw std::runtime_error("cannot run " + command);
    }
    std::string text;
    for (int c; (c = std::fgetc(pipe)) != EOF;) {
        if (c != '\r') {
            text += static_cast<char>(c);
        }
    }
    Output output;
#ifdef _WIN32
    output.code = _pclose(pipe);
#else
    const int status = pclose(pipe);
    output.code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        output.lines.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return output;
}

const std::set<std::string> kIssuePrograms = {"tsr-folder-install-tests", "tsr-install-source-tests"};

void OnlyThisIssue() {
    const std::string tools = std::string(TSR_SOURCE_DIR) + "/tools/";
#ifdef _WIN32
    using Plan = std::map<std::string, std::set<std::string>>;
    const auto plan = [&](const std::string& issue, const std::string& platform) {
        const Output output = RunCommand("powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + tools + "test.ps1\" -Issue " +
                                         issue + " -List" + platform);
        CHECK(output.code == 0);
        Plan programs;
        std::string heading;
        for (const std::string& line : output.lines) {
            if (line == "Windows" || line == "Linux") {
                heading = line;
            } else if (const size_t end = line.rfind("] (issue "); end != std::string::npos) {
                CHECK(line.substr(end) == "] (issue " + issue + ")");
                const size_t begin = line.rfind('[', end) + 1;
                programs[heading].insert(line.substr(begin, end - begin));
            }
        }
        return programs;
    };
    CHECK((plan("12", "") == Plan{{"Windows", kIssuePrograms}, {"Linux", kIssuePrograms}}));
    CHECK((plan("12", " -Platform Windows") == Plan{{"Windows", kIssuePrograms}}));
    CHECK((plan("12", " -Platform Linux") == Plan{{"Linux", kIssuePrograms}}));
    const Plan other = plan("7", "");
    CHECK(other.size() == 2);
    for (const auto& [platform, programs] : other) {
        for (const std::string& program : kIssuePrograms) {
            CHECK(!programs.contains(program));
        }
    }
#else
    const Output known = RunCommand("bash -c 'eval \"$(sed -n \"/^linux_tests=(/,/^)/p\" \"$0\")\"; printf \"%s\\n\" \"${linux_tests[@]}\"' \"" +
                                    tools + "build.sh\"");
    CHECK(known.code == 0);
    for (const std::string& program : kIssuePrograms) {
        CHECK(std::count(known.lines.begin(), known.lines.end(), program) == 1);
    }
    CHECK(RunCommand("bash \"" + tools + "build.sh\" --only-tests tsr-no-such-tests 2>&1").code == 2);
#endif
}

constexpr Scenario kScenarios[] = {
    {1, "the source choice menu", SourceMenu},
    {2, "choosing the PKG file", PackageChoice},
    {3, "choosing the extracted folder", FolderChoice},
    {4, "Install game", InstallTheGame},
    {5, "Reinstall game", ReinstallTheGame},
    {6, "Install update", InstallTheUpdate},
    {7, "cancelling the source choice", CancelTheMenu},
    {8, "cancelling the chooser", CancelTheChooser},
    {9, "one installation at a time", OneInstallAtATime},
    {10, "a pinned build", PinnedRun},
    {11, "the desktop's chooser and the fallback", DesktopChoosers},
    {12, "selecting the open folder in the launcher's chooser", ChooseTheOpenFolder},
    {67, "the launcher's chooser still picks packages", ChooseThePackage},
    {68, "issue 12 selects only its own programs", OnlyThisIssue},
    {76, "the menu at 100, 150 and 225%", MenuLayout},
    {77, "the launcher's chooser at 100, 150 and 225%", ChooserLayout},
    {98, "the folder window's result at 259, 260, 261 and 320 characters", WindowResult},
    {99, "the launcher's chooser at 259, 260, 261 and 320 characters", ChooseALongFolder},
    {100, "the four install documents agree", InstallDocuments},
    {101, "the keys go round the launcher's chooser at 100, 150 and 225%", KeysGoRound},
    {102, "selecting every kind of folder, again and again, at 100, 150 and 225%", ChooseEveryKindOfFolder},
    {103, "a folder that cannot be read is not selected", NoButtonToReach},
};

} // namespace

int main() { return RunScenarios("install source", kScenarios); }
