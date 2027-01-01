#include "tsr_launcher.h"
#include "startup_phase.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cfloat>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <imgui.h>

#include "trg/headers.h"
#include "trg/launcher.h"
#include "trg/platform.h"

#include "tsr_accent.h"
#include "tsr_png.h"
#include "tsr_displays.h"
#include "tsr_resolution.h"
#include "aspect_rows.h"
#include "cheats_page.h"
#include "controller_prompts.h"
#include "language_support.h"
#include "game_files.h"
#include "game_install.h"
#include "folder_dialog.h"
#include "game_install_ui.h"
#include "game_process.h"
#include "gpu_probe_process.h"
#include "graphics_card_row.h"
#include "graphics_probe.h"
#include "header_art.h"
#include "host.h"
#include "incident_page.h"
#include "install_lock.h"
#include "install_report.h"
#include "install_source.h"
#include "launcher_quit.h"
#include "launcher_run.h"
#include "menu_buttons_row.h"
#include "mods/mod_store.h"
#include "mods_page.h"
#include "localization/ui_text.h"
#include "options.h"
#include "package_browser.h"
#include "page_icons.h"
#include "placement.h"
#include "play_gate.h"
#include "problem_dialog.h"
#include "settings.h"
#include "shift_key.h"
#include "text_language_row.h"
#include "tsr_ptbr.h"
#include "trophy_page.h"
#include "update_config.h"
#include "updater/update_ui.h"
#include "utf8.h"

#ifndef TSR_PORT_VERSION
#define TSR_PORT_VERSION "unknown"
#endif
#define TSR_TRG_LAUNCHER_VERSION "1.1.0"

// Dear ImGui's SDL3 backend; it is not declared in its header.
ImGuiKey ImGui_ImplSDL3_KeyEventToImGuiKey(SDL_Keycode keycode, SDL_Scancode scancode);

namespace tsr {
namespace {

const ImVec4 kAccent = ImVec4(kAccentRed / 255.0f, kAccentGreen / 255.0f, kAccentBlue / 255.0f, 1.0f);
const ImVec4 kActionEdge = ImVec4(kTealRed / 255.0f, kTealGreen / 255.0f, kTealBlue / 255.0f, 1.0f);
const ImVec4 kActionLink = ImVec4(kLightCyanRed / 255.0f, kLightCyanGreen / 255.0f, kLightCyanBlue / 255.0f, 1.0f);
constexpr double kPlayFeedbackSeconds = 0.4;
constexpr char kGameFilesBusy[] = "The game is running, or another launcher window is changing its files. Close it, then try again.";
constexpr char kPortTitle[] = "13 Sentinels: Aegis Rim PC Port";
const std::string kPortUrl = std::string("https://") + kPortRepository;

ImGuiKey ImGuiKeyOf(int scancode) {
    const SDL_Keycode keycode = SDL_GetKeyFromScancode(static_cast<SDL_Scancode>(scancode), SDL_KMOD_NONE, false);
    return ImGui_ImplSDL3_KeyEventToImGuiKey(keycode, static_cast<SDL_Scancode>(scancode));
}

// The physical key behind a key ImGui reported; 0 when none is bindable.
int ScancodeOf(ImGuiKey key) {
    for (int scancode = 1; scancode < SDL_SCANCODE_COUNT; ++scancode) {
        if (tsr_key_bindable(scancode) && ImGuiKeyOf(scancode) == key) {
            return scancode;
        }
    }
    return 0;
}
std::string GameFilesHelp() {
    return Tr("Select your own legally obtained package (.pkg), or a folder it was already extracted to. Supported: ") +
           SupportedBuildsText() +
           Tr(". The base game is required and plays on its own; the update is optional and can be added later. The game is "
              "unpacked or copied into the game folder next to the program (up to 5 GB); your package or folder is not "
              "changed. No game files are included. Reinstalling keeps your saves and settings.");
}
#ifdef _WIN32
constexpr char kShowLauncherHelp[] = "Off starts the game directly. Hold Shift while starting to bring it back.";
#else
constexpr char kShowLauncherHelp[] =
    "Off starts the game directly. Hold Shift while starting, or start the program with --launcher, to bring it back.";
#endif
constexpr char kGraphicsCardHelp[] =
    "Selects which graphics card renders the game. If the selected card is no longer available, the first available "
    "card is used.";
constexpr char kRendererHelp[] =
    "Selects the graphics API used to render the game. Changes take effect the next time the game starts.";
constexpr char kMonitorHelp[] = "The display the game opens on.";
constexpr char kVSyncHelp[] = "On prevents tearing. Off allows it, for the lowest latency and G-Sync/FreeSync.";
constexpr char kPresentationHelp[] =
    "Controls how the rendered image fits a window or display with a different aspect ratio.";
constexpr char kUpscaleHelp[] =
    "Enlarges the game's picture to a bigger window with AMD FidelityFX Super Resolution 1. It has no effect when the "
    "window is the size of the render resolution or smaller.";
constexpr char kSharpenHelp[] =
    "Sharpens the final picture (AMD RCAS). It applies when the window is the size of the render resolution, or "
    "together with FSR 1 in a bigger window.";
constexpr char kRenderResolutionHelp[] =
    "The size of the game's own render targets: the 3D scenes and the 2D art are drawn at it, then the picture is "
    "scaled to the window. The game's artwork keeps its original files and layout. Above 1080p the game uses its PS4 "
    "Pro path, built for 4K; 1440p and above need a powerful graphics card. Applies the next time the game starts.";
constexpr char kAntiAliasingHelp[] =
    "SMAA smooths jagged edges on the finished picture, at a small cost in performance.";
constexpr char kAnisotropyHelp[] =
    "Sharper textures on floors and walls seen at an angle. Game uses the game's own filtering.";
constexpr char kShowFpsTitleHelp[] =
    "Shows the frame rate in the window title: 13 Sentinels: Aegis Rim | CUSA19610 1.00 | FPS: 60.00";
constexpr char kShowResolutionTitleHelp[] =
    "Shows the game's render resolution in the window title: 13 Sentinels: Aegis Rim | CUSA19610 1.00 | 1920x1080";
constexpr char kFrameCounterHelp[] = "Shows the frame rate and frame time in a corner of the game.";
constexpr char kVoicesJapaneseOnlyHelp[] = "Only Japanese voices are available in this version.";
constexpr char kVoicesGameSettingsHelp[] =
    "English and Japanese voices are available. Change Audio Language in the game's settings";
constexpr char kVoicesMissingHelp[] =
    "The English or Japanese voice files were not found in this version. Installing its update again restores them.";
constexpr char kSkipIntroHelp[] =
    "Skips the startup logos, the way pressing a button does, and goes straight to the title screen. Story scenes are not "
    "affected.";
constexpr char kControllerIconsHelp[] =
    "The buttons the game's prompts show. Xbox repaints the face buttons (A, B, X, Y) and the Menu and View labels in the "
    "installed game archives (reversible; a few seconds, longer the first time if game versions share their files).";
constexpr char kUpdateHelp[] =
    "Updates are optional: the base game plays on its own. An update of the installed region goes directly over its "
    "base; earlier updates are not required. A successfully installed update is activated automatically, and the "
    "highest installed version always plays, so an older update is never installed over a newer one by mistake.";
constexpr char kAllowOverlayProgramsHelp[] =
    "For programs that draw over games (recording, chat, store and performance overlays). On, PLAY starts the game as a "
    "separate program from this launcher, so they can attach to it cleanly. Off starts the game the usual way.";

trg::Theme LauncherTheme() {
    trg::Theme theme = trg::Theme::Midnight().WithAccent(kAccent).WithAction(kAccent, kActionEdge, kActionLink);
    // Warnings stay red-orange so they are never mistaken for the accent.
    theme.warn = ImVec4(0.47f, 0.18f, 0.10f, 1.0f);
    theme.warn_dot = ImVec4(1.0f, 0.45f, 0.30f, 1.0f);
    return theme;
}

trg::HeaderPainter LauncherHeader(std::function<ImTextureID(int, int)> art, float art_aspect) {
    const trg::HeaderPainter gradient = trg::headers::Gradient(
        IM_COL32(12, 18, 26, 255), IM_COL32(62, 42, 12, 255), IM_COL32(8, 34, 44, 255), IM_COL32(8, 10, 16, 255));
    return [gradient, art = std::move(art), art_aspect](const trg::HeaderContext& c) {
        gradient(c);
        const auto fade = [&c](float share) {
            const ImU32 clear = trg::Col(c.theme.bg, 0.0f), solid = trg::Col(c.theme.bg);
            c.draw->AddRectFilledMultiColor(ImVec2(c.min.x, c.max.y - (c.max.y - c.min.y) * share), c.max, clear, clear, solid, solid);
        };
        const HeaderArtRect rect = PlaceHeaderArt(c.min.y, c.max.x, c.max.y, art_aspect);
        const float framebuffer = std::max(ImGui::GetIO().DisplayFramebufferScale.x, 1.0f);
        const ImTextureID texture = art(static_cast<int>((rect.max_x - rect.min_x) * framebuffer + 0.5f),
                                        static_cast<int>((rect.max_y - rect.min_y) * framebuffer + 0.5f));
        if (texture != ImTextureID{}) {
            c.draw->PushClipRect(c.min, c.max, false);
            for (const HeaderArtStrip& strip : SplitHeaderArt(rect)) {
                c.draw->AddImage(ImTextureRef(texture), ImVec2(strip.min_x, rect.min_y), ImVec2(strip.max_x, rect.max_y),
                                 ImVec2(strip.min_u, 0.0f), ImVec2(strip.max_u, 1.0f));
            }
            c.draw->PopClipRect();
        }
        fade(kHeaderFade);
    };
}

__attribute__((format(printf, 1, 2))) void Log(const char* format, ...) {
    std::printf("Launcher: ");
    va_list args;
    va_start(args, format);
    std::vprintf(format, args);
    va_end(args);
    std::printf("\n");
}

constexpr char kVulkanHeadline[] = "The Vulkan renderer cannot start the game.";

GraphicsDetection::Options DetectionOptions(const LauncherSettings& settings, const LauncherSeams& seams) {
    GraphicsDetection::Options options;
    if (seams.spawn_probe) {
        options.spawn = seams.spawn_probe;
    } else {
        options.spawn = [] { return std::make_unique<ChildProbe>(); };
    }
    options.marker.emplace(settings.file().parent_path(), kProbeMarkerName);
    options.timeout = seams.probe_timeout;
    options.log = [](const std::string& line) { Log("%s", line.c_str()); };
    return options;
}

// The game process logs the renderer it ends up with.
void LogRendererAtPlay(TsrRenderer::Choice choice, const PlayAnswer& answer) {
    const std::string key(TsrRenderer::ChoiceKeys[choice]);
    if (answer.skip_vulkan.empty()) {
        Log("renderer configured %s", key.c_str());
    } else {
        Log("renderer configured %s, using OpenGL: %s", key.c_str(), answer.skip_vulkan.c_str());
    }
}

bool LoadLauncherImage(const char* file, TsrPng::Image& image) {
    const char* base = SDL_GetBasePath();
    if (!base) {
        return false;
    }
    const std::filesystem::path path = PathFromUtf8(base) / "assets" / "launcher" / file;
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    const std::vector<unsigned char> encoded((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!TsrPng::DecodeRgba(encoded.data(), encoded.size(), image)) {
        Log("launcher image could not be decoded: %s", Utf8(path).c_str());
        return false;
    }
    return true;
}

ImTextureID LoadSponsorIcon(LauncherHost& host) {
    TsrPng::Image image;
    if (!LoadLauncherImage("sponsor-heart.png", image)) {
        return ImTextureID{};
    }
    // Transparent texels are white too, so linear filtering does not darken the heart's edge.
    for (size_t i = 0; i + 3 < image.rgba.size(); i += 4) {
        if (image.rgba[i + 3] == 0) {
            image.rgba[i] = image.rgba[i + 1] = image.rgba[i + 2] = 255;
        }
    }
    return host.CreateTexture(image.rgba.data(), image.width, image.height);
}

const char* StatusTitle(GameFileState state) {
    switch (state) {
    case GameFileState::kValid: return Tr("Installed");
    case GameFileState::kMissing: return Tr("Game files needed");
    case GameFileState::kDifferentVersion: return Tr("Unsupported version of 13 Sentinels: Aegis Rim");
    case GameFileState::kReadError: return Tr("Could not read the game files");
    }
    return "";
}

std::string StatusDetail(GameFileState state) {
    switch (state) {
    case GameFileState::kValid: return "";
    case GameFileState::kMissing: return Tr("Install the game from your own .pkg file or extracted folder.");
    case GameFileState::kDifferentVersion: return Tr("Install a supported build from your own .pkg file or extracted folder.");
    case GameFileState::kReadError: return Tr("Check that the game folder can be read, then install again.");
    }
    return "";
}

GameCheck CheckAndLog(const GamePaths& paths, const LauncherSeams& seams) {
    const GameCheck check = seams.check_game ? seams.check_game(paths) : CheckGameFiles(paths);
    Log("game files in %s: %s%s%s%s", Utf8(paths.app0).c_str(), StateName(check.state), check.detail.empty() ? "" : " (",
        check.detail.c_str(), check.detail.empty() ? "" : ")");
    if (check.build) {
        const PackageLayer& finished = FinishedLayer(*check.build);
        Log("build %s: %s, region %s, APP_VER %s, VERSION %s, %s, main archive %s, executable code of %s", check.build->label,
            check.build->title_id, check.build->region, finished.app_ver, finished.sfo_version,
            IsUpdateBuild(*check.build) ? "base with update" : "base game", check.build->regional_archive,
            CodeBuildKey(*check.build).c_str());
    }
    if (!check.eboot_sha256.empty()) {
        Log("eboot.bin SHA-256 %s", check.eboot_sha256.c_str());
        Log("eboot.bin recognized as: %s, canonical identity %s", FileKindName(check.executable.kind),
            check.executable.canonical_sha256.empty() ? "none" : check.executable.canonical_sha256.c_str());
    }
    return check;
}

std::filesystem::path SettingsPath(const TsrLauncherConfig& config) {
    if (config.settings_file && *config.settings_file) {
        return PathFromUtf8(config.settings_file);
    }
    return PathFromUtf8(config.user_dir ? config.user_dir : "user") / "tsr.ini";
}

bool SeparateGameProcess(const TsrLauncherConfig& config, const LauncherSettings& settings) {
    return config.game_process && SeparateGameProcessWanted(settings.GetBool(kAllowOverlayProgramsKey, false));
}

// The saved settings are final here: the game process reads them from the same file.
bool StartGameProcess(const TsrLauncherConfig& config, std::string& error) {
    Log("starting overlay-compatible game process");
    const std::vector<std::string> arguments =
        GameProcessArguments(CurrentProcessArguments(), config.log_file ? config.log_file : "");
    if (!CreateGameProcess(CurrentExecutablePath(), arguments, error)) {
        Log("could not start the game process: %s", error.c_str());
        return false;
    }
    return true;
}

enum class Outcome { kRunning, kPlay, kQuit };

// The result of checking the installed archives against the Xbox patch, off the GUI thread (RefreshPrompts).
struct PromptRefreshResult {
    PromptState state = PromptState::kPlayStation;
    bool xbox_available = false;
    std::string why;
    std::vector<std::string> unsupported;
};

class LauncherApp {
public:
    LauncherApp(const TsrLauncherConfig& config, const LauncherSeams& seams, LauncherSettings& settings, GamePaths paths,
                GameCheck check)
        : config_(config), seams_(seams), settings_(settings), paths_(std::move(paths)), files_(check.state), build_(check.build),
          eboot_sha256_(check.eboot_sha256), languages_(LanguagesOf(paths_.app0, build_)) {}

    bool game_process_started() const { return game_process_started_; }

    // Says why Vulkan cannot be used; the launcher stays open for another choice.
    void Refuse(const PlayAnswer& refusal) {
        Log("PLAY refused for the Vulkan renderer: %s", refusal.cause.c_str());
        problem_.Show(refusal.cause, refusal.advice, kVulkanHeadline);
    }

    // Runs the launcher window until Play or Quit. False when no window could be opened.
    bool Run(Outcome& outcome) {
        HostOptions options;
        options.title = kGameTitle;
        const WindowPlacement saved = ReadPlacement(settings_);
        if (PlacementIsSet(saved)) {
            options.restore = saved;
        }
        // TSR_LAUNCHER_SHOTS=<folder> (tests/launcher_shots.cpp): every page into the folder, hidden, then quit.
        const char* shots = std::getenv("TSR_LAUNCHER_SHOTS");
        options.hidden = shots != nullptr;
        options.renderer_marker_folder = settings_.file().parent_path();
        options.create_renderer = seams_.create_renderer;
        tsr_startup_phase("launcher opening");
        if (!host_.Open(options)) {
            return false;
        }
        displays_ = ListDisplays();
        graphics_ = std::make_unique<GraphicsDetection>(DetectionOptions(settings_, seams_));
        if (!FinishInterruptedRemovals(RootsOf(paths_))) {
            Log("an interrupted update removal could not be finished yet");
        }
        RefreshPrompts(); // async; PollPromptsRefresh() applies the saved choice once it lands
        placement_ = PlacementTracker(host_.Restored());
        fonts_ = trg::LoadSystemFonts(trg::layout::kTextBody);
        if (LoadLauncherImage("header-art.png", header_art_image_)) {
            header_art_aspect_ = float(header_art_image_.width) / float(header_art_image_.height);
        }
        sponsor_icon_ = LoadSponsorIcon(host_);
        trophy_page_ = std::make_unique<TrophyPage>(host_, UserDir());
        incident_page_ = std::make_unique<IncidentPage>(IncidentPlaces());
        mods_page_ = std::make_unique<ModsPage>(ModsFolder(), settings_, ModsPage::Hooks{
            [this] { return install_.running() || prompts_.running() ? "Wait for the game file changes to finish." : nullptr; },
            [this](const std::string& text, double seconds) { launcher_->SetStatus(text, seconds); },
            [](const std::string& line) { Log("%s", line.c_str()); }});
        RefreshMods();
        trg::SetTranslator(&localization::TranslateLauncherText);
        launcher_ = std::make_unique<trg::Launcher>(MakeConfig());
        updater_ = std::make_unique<trg::update::UpdateController>(MakeUpdateConfig(InstallDir()));
        updater_->StartCheck();

        outcome = Outcome::kRunning;
        host_.BeginFrame();
        outcome = Frame();
        host_.EndFrame(LauncherTheme().bg);
        host_.Show();
        Log("first frame presented");
        FrameWasShown();
        const double shown_at = ImGui::GetTime();
        tsr_startup_phase("launcher running");

        while (outcome == Outcome::kRunning) {
            if (!host_.PumpEvents()) {
                outcome = Outcome::kQuit;
                break;
            }
            if (host_.Minimized()) {
                SDL_Delay(30);
                continue;
            }
            host_.BeginFrame();
            outcome = Frame();
            std::string shot;
            if (shots) {
                constexpr int kFramesPerPage = 8;
                const int page = frames_ / kFramesPerPage;
                if (page >= static_cast<int>(std::size(kPageOrder))) {
                    outcome = Outcome::kQuit;
                } else if (frames_ % kFramesPerPage == 0) {
                    launcher_->GoToPage(page);
                } else if (frames_ % kFramesPerPage == kFramesPerPage - 1) {
                    shot = std::string(shots) + "/page_" + std::to_string(page) + "_" + PageName(kPageOrder[page]) + ".png";
                }
                ++frames_;
            }
            host_.EndFrame(LauncherTheme().bg, shot.empty() ? nullptr : shot.c_str());
            graphics_->FrameShown(ImGui::GetTime() - shown_at, UsesVulkan(Renderer()));
            FrameWasShown();
        }
        graphics_->Shutdown(); // a detection still running is ended with its process
        tsr_startup_phase("launcher loop ended");
        if (!skip_finish_save_) {
            SavePlacement(placement_.Flush());
        }
        if (updater_) {
            updater_->Cancel();
            if (updater_->Busy()) {
                // Do not join a network call on the UI thread when the launcher leaves.
                updater_.release();
            }
        }
        launcher_.reset();
        mods_page_.reset();
        trophy_page_.reset();
        host_.Close();
        Log(outcome == Outcome::kPlay ? "closed, starting the game" : "closed");
        return true;
    }

private:
    void FrameWasShown() {
        if (seams_.frame_shown) {
            seams_.frame_shown(launcher_.get(), settings_);
        }
    }

    Outcome Frame() {
        TrackPlacement();
        PollInstall();
        PollPrompts();
        PollPromptsRefresh();
        mods_page_->Poll(!install_.running() && !prompts_.running() && !refresh_.running());
        PollUpdate();
        NormalizeGraphicsSettings();
        PollGraphics();
        if (play_.starting() && ImGui::GetTime() - play_started_ >= kPlayFeedbackSeconds && !GameFolderPlayable(paths_.app0)) {
            Log("not started: another launcher is changing %s", Utf8(paths_.app0).c_str());
            play_.Cancel();
            launcher_->SetStatus(Tr(kGameFilesBusy), 8.0);
        }
        if (play_.starting() && ImGui::GetTime() - play_started_ >= kPlayFeedbackSeconds) {
            if (!SeparateGameProcess(config_, settings_)) {
                return Outcome::kPlay;
            }
            SavePlacement(placement_.Flush());
            std::string error;
            if (StartGameProcess(config_, error)) {
                skip_finish_save_ = true;
                game_process_started_ = true;
                return Outcome::kPlay;
            }
            play_.Cancel();
            launcher_->SetStatus(Tr("Could not start the game. ") + TrValue(error), 10.0);
        }
        ImGuiIO& io = ImGui::GetIO();
        if (play_.starting()) {
            io.ClearInputKeys();
            io.ClearInputMouse();
        }
        ImGui::BeginDisabled(play_.starting());
        const trg::Result result = launcher_->Frame();
        ImGui::EndDisabled();
        if (result == trg::Result::kNone && !play_.starting()) {
            if (HandleUpdateAction(
                    trg::update::DrawUpdateBanner(updater_->snapshot(), launcher_->config().theme, fonts_))) {
                return Outcome::kQuit;
            }
        }
        if (const std::optional<std::filesystem::path> picked = browser_.Draw(fonts_.regular, fonts_.size, LauncherTheme())) {
            StartPicked(Utf8(*picked), {browser_.source(), browser_.kind()});
        }
        if (play_.starting()) {
            DrawStartingMessage();
        }
        problem_.Draw(fonts_, LauncherTheme());
        switch (result) {
        case trg::Result::kPlay:
            RequestPlay();
            break;
        case trg::Result::kQuit:
            if (!play_.starting() && LauncherQuitAllowed(ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
                return Outcome::kQuit;
            }
            break;
        case trg::Result::kNone:
            break;
        }
        return Outcome::kRunning;
    }

    std::filesystem::path InstallDir() const {
        const std::filesystem::path executable = CurrentExecutablePath();
        return executable.has_parent_path() ? executable.parent_path() : std::filesystem::current_path();
    }

    void PollUpdate() {
        if (updater_) {
            updater_->Poll();
        }
    }

    // The helper replaces this installation's programs once this process exits; a running game still holds them.
    bool InstallBlocked() {
        if (install_.running() || prompts_.running() || mods_page_->changing()) {
            launcher_->SetStatus("Wait for the current install to finish.", 5.0);
            return true;
        }
        if (OtherProcessRunning(CurrentExecutablePath())) {
            launcher_->SetStatus("Close the game before installing the update.", 6.0);
            return true;
        }
        return false;
    }

    bool HandleUpdateAction(trg::update::UpdateUiAction action) {
        switch (action) {
        case trg::update::UpdateUiAction::kDownload:
            updater_->StartDownload();
            break;
        case trg::update::UpdateUiAction::kRetry:
            if (updater_->RetryNeedsInstall()) {
                if (InstallBlocked() || !launcher_->Save()) {
                    break;
                }
                SavePlacement(placement_.Flush());
                if (updater_->Retry()) {
                    skip_finish_save_ = true;
                    return true;
                }
            } else {
                updater_->Retry();
            }
            break;
        case trg::update::UpdateUiAction::kRestart:
            if (InstallBlocked() || !launcher_->Save()) {
                break;
            }
            SavePlacement(placement_.Flush());
            if (updater_->BeginInstall()) {
                skip_finish_save_ = true;
                return true;
            }
            break;
        case trg::update::UpdateUiAction::kNone:
            break;
        }
        return false;
    }

    TsrRenderer::Choice Renderer() const {
        return TsrRenderer::ParseChoice(settings_.Get(kRendererKey, kDefaultRenderer));
    }

    bool Busy() const { return install_.running() || prompts_.running() || mods_page_->changing(); }

    void PollGraphics() {
        graphics_->Poll();
        if (!graphics_play_.waiting()) {
            return;
        }
        const PlayAnswer answer = graphics_play_.Update(*graphics_, Renderer());
        if (!graphics_play_.waiting()) {
            ApplyGraphicsAnswer(answer);
        }
    }

    void ApplyGraphicsAnswer(const PlayAnswer& answer) {
        if (answer.verdict == PlayVerdict::kWait) {
            launcher_->SetStatus(Tr("Checking Vulkan..."), 30.0);
            return;
        }
        if (answer.verdict == PlayVerdict::kRefuse) {
            launcher_->SetStatus("", 0.0);
            Refuse(answer);
            return;
        }
        LogRendererAtPlay(Renderer(), answer);
        SetAutoSkipVulkan(answer.skip_vulkan);
        StartPlay(Busy());
    }

    // PLAY saves the settings once here, then starts the transition. A failed save keeps the launcher open.
    void RequestPlay() {
        if (play_.starting() || graphics_play_.waiting()) {
            return;
        }
        Recheck();
        if (files_ == GameFileState::kValid && !GraphicsUsable()) {
            return;
        }
        if (!Busy() && files_ == GameFileState::kValid) {
            ApplyGraphicsAnswer(graphics_play_.Request(*graphics_, Renderer()));
        } else {
            StartPlay(Busy());
        }
    }

    void StartPlay(bool busy) {
        switch (play_.Request(busy, files_ == GameFileState::kValid, [this] { return launcher_->Save(); })) {
        case PlayRequest::kStarting:
            play_started_ = ImGui::GetTime();
            launcher_->SetStatus("", 0.0);
            Log("settings saved, starting the game");
            break;
        case PlayRequest::kFilesNotReady:
            launcher_->SetStatus(std::string(FilesTitle()) + Tr(". Install the game files first."), 6.0);
            break;
        case PlayRequest::kBusy:
            launcher_->SetStatus(prompts_.running()        ? "Wait for the game file changes to finish."
                                 : mods_page_->changing() ? "Wait for the change to the mods to finish."
                                                          : "Wait for the installation to finish.",
                                 6.0);
            break;
        case PlayRequest::kSaveFailed:
            Log("could not save the settings");
            break;
        }
    }

    bool GraphicsUsable() {
        if (!config_.check_graphics) {
            return true;
        }
        char cause[320] = "", advice[320] = "";
        if (config_.check_graphics(cause, sizeof(cause), advice, sizeof(advice))) {
            return true;
        }
        problem_.Show(cause, advice);
        Log("this system cannot run the game, staying open");
        return false;
    }

    void Recheck() {
        const GameCheck check = CheckAndLog(paths_, seams_);
        files_ = check.state;
        build_ = check.build;
        mixed_files_ = MixedFilesText(check);
        eboot_sha256_ = check.eboot_sha256;
        languages_ = LanguagesOf(paths_.app0, build_);
        RefreshMods();
    }

    std::filesystem::path ModsFolder() const { return settings_.file().parent_path() / mods::kModsFolder; }

    void RefreshMods() { mods_page_->SetGame(files_ == GameFileState::kValid ? build_ : nullptr, paths_); }

    // A build without verified render size sites renders at its native size; a saved custom value is put back.
    void NormalizeGraphicsSettings() {
        if (RestrictedToNativeResolution(build_) &&
            settings_.Get(kRenderResolutionKey, kNativeResolution) != kNativeResolution) {
            settings_.Set(kRenderResolutionKey, kNativeResolution);
        }
    }

    void TrackPlacement() {
        const auto state = host_.State();
        if (!state) {
            return;
        }
        placement_.Observe(*state, host_.Fullscreen(), ImGui::GetTime());
        SavePlacement(placement_.TakeSettled(ImGui::GetTime()));
    }

    void SavePlacement(const std::optional<WindowPlacement>& placement) {
        if (placement && !settings_.SaveNow(PlacementValues(*placement))) {
            Log("could not save the launcher window placement");
        }
    }

    void DrawStartingMessage() {
        const char* text = Tr("Settings saved. Starting game...");
        ImGui::PushFont(fonts_.semibold, fonts_.size * 1.5f);
        const float size = ImGui::GetFontSize();
        const ImVec2 text_size = ImGui::CalcTextSize(text);
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const ImVec2 pos(viewport->Pos.x + (viewport->Size.x - text_size.x) * 0.5f,
                         viewport->Pos.y + (viewport->Size.y - text_size.y) * 0.5f);
        ImGui::GetForegroundDrawList()->AddText(ImGui::GetFont(), size, pos, ImGui::GetColorU32(kAccent), text);
        ImGui::PopFont();
    }

    trg::LauncherConfig MakeConfig() {
        trg::LauncherConfig c;
        c.settings = &settings_;
        c.save_on_play = false;
        c.theme = LauncherTheme();
        c.hints = "Enter  Play     Alt+F4  Quit     Ctrl+S  Save";
        c.fonts = fonts_;
        c.branding.title = "13 SENTINELS: AEGIS RIM";
        c.branding.fade_into_page = false;
        c.branding.subtitle_color = kAccent;
        c.branding.subtitle_segments = {
            {"PC PORT   \xC2\xB7   ", ""},
            {"v" TSR_PORT_VERSION "   \xC2\xB7   ", ""},
            {"BY SAULOB", kAuthorUrl},
        };
        c.branding.background = LauncherHeader([this](int width, int height) { return HeaderArtTexture(width, height); },
                                               header_art_aspect_);
        c.sponsor = {"Sponsor on GitHub", kSponsorUrl, sponsor_icon_};
        c.note = "Play applies the changes. Save keeps them without starting.";
        for (const PageId page : kPageOrder) {
            c.pages.push_back(MakePage(page));
            c.pages.back().icon = [this, page](int pixels) { return PageIconTexture(page, pixels); };
        }
        c.can_play = [this] {
            if (install_.running()) {
                return trg::PlayCheck{false, "Wait for the installation to finish.", 0};
            }
            if (prompts_.running()) {
                return trg::PlayCheck{false, "Wait for the game file changes to finish.", 0};
            }
            if (mods_page_->changing()) {
                return trg::PlayCheck{false, "Wait for the change to the mods to finish.", 0};
            }
            if (files_ != GameFileState::kValid) {
                return trg::PlayCheck{false, "The game files are not ready: see the Play page.", 0};
            }
            return trg::PlayCheck{};
        };
        return c;
    }

    ImTextureID HeaderArtTexture(int width, int height) {
        if (width != header_art_width_ || height != header_art_height_) {
            header_art_width_ = width;
            header_art_height_ = height;
            host_.DestroyTexture(header_art_);
            const std::vector<uint8_t> rgba = ScaleArtRgba(header_art_image_.rgba.data(), header_art_image_.width,
                                                           header_art_image_.height, width, height);
            header_art_ = rgba.empty() ? ImTextureID{} : host_.CreateTexture(rgba.data(), width, height);
        }
        return header_art_;
    }

    ImTextureID PageIconTexture(PageId page, int pixels) {
        const auto [icon, is_new] = page_icons_.try_emplace({page, pixels});
        if (is_new) {
            const std::vector<uint8_t> rgba = RenderPageIcon(page, pixels);
            if (!rgba.empty()) {
                icon->second = host_.CreateTexture(rgba.data(), pixels, pixels);
            }
            if (icon->second == ImTextureID{}) {
                Log("sidebar icon unavailable: page %d at %d px", static_cast<int>(page), pixels);
            }
        }
        return icon->second;
    }

    trg::Page MakePage(PageId page) {
        const std::string name(PageName(page));
        switch (page) {
        case PageId::kPlay:
            return {name, "Install the game or its update, and start it.", [this](trg::Ui& ui) { PagePlay(ui); },
                    [this] { return files_ != GameFileState::kValid; }, nullptr};
        case PageId::kDisplay:
            return {name, "Window, aspect ratio, monitor, scaling and presentation.", [this](trg::Ui& ui) { PageDisplay(ui); },
                    nullptr, nullptr};
        case PageId::kGraphics:
            return {name, "Resolution, anti-aliasing and texture filtering.", [this](trg::Ui& ui) { PageGraphics(ui); },
                    nullptr, nullptr};
        case PageId::kGameplay:
            return {name, "Language, voices, intro and frame rate readouts.", [this](trg::Ui& ui) { PageGameplay(ui); }, nullptr, nullptr};
        case PageId::kCheats:
            return {name, "Off until you turn them on.", [this](trg::Ui& ui) { PageCheats(ui); }, nullptr, nullptr};
        case PageId::kControls:
            return {name, "Controller icons, menu buttons and keyboard.", [this](trg::Ui& ui) { PageControls(ui); }, nullptr, nullptr};
        case PageId::kMods:
            return {name, "Translations and other changes to the game's texts and pictures.", [this](trg::Ui& ui) { PageMods(ui); },
                    [this] { return mods_page_->needs_attention(); }, nullptr};
        case PageId::kTrophies:
            return {name, "Your trophies on this PC.", [this](trg::Ui& ui) { PageTrophies(ui); }, nullptr, nullptr};
        case PageId::kBugReport:
            return {name, "Describe a problem and send a report with one game log.", [this](trg::Ui& ui) { PageBugReport(ui); },
                    [this] { return incident_page_->HasReportUpdates(); }, nullptr};
        case PageId::kAbout:
            return {name, "This port, and where your files and settings live.", [this](trg::Ui& ui) { PageAbout(ui); },
                    nullptr, nullptr};
        }
        return {};
    }

    const char* FilesTitle() const {
        return mixed_files_.empty() ? StatusTitle(files_) : Tr("The installed game mixes different versions");
    }

    void PagePlay(trg::Ui& ui) {
        const bool ready = files_ == GameFileState::kValid;
        const std::string title = ready && build_ ? std::string(StatusTitle(files_)) + " \xC2\xB7 " + build_->label : FilesTitle();
        const std::string detail = ready && build_          ? BuildMetadataText(*build_)
                                   : mixed_files_.empty() ? StatusDetail(files_)
                                                          : mixed_files_ + Tr(" Install the game again.");
        ui.StatusCard(ready ? trg::Status::kReady : trg::Status::kAttention, title.c_str(), detail.c_str());
        if (install_failure_.Draw(ui)) {
            launcher_->GoToPage(launcher_->FindPage(PageName(PageId::kBugReport)));
        }
        if (completing_update_ && !install_.running()) {
            if (const auto request = InstallWithUpdateButton(*completing_update_, [this] { return InstallAllowed(); })) {
                BrowseAndInstall(*request);
            }
            ui.Spacer(4);
        }
        ui.Row("Game files");
        if (!ui.TaskProgress(install_)) {
            if (const auto request = InstallGameButton(ui, ready, [this] { return InstallAllowed(); })) {
                BrowseAndInstall(*request);
            }
        }
        ui.EndRows();
        ui.Help(GameFilesHelp().c_str());
        if (ready) {
            ui.Row("Update", kUpdateHelp);
            if (const auto request = InstallUpdateButton(install_.running(), [this] { return InstallAllowed(); })) {
                BrowseAndInstall(*request);
            }
            if (build_ && CanRemoveUpdatesOf(RootsOf(paths_), build_->title_id)) {
                const std::string question = std::string(Tr("Remove installed updates?")) + "\n\n" +
                                             Tr("This removes installed game updates for ") + build_->title_id +
                                             Tr(" and returns the game to version 1.00") + "\n" +
                                             Tr("The base game and save data will not be removed");
                if (ui.ConfirmRow("Remove update", "Returns to the base game; saves are kept.", "Remove Update...",
                                  question.c_str(), "Remove Update")) {
                    RemoveUpdates();
                }
            }
            ui.EndRows();
        }
        ui.Toggle("Show this launcher", kShowLauncherHelp, kShowLauncherKey, true, "Off", "On");
        ui.EndRows();
    }

    // The desktop's chooser (Windows' own, zenity or kdialog) unless there is none or TSR_FILE_CHOOSER=builtin.
    static bool UseBuiltInChooser() {
#ifdef _WIN32
        return false;
#else
        return UseOwnChooser(FileChooserPreference(), DesktopHasChooser);
#endif
    }

    void RemoveUpdates() {
        if (install_.running() || prompts_.running() || refresh_.running() || mods_page_->running() || !build_) {
            return;
        }
        const std::string title_id = build_->title_id;
        if (const std::string problem = RemovalProblem(RootsOf(paths_), title_id); !problem.empty()) {
            Log("updates of %s not removed, the base game is not complete: %s", title_id.c_str(), problem.c_str());
            launcher_->SetStatus(Tr("The base game is not complete. Install it again before removing the update."), 8.0);
            return;
        }
        const RemoveAllResult removed = RemoveInstalledUpdatesOf(RootsOf(paths_), title_id);
        Log("remove updates of %s: %zu removed, %zu failed%s%s", title_id.c_str(), removed.removed, removed.failed,
            removed.detail.empty() ? "" : ": ", removed.detail.c_str());
        paths_ = ActiveBuildPaths(RootsOf(paths_));
        Recheck();
        if (trophy_page_) {
            trophy_page_->Invalidate();
        }
        RefreshPrompts();
        if (removed.refused != RemoveStatus::kRemoved) {
            launcher_->SetStatus(removed.refused == RemoveStatus::kBusy ? Tr(kGameFilesBusy)
                                                                        : Tr("Close the game before removing installed updates"), 6.0);
            return;
        }
        launcher_->SetStatus(removed.ok() ? Tr("Installed updates removed")
                                          : Tr("Some installed updates could not be removed. Close anything using the game files and try again."),
                             removed.ok() ? 6.0 : 8.0);
    }

    bool InstallAllowed() {
        const char* reason = InstallBlockedReason({install_.running(), prompts_.running() || mods_page_->running(), browser_.active(), BuildPinned()});
        if (reason) {
            launcher_->SetStatus(reason, 6.0);
        }
        return !reason;
    }

    void BrowseAndInstall(const InstallRequest& request) {
        const auto [source, kind] = request;
        if (kind == PackageKind::kMod ? browser_.active() : !InstallAllowed()) {
            return;
        }
        Log("%s source selected: %s",
            kind == PackageKind::kUpdate || kind == PackageKind::kUpdateOfBase ? "update" : kind == PackageKind::kMod ? "mod" : "game",
            source == InstallSource::kPackage ? "PKG file" : "extracted folder");
        const auto open_browser = [&] { browser_.Open(paths_.app0.parent_path().parent_path().parent_path(), source, kind); };
        if (UseBuiltInChooser()) {
            open_browser();
            return;
        }
        std::string problem;
        SourceChoosers choosers;
        choosers.file = [](const std::string& title, const std::vector<trg::FileFilter>& filters) {
            return trg::BrowseForFile(title, filters);
        };
        choosers.folder = [&problem](const std::string& title) {
            FolderChoice choice = BrowseForGameFolder(title);
            problem = std::move(choice.problem);
            return choice.folder;
        };
        const std::string picked = ChooseInstallSource(source, kind, choosers);
        if (!problem.empty()) {
            Log("folder window: %s", problem.c_str());
            launcher_->SetStatus(Tr("The folder window could not give that folder. Choose it here instead."), 8.0);
            open_browser();
            return;
        }
        StartPicked(picked, request);
    }

    void StartPicked(const std::string& picked, const InstallRequest& request) {
        if (request.kind == PackageKind::kMod) {
            mods_page_->Import(request.source, PathFromUtf8(picked));
        } else {
            StartInstall(picked, request);
        }
    }

    void PageMods(trg::Ui& ui) {
        if (const auto request = mods_page_->Draw(ui)) {
            BrowseAndInstall(*request);
        }
    }

    // A run pinned with TSR_GAME_BUILD keeps its build.
    bool BuildPinned() const {
        const char* pinned = std::getenv(kPinnedBuildVariable);
        if (!pinned || !*pinned) {
            return false;
        }
        Log("game build pinned by %s=%s: installing is off", kPinnedBuildVariable, pinned);
        return true;
    }

    void StartInstall(const std::string& picked, const InstallRequest& request) {
        if (picked.empty() || BuildPinned()) {
            return;
        }
        install_failure_.Clear();
        incident_page_->SetAttempt(nullptr, CurrentReportFacts());
        outcome_ = std::make_shared<InstallResult>();
        InstallHooks hooks;
        hooks.replace_active = files_ == GameFileState::kValid;
        if (request.kind == PackageKind::kUpdateOfBase) {
            hooks.base = selected_base_;
        } else {
            completing_update_ = nullptr;
            selected_base_ = {request.source, PathFromUtf8(picked)};
        }
        if (StartInstallTask(install_, request, PathFromUtf8(picked), RootsOf(paths_), std::move(hooks), outcome_)) {
            ++install_attempts_;
            Log("installing the game from %s", picked.c_str());
        }
    }

    // Runs every frame so a finished install is picked up whichever page is open.
    void PollInstall() {
        if (std::shared_ptr<const IncidentPackage> report = incident_page_->TakeAttemptPackage()) {
            install_failure_.Offer(std::move(report));
        }
        if (install_.Finish() == trg::Task::State::kIdle) {
            return;
        }
        const std::shared_ptr<InstallResult> outcome = std::move(outcome_);
        if (!outcome) {
            return;
        }
        const InstallMessage message = DescribeInstall(*outcome);
        if (!outcome->recognition.empty()) {
            Log("%s", outcome->recognition.c_str());
        }
        if (outcome->ok()) {
            completing_update_ = nullptr;
            if (outcome->status == InstallStatus::kUpToDate) {
                Log("game already up to date: %s", outcome->detail.c_str());
            } else {
                Log("game installed: %zu files (%zu linked), %llu bytes", outcome->files, outcome->linked,
                    static_cast<unsigned long long>(outcome->bytes));
                for (const std::string& folder : outcome->kept) {
                    Log("files that are not part of the game were kept in %s", folder.c_str());
                }
                if (outcome->build) {
                    Log("final prepared build: %s (%s)", outcome->build->label, outcome->build->folder);
                }
            }
            paths_ = ActiveBuildPaths(RootsOf(paths_));
            Recheck();
            if (trophy_page_) {
                trophy_page_->Invalidate();
            }
            // The highest installed version always plays: installing an older update beside a newer one leaves the
            // newer one active, so say so instead of letting the player think it just started playing.
            const GameBuild* active = LastPreparedBuild(RootsOf(paths_));
            const bool stayed_on_newer = outcome->build && active && active != outcome->build;
            std::string status = std::string(message.title) + ". " + message.text;
            if (stayed_on_newer) {
                status += " " + std::string(active->label) + Tr(" remains the installed version that starts.");
            }
            launcher_->SetStatus(status, outcome->kept.empty() ? 6.0 : 15.0);
            RefreshPrompts();
            return;
        }
        if (outcome->status == InstallStatus::kWriteFailed || outcome->status == InstallStatus::kUnexpected) {
            paths_ = ActiveBuildPaths(RootsOf(paths_));
            Recheck();
        }
        if (outcome->status == InstallStatus::kCancelled) {
            Log("game install cancelled");
            launcher_->SetStatus(std::string(message.title) + ". " + message.text, 6.0);
            return;
        }
        for (const std::string& line : AttemptLogLines(*outcome, install_attempts_)) {
            std::printf("%s\n", line.c_str());
        }
        Log("game install failed: %s (%s)", message.title.c_str(), outcome->detail.c_str());
        // A refused update leaves the choice of another one for the same base game.
        completing_update_ = outcome->completing_update ? outcome->completing_update : completing_update_;
        const IncidentPage::Places places = IncidentPlaces();
        install_failure_.Show(message,
                              incident_page_->SetAttempt(ReportOfAttempt(*outcome, Utf8(places.running_log.filename())), CurrentReportFacts()),
                              places.logs_dir / "reports");
        launcher_->SetStatus(Tr("Install failed: ") + message.title, 8.0);
    }

    const Display* SelectedDisplay() const { return DisplayForSetting(displays_, settings_.GetInt(kMonitorKey, 1)); }

    void PageDisplay(trg::Ui& ui) {
        ui.Choice("Display mode", "Borderless Fullscreen fills the monitor. F11 switches while playing.", kDisplayModeKey,
                  "windowed", {{"windowed", "Windowed"}, {"borderless", "Borderless Fullscreen"}}, 2);
        WindowSizeRow(ui, SelectedDisplay());
        ui.Row("Monitor", kMonitorHelp);
        MonitorCombo();
        AspectRatioRow(ui, SelectedDisplay());
        TrueViewRow(ui);
        std::vector<trg::Option> renderers;
        for (const RendererChoice& choice : kRendererChoices) {
            renderers.push_back({std::string(choice.key), std::string(choice.name)});
        }
        ui.Combo("Renderer", kRendererHelp, kRendererKey, kDefaultRenderer, renderers);
        ui.Row("Graphics card", kGraphicsCardHelp);
        GraphicsCardControl(settings_, *graphics_, Renderer());
        ui.Toggle("VSync", kVSyncHelp, kVSyncKey, true, "Off", "On");
        std::vector<trg::Option> presentations;
        for (const PresentationChoice& choice : kPresentationChoices) {
            presentations.push_back({std::string(choice.key), std::string(choice.name)});
        }
        ui.Choice("Presentation", kPresentationHelp, kPresentationKey, kDefaultPresentation, presentations, 2);
        ui.Heading("Scaling and sharpening");
        ui.Toggle("Upscaling", kUpscaleHelp, kUpscaleKey, false, "Off", "FSR 1");
        ui.Toggle("Sharpening", kSharpenHelp, kSharpenKey, true, "Off", "On");
        ImGui::BeginDisabled(!settings_.GetBool(kSharpenKey, true));
        ui.SliderInt("Sharpening strength", "How strong the sharpening is.", kSharpenStrengthKey, 75, 0, 100, "%d%%", 5);
        ImGui::EndDisabled();
        ui.EndRows();
    }

    void MonitorCombo() {
        const int current = settings_.GetInt(kMonitorKey, 1);
        if (ImGui::BeginCombo("##monitor", MonitorLabel(current, displays_).c_str())) {
            for (int i = 1; i <= static_cast<int>(displays_.size()); ++i) {
                if (ImGui::Selectable(MonitorLabel(i, displays_).c_str(), i == current) && i != current) {
                    settings_.SetInt(kMonitorKey, i);
                }
            }
            ImGui::EndCombo();
        }
    }

    void PageGraphics(trg::Ui& ui) {
        const bool custom = !RestrictedToNativeResolution(build_);
        std::vector<const TsrResolution*> listed;
        for (const TsrResolution& resolution : tsr_resolutions) {
            if (custom || std::string_view(resolution.key) == kNativeResolution) {
                listed.push_back(&resolution);
            }
        }
        std::stable_sort(listed.begin(), listed.end(),
                         [](const TsrResolution* a, const TsrResolution* b) { return a->height < b->height; });
        std::vector<trg::Option> options;
        for (const TsrResolution* resolution : listed) {
            options.push_back({resolution->key, ResolutionLabel(*resolution)});
        }
        ui.Combo("Render resolution", kRenderResolutionHelp, kRenderResolutionKey, kNativeResolution, options);
        ui.Toggle("Anti-aliasing", kAntiAliasingHelp, kAntiAliasingKey, false, "Off", "SMAA");
        ui.Combo("Texture filtering", kAnisotropyHelp, kAnisotropyKey, "0",
                 {{"0", "Game"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}, {"16", "16x"}});
        ui.EndRows();
    }

    void PageGameplay(trg::Ui& ui) {
        TextLanguageRow(ui, settings_, languages_, *mods_page_);
        VoiceLanguageRow(ui);
        ui.Toggle("Skip Intro", kSkipIntroHelp, kSkipIntroKey, false, "Off", "On");
        ui.Toggle("Frame rate in title", kShowFpsTitleHelp, kShowFpsTitleKey, false, "Off", "On");
        ui.Toggle("Render resolution in title", kShowResolutionTitleHelp, kShowResolutionTitleKey, false, "Off", "On");
        ui.Toggle("Frame counter", kFrameCounterHelp, kShowFrameCounterKey, false, "Hidden", "Shown");
        if (kSeparateGameProcessAvailable) {
            ui.Toggle("Allow overlay programs", kAllowOverlayProgramsHelp, kAllowOverlayProgramsKey, false, "Off", "On");
        }
        ui.EndRows();
    }

    void PageCheats(trg::Ui& ui) { CheatsPage(ui, files_ == GameFileState::kValid ? build_ : nullptr); }

    void VoiceLanguageRow(trg::Ui& ui) {
        if (!build_) {
            return;
        }
        if (languages_.english_voices) {
            ui.Info("Voice Language", "Game settings");
            ui.Help(kVoicesGameSettingsHelp);
        } else {
            ui.Info("Voice Language", "Japanese");
            ui.Help(build_->english_voices ? kVoicesMissingHelp : kVoicesJapaneseOnlyHelp);
        }
    }

    std::string ControllersText() const {
        int count = 0;
        SDL_JoystickID* ids = SDL_WasInit(SDL_INIT_GAMEPAD) ? SDL_GetGamepads(&count) : nullptr;
        std::string names;
        for (int i = 0; ids && i < count; ++i) {
            const char* name = SDL_GetGamepadNameForID(ids[i]);
            names += (names.empty() ? "" : ", ") + std::string(name ? name : "Controller");
        }
        SDL_free(ids);
        return names.empty() ? "None connected. Xbox controllers work without setup." : names;
    }

    void PageControls(trg::Ui& ui) {
        ui.Info("Controller", ControllersText().c_str());
        ui.Row("Controller icons", kControllerIconsHelp);
        ControllerIconsCombo(ui);
        if (files_ == GameFileState::kValid && build_ && !xbox_available_) {
            ui.Help("Xbox icons are not available: the installed archives are not the ones the icons were made for.");
        }
        JapaneseMenuButtonsRow(ui);
        ui.Info("Keyboard", "Always on, together with the controller.");
        if (ui.ConfirmRow("Keyboard defaults", "Puts the keyboard controls and the port hotkeys back to their defaults.",
                          "Reset to defaults", "Put every key back to its default?", "Reset")) {
            ResetKeys(settings_);
            ui.SetStatus("Keys reset to defaults.");
        }
        if (ui.Section("Keyboard controls", true)) {
            ui.Help("Click a key, then press the new one. Esc cancels. A key can be used for more than one control.");
            for (int action = 0; action < TSR_KEY_FIRST_HOTKEY; ++action) {
                KeyRow(ui, static_cast<TsrKeyAction>(action));
            }
        }
        if (ui.Section("Port hotkeys", true)) {
            ui.Help("The Cheats menu opens and closes with its key. F1, or L3 + R3 on a controller, opens the Options menu, and F2 "
                    "the frame counter.");
            for (int action = TSR_KEY_FIRST_HOTKEY; action < TSR_KEY_COUNT; ++action) {
                KeyRow(ui, static_cast<TsrKeyAction>(action));
            }
        }
    }

    void KeyRow(trg::Ui& ui, TsrKeyAction action) {
        const std::string other = action == TSR_KEY_HOTKEY_CHEATS ? KeyTakenBy(settings_, action) : std::string();
        const std::string help = other.empty() ? std::string()
                                               : Tr("Also the key of ") + Tr(other) + Tr(", so it does not open the Cheats menu.");
        const std::optional<ImGuiKey> key = ui.KeyBindRow(Tr(tsr_key_actions[action].label), help.empty() ? nullptr : help.c_str(),
                                                          KeyDisplayName(SavedKey(settings_, action)));
        if (!key) {
            return;
        }
        if (const int scancode = ScancodeOf(*key)) {
            SetKey(settings_, action, scancode);
        } else {
            ui.SetStatus("That key cannot be used.");
        }
    }

    // The installed archives are the truth here; the setting only remembers the choice for the next install.
    void ControllerIconsCombo(trg::Ui& ui) {
        if (ui.TaskProgress(prompts_) || ui.TaskProgress(refresh_)) {
            return;
        }
        const bool ready = files_ == GameFileState::kValid && build_ && !install_.running();
        ImGui::BeginDisabled(!ready || mods_page_->running() || (!xbox_available_ && prompts_installed_ == PromptStyle::kPlayStation));
        const char* shown = ready ? PromptStyleLabel(prompts_installed_) : "Install the game first";
        if (ImGui::BeginCombo("##controller_icons", Tr(shown))) {
            for (const PromptStyle style : {PromptStyle::kPlayStation, PromptStyle::kXbox}) {
                const bool selected = style == prompts_installed_;
                if (ImGui::Selectable(Tr(PromptStyleLabel(style)), selected) && !selected) {
                    StartPrompts(style, false);
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
    }

    // Opening and parsing a CPK archive's table of contents is not cheap, and this checks every prompt archive twice
    // over (whether it holds the patch, and whether it still fits one); done here synchronously it was the launcher
    // freeze reported when switching game versions. It now runs on a worker thread, like installing and patching
    // already did; PollPromptsRefresh() applies the result once it lands, a frame or more later.
    void RefreshPrompts() {
        if (files_ != GameFileState::kValid || !build_) {
            prompts_installed_ = PromptStyle::kPlayStation;
            prompts_state_ = PromptState::kPlayStation;
            xbox_available_ = false;
            return;
        }
        if (refresh_.running()) {
            return; // already refreshing; the result in flight reflects the current files_/build_
        }
        refresh_outcome_ = std::make_shared<PromptRefreshResult>();
        refresh_.Start("Checking controller icons...",
                       [outcome = refresh_outcome_, app0 = paths_.app0, build = *build_](trg::Task&) {
                           outcome->state = InstalledPromptState(app0, build, XboxPromptsPatch(build));
                           const std::optional<BlockPatch> patch = ParseBlockPatch(XboxPromptsPatch(build));
                           outcome->xbox_available =
                               patch && PromptPatchFits(app0, build, *patch, &outcome->why, &outcome->unsupported);
                           return std::string();
                       });
    }

    // Runs every frame so a finished refresh is picked up whichever page is open.
    void PollPromptsRefresh() {
        if (refresh_.Finish() == trg::Task::State::kIdle) {
            return;
        }
        const std::shared_ptr<PromptRefreshResult> outcome = std::move(refresh_outcome_);
        if (!outcome) {
            return;
        }
        prompts_state_ = outcome->state;
        prompts_installed_ = prompts_state_ == PromptState::kXbox ? PromptStyle::kXbox : PromptStyle::kPlayStation;
        xbox_available_ = outcome->xbox_available;
        Log("controller icons: %s installed%s%s%s", PromptStyleKey(prompts_installed_),
            prompts_state_ == PromptState::kOther ? " (another patch)" : "", xbox_available_ ? "" : ", Xbox unavailable: ",
            xbox_available_ ? "" : outcome->why.c_str());
        std::string unsupported;
        for (const std::string& line : outcome->unsupported) {
            unsupported += line + '\n';
        }
        if (unsupported != unsupported_logged_) {
            for (const std::string& line : outcome->unsupported) {
                Log("%s", line.c_str());
            }
            unsupported_logged_ = std::move(unsupported);
        }
        ApplySavedPrompts();
    }

    // After an install or a version change: the archives follow the saved choice again.
    void ApplySavedPrompts() {
        if (files_ != GameFileState::kValid || !build_) {
            return;
        }
        const PromptStyle saved =
            ParsePromptStyle(settings_.Get(kControllerIconsKey, kPromptsPlayStation)).value_or(PromptStyle::kPlayStation);
        const PromptStyle wanted = xbox_available_ ? saved : PromptStyle::kPlayStation;
        const PromptState target = wanted == PromptStyle::kXbox ? PromptState::kXbox : PromptState::kPlayStation;
        if (target != prompts_state_) {
            Log("controller icons: applying the saved choice (%s)", PromptStyleKey(wanted));
            StartPrompts(wanted, true);
        }
    }

    void StartPrompts(PromptStyle style, bool restoring) {
        if (prompts_.running() || install_.running() || refresh_.running() || mods_page_->running() || !build_) {
            return; // refresh_ and the mods only read the same archives, but never alongside a write to them
        }
        prompts_restoring_ = restoring;
        prompts_requested_ = style;
        prompts_outcome_ = std::make_shared<PromptsResult>();
        const char* title = style == PromptStyle::kXbox ? "Switching to Xbox icons..." : "Restoring PlayStation icons...";
        const bool started = prompts_.Start(
            title, [outcome = prompts_outcome_, style, roots = RootsOf(paths_), build = *build_](trg::Task& task) {
                PatchHooks hooks;
                hooks.phase = [&task](const char* text) {
                    task.SetLabel(text);
                    task.Progress(0, 0);
                };
                hooks.progress = [&task](uint64_t done, uint64_t total) {
                    task.Progress(static_cast<long long>(done), static_cast<long long>(total));
                    return !task.cancelled();
                };
                *outcome = SetInstalledPromptStyle(roots, build, style, XboxPromptsPatch(build), hooks);
                if (outcome->ok) {
                    return std::string();
                }
                if (outcome->cancelled) {
                    return std::string("Cancelled");
                }
                return std::string(outcome->unsupported.empty() ? "Could not change the game files"
                                                                : "Controller icons are not available for this game version");
            });
        if (started) {
            Log("controller icons: switching to %s", PromptStyleKey(style));
        }
    }

    // Runs every frame so a finished change is picked up whichever page is open.
    void PollPrompts() {
        if (prompts_.Finish() == trg::Task::State::kIdle) {
            return;
        }
        const std::shared_ptr<PromptsResult> outcome = std::move(prompts_outcome_);
        if (!outcome) {
            return;
        }
        RefreshPrompts(); // async re-check, for eventual consistency; the message below uses what was just applied
        RefreshMods();
        if (outcome->ok) {
            Log("controller icons: %s (%s)", PromptStyleKey(prompts_requested_), outcome->detail.c_str());
            if (!prompts_restoring_ && !settings_.SaveNow({{kControllerIconsKey, PromptStyleKey(prompts_requested_)}})) {
                Log("could not save the controller icons setting");
            }
            launcher_->SetStatus(std::string(Tr("Controller icons: ")) + Tr(PromptStyleLabel(prompts_requested_)) + ".", 6.0);
            return;
        }
        Log("controller icons: %s: %s", outcome->cancelled ? "cancelled" : "failed", outcome->detail.c_str());
        for (const std::string& line : outcome->unsupported) {
            Log("%s", line.c_str());
        }
        const char* status = "Could not change the game files. See the log.";
        if (outcome->cancelled) {
            status = "Game files unchanged.";
        } else if (outcome->busy) {
            status = kGameFilesBusy;
        } else if (outcome->rollback_incomplete) {
            status = "Could not restore every game file. Please provide the log.";
        } else if (!outcome->unsupported.empty()) {
            status = "Controller icons are not available for this game version. Please provide the log.";
        }
        launcher_->SetStatus(status, 8.0);
    }

    std::filesystem::path UserDir() const { return PathFromUtf8(config_.user_dir ? config_.user_dir : "user"); }

    void PageTrophies(trg::Ui& ui) {
        trophy_page_->SetGame(files_ == GameFileState::kValid ? paths_.app0 : std::filesystem::path());
        trophy_page_->Draw(ui);
    }

    IncidentPage::Places IncidentPlaces() const {
        const std::filesystem::path logs = PathFromUtf8(config_.logs_dir ? config_.logs_dir : "logs");
        const std::filesystem::path running = config_.log_file ? PathFromUtf8(config_.log_file) : std::filesystem::path();
        return {logs, running, UserDir(), {InstallDir(), UserDir().parent_path(), logs.parent_path()},
                [](const std::string& line) { Log("%s", line.c_str()); }};
    }

    ReportFacts CurrentReportFacts() const {
        static const std::string operating_system = OperatingSystemText();
        const bool known = build_ && files_ == GameFileState::kValid;
        return {TSR_PORT_VERSION, known ? build_->label : "Not installed", known ? build_->version : "",
                known ? build_->title_id : "", known ? eboot_sha256_ : "", operating_system};
    }

    void PageBugReport(trg::Ui& ui) { incident_page_->Draw(ui, CurrentReportFacts()); }

    void PageAbout(trg::Ui& ui) {
        ui.SponsorCard(
            "This open source PC port is maintained and developed in my free time. If you enjoy the project and would "
            "like to support its continued development, you can sponsor my work on GitHub.",
            "Support is completely optional and helps support ongoing improvements and future projects.");
        ui.Paragraph("13 Sentinels: Aegis Rim for PlayStation 4, running on this PC through a native runtime. No game files "
                     "are included; the game runs from the user's own copy.");
        ui.Spacer(4);
        std::error_code ec;
        if (std::filesystem::is_directory(paths_.app0, ec)) {
            ui.FolderRow("Game files", "Where the prepared game is read from.", "Open game folder", Utf8(paths_.app0));
        }
        const std::filesystem::path user = PathFromUtf8(config_.user_dir ? config_.user_dir : "user");
        std::filesystem::create_directories(user, ec);
        ui.FolderRow("Saves and settings", "Settings, saves and caches.", "Open user folder", Utf8(user));
        if (ui.ButtonRow("Settings file", "Launcher choices stored as plain text.", "Show settings file") &&
            launcher_->Save()) {
            trg::OpenInFileManager(Utf8(std::filesystem::exists(settings_.file(), ec) ? settings_.file() : user));
        }
        if (ui.ConfirmRow("Reset settings", "Put the launcher and display settings back to their defaults.",
                          "Reset all settings", "Put every setting back to its default?", "Reset")) {
            ResetSettings(settings_);
            launcher_->SetStatus("Settings reset to defaults. Save or press Play to keep them.", 6.0);
            Log("settings reset to defaults (pending)");
        }
        ui.Heading("Diagnostics");
        ui.Toggle("Detailed logging", "Keeps logs for normal sessions. Crash diagnostics are always preserved.",
                  kDetailedLoggingKey, true);
        if (ui.ButtonRow("Logs folder", "Open the folder containing session and crash logs", "Open logs folder")) {
            OpenLogsFolder();
        }
#ifdef _WIN32
        const char* platform = "Windows x64";
#else
        const char* platform = "Linux x86-64";
#endif
        ui.InfoGrid({{"Port version", TSR_PORT_VERSION},
                     {"Game", InstalledGameName(files_, build_)},
                     {"Renderer", std::string(RendererName(settings_.Get(kRendererKey, kDefaultRenderer)))},
                     {"Platform", platform}});
        char libraries[96];
        std::snprintf(libraries, sizeof(libraries), "SDL %d.%d.%d  \xC2\xB7  Dear ImGui %s  \xC2\xB7  TRG Launcher %s",
                      SDL_VERSIONNUM_MAJOR(SDL_GetVersion()), SDL_VERSIONNUM_MINOR(SDL_GetVersion()),
                      SDL_VERSIONNUM_MICRO(SDL_GetVersion()), IMGUI_VERSION, TSR_TRG_LAUNCHER_VERSION);
        ui.Info("Libraries", libraries);
        ui.Link(kPortRepository, kPortUrl);
    }

    void OpenLogsFolder() {
        if (!config_.logs_dir || !*config_.logs_dir) {
            Log("could not open the logs folder: no logs directory is configured");
            launcher_->SetStatus("Could not open the logs folder.", 6.0);
            return;
        }
        std::error_code ec;
        std::filesystem::path folder = PathFromUtf8(config_.logs_dir);
        std::filesystem::create_directories(folder, ec);
        if (!std::filesystem::is_directory(folder, ec)) {
            Log("could not create the logs folder %s: %s", Utf8(folder).c_str(), ec.message().c_str());
            const std::filesystem::path parent = folder.parent_path();
            ec.clear();
            if (parent.empty() || !std::filesystem::is_directory(parent, ec)) {
                launcher_->SetStatus("Could not open the logs folder.", 6.0);
                return;
            }
            folder = parent;
        }
        trg::OpenInFileManager(Utf8(folder));
    }

    const TsrLauncherConfig& config_;
    const LauncherSeams& seams_;
    LauncherSettings& settings_;
    GamePaths paths_;
    GameFileState files_;
    const GameBuild* build_ = nullptr;
    std::string mixed_files_; // which installed file is from another build
    std::string eboot_sha256_; // as read: an alternate packaging of a build has its own
    LanguageSupport languages_;
    LauncherHost host_;
    TsrPng::Image header_art_image_;
    ImTextureID header_art_{};
    int header_art_width_ = 0;
    int header_art_height_ = 0;
    ImTextureID sponsor_icon_{};
    std::map<std::pair<PageId, int>, ImTextureID> page_icons_;
    float header_art_aspect_ = kHeaderArtAspect;
    std::vector<Display> displays_;
    std::unique_ptr<GraphicsDetection> graphics_;
    GraphicsPlayCheck graphics_play_;
    trg::Fonts fonts_;
    std::unique_ptr<trg::Launcher> launcher_;
    std::unique_ptr<trg::update::UpdateController> updater_;
    std::unique_ptr<TrophyPage> trophy_page_;
    std::unique_ptr<IncidentPage> incident_page_;
    std::unique_ptr<ModsPage> mods_page_;
    PlayGate play_;
    ProblemDialog problem_;
    PlacementTracker placement_;
    int frames_ = 0;
    double play_started_ = 0.0;
    size_t install_attempts_ = 0;
    std::shared_ptr<InstallResult> outcome_;
    trg::Task install_;
    std::shared_ptr<PromptsResult> prompts_outcome_;
    trg::Task prompts_;
    PromptStyle prompts_installed_ = PromptStyle::kPlayStation;
    PromptState prompts_state_ = PromptState::kPlayStation;
    bool xbox_available_ = false;
    bool prompts_restoring_ = false;
    PromptStyle prompts_requested_ = PromptStyle::kPlayStation;
    std::shared_ptr<PromptRefreshResult> refresh_outcome_;
    std::string unsupported_logged_; // the prompt asset lines last logged, so a refresh repeats nothing
    trg::Task refresh_;
    PackageBrowser browser_;
    InstallFailureNotice install_failure_;
    InstallPart selected_base_;                    // what the last Install game was given
    const GameBuild* completing_update_ = nullptr; // the update that can be installed together with it
    bool skip_finish_save_ = false;
    bool game_process_started_ = false;
};

TsrLauncherResult ExplainInWindow(const LauncherSeams& seams, LauncherSettings& settings, const char* topic,
                                  const char* cause, const char* advice, const char* headline = "") {
    LauncherHost host;
    HostOptions options;
    options.title = kPortTitle;
    options.width = 640;
    options.height = 300;
    options.min_width = 360;
    options.min_height = 220;
    options.create_renderer = seams.create_renderer;
    if (!host.Open(options)) {
        std::fprintf(stderr, "%s: %s %s\n", topic, cause, advice);
        return TSR_LAUNCHER_BLOCKED;
    }
    const trg::Fonts fonts = trg::LoadSystemFonts(18.0f);
    const trg::Theme theme = LauncherTheme();
    ProblemDialog dialog;
    dialog.Show(cause, advice, headline);
    host.BeginFrame();
    dialog.Draw(fonts, theme);
    host.EndFrame(theme.bg);
    host.Show();
    const auto shown = [&] {
        if (seams.frame_shown) {
            seams.frame_shown(nullptr, settings);
        }
    };
    shown();
    while (dialog.open() && host.PumpEvents()) {
        if (host.Minimized()) {
            SDL_Delay(30);
            continue;
        }
        host.BeginFrame();
        dialog.Draw(fonts, theme);
        host.EndFrame(theme.bg);
        shown();
    }
    return TSR_LAUNCHER_BLOCKED;
}

// Play without the launcher on screen: the same checks, explained in a window of its own. Nothing when the Vulkan
// renderer was chosen and cannot be used: the launcher then opens to say so.
std::optional<TsrLauncherResult> PlayOrExplain(const TsrLauncherConfig& config, const LauncherSeams& seams,
                                               LauncherSettings& settings, PlayAnswer& refusal) {
    char cause[320] = "", advice[320] = "";
    if (config.check_graphics && !config.check_graphics(cause, sizeof(cause), advice, sizeof(advice))) {
        return ExplainInWindow(seams, settings, "Graphics", cause, advice);
    }
    const TsrRenderer::Choice choice = TsrRenderer::ParseChoice(settings.Get(kRendererKey, kDefaultRenderer));
    if (UsesVulkan(choice)) {
        GraphicsDetection detection(DetectionOptions(settings, seams));
        GraphicsPlayCheck play;
        PlayAnswer answer = play.Request(detection, choice);
        if (play.waiting()) {
            detection.Wait();
            answer = play.Update(detection, choice);
        }
        if (answer.verdict == PlayVerdict::kRefuse) {
            refusal = std::move(answer);
            return std::nullopt;
        }
        LogRendererAtPlay(choice, answer);
        SetAutoSkipVulkan(answer.skip_vulkan);
    }
    if (!SeparateGameProcess(config, settings)) {
        return TSR_LAUNCHER_PLAY;
    }
    std::string error;
    if (StartGameProcess(config, error)) {
        return TSR_LAUNCHER_GAME_STARTED;
    }
    return ExplainInWindow(seams, settings, "Launcher", "Could not start the game.", error.c_str());
}

} // namespace
} // namespace tsr

extern "C" int tsr_gpu_probe_child(int argc, char** argv) {
    return tsr::RunGpuProbeChild(argc, argv, [](std::string_view token) {
        return TsrGpuProbe::Format(TsrGpuProbe::ProbeSystem(), token);
    });
}

extern "C" TsrLauncherResult tsr_launcher_run(const TsrLauncherConfig* config) {
    return tsr::RunLauncher(*config, {});
}

TsrLauncherResult tsr::RunLauncher(const TsrLauncherConfig& launched_with, const LauncherSeams& seams) {
    const TsrLauncherConfig* const config = &launched_with;
    GamePaths paths{PathFromUtf8(config->app0 ? config->app0 : ""), PathFromUtf8(config->image_dir ? config->image_dir : "")};
    if (FinishInterruptedInstalls(RootsOf(paths))) {
        const char* pinned = std::getenv(kPinnedBuildVariable);
        paths = pinned && *pinned ? paths : ActiveBuildPaths(RootsOf(paths));
        Log("an interrupted installation was put in order");
    }
    LauncherSettings settings(SettingsPath(*config));
    tsr_ui_language_start(Utf8(settings.file()).c_str());
    if (mods::RecoverMods(settings.file().parent_path() / mods::kModsFolder)) {
        Log("an interrupted change to the mods was put in order");
    }
    SetAutoSkipVulkan("");
    const GameCheck check = CheckAndLog(paths, seams);
    const bool ready = check.state == GameFileState::kValid;
    const bool show_setting = settings.GetBool(kShowLauncherKey, true);
    const bool shift = ShiftHeldAtStart() || config->force_show != 0;
    PlayAnswer refusal;
    bool refused = false;
    if (!LauncherWanted(ready, show_setting, shift, config->skip_once != 0)) {
        Log("skipped (show_launcher %s%s)", show_setting ? "on" : "off", config->skip_once ? ", skip requested" : "");
        if (const std::optional<TsrLauncherResult> result = PlayOrExplain(*config, seams, settings, refusal)) {
            return *result;
        }
        refused = true;
    }
    Log("settings file %s", Utf8(settings.file()).c_str());
    Log("opening: %s%s%s", ready ? "game ready" : "game files not ready", show_setting ? ", show_launcher on" : "",
        shift ? ", Shift held or --launcher" : "");

    LauncherApp app(*config, seams, settings, paths, check);
    if (refused) {
        app.Refuse(refusal);
    }
    Outcome outcome = Outcome::kRunning;
    if (!app.Run(outcome)) {
        std::fprintf(stderr, "Launcher: could not open its window; %s\n", ready ? "starting the game" : "game files are not ready");
        if (!ready) {
            return TSR_LAUNCHER_QUIT;
        }
        if (!refused) {
            if (const std::optional<TsrLauncherResult> result = PlayOrExplain(*config, seams, settings, refusal)) {
                return *result;
            }
        }
        return ExplainInWindow(seams, settings, "Graphics", refusal.cause.c_str(), refusal.advice.c_str(), kVulkanHeadline);
    }
    if (app.game_process_started()) {
        return TSR_LAUNCHER_GAME_STARTED;
    }
    return outcome == Outcome::kPlay ? TSR_LAUNCHER_PLAY : TSR_LAUNCHER_QUIT;
}
