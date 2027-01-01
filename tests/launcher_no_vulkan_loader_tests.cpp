// The product's loader.c run as a program: its normal entry, its detection process and its game process, its launcher on
// SDL's dummy driver over the test's Vulkan library. Its launcher, detection and GPU initialization calls come here first
// (CMakeLists.txt); the game ends at GPU initialization, before any game code. Part of the LauncherNoVulkan group.
#include "launcher_harness.h"

#include <set>

#include "game_process.h"
#include "graphics_probe.h"
#include "tsr_launcher.h"
#include "tsr_renderer.h"
#include "tsr_settings.h"
#include "tsrgpu.h"

using namespace fixture;
using namespace harness;
using namespace tsr;

extern "C" int tsr_loader_main(int argc, char** argv);
extern "C" int runtime_memory_prepare(void);

namespace {

constexpr char kLoader[] = "TSR_TEST_LOADER";
constexpr char kReport[] = "TSR_TEST_REPORT";
constexpr char kScript[] = "TSR_TEST_SCRIPT";
constexpr char kInstalled[] = "TSR_TEST_INSTALLED";
constexpr char kVariant[] = "TSR_TEST_VARIANT";
constexpr char kAppDir[] = "APPDIR";
constexpr char kLibraryPath[] = "LD_LIBRARY_PATH";

void Report(const std::string& text) {
    std::ofstream file(PathFromUtf8(Variable(kReport)), std::ios::app | std::ios::binary);
    file << CurrentProcessNumber() << ' ' << text << '\n';
}

// The defect of counterproof 206: the detection process started as the program itself.
class PlainChild final : public ProbeProcess {
public:
    explicit PlainChild(std::vector<std::string> arguments) : arguments_(std::move(arguments)) {}
    bool Start(const std::string&) override {
        const Environment defect(kVariant, std::nullopt);
        const Environment script(kScript, std::string("quit"));
        RunProgram(arguments_);
        return false;
    }
    bool WaitExit(std::chrono::milliseconds) override { return true; }
    void Kill() override {}
    std::uint32_t ExitCode() const override { return 0; }
    const std::string& Output() const override { return output_; }

private:
    std::vector<std::string> arguments_;
    std::string output_;
};

// ----------------------------------------------------------- the program ---

struct Game {
    TempFolder folder;
    fs::path image = folder.path() / "image", app0 = folder.path() / "app0", user = folder.path() / "user",
             logs = folder.path() / "logs", report = folder.path() / "report.txt";
    Environment loader{kLoader, std::string("1")}, reported{kReport, Utf8(report)};

    Game() {
        for (const fs::path& made : {image, app0, user, logs}) {
            fs::create_directories(made);
        }
        Write(image / "content.bin", std::string("TSRCONT1\1", 9) + std::string(19, '\0'));
        Write(image / "boot.bin", BootImage());
    }

    // The smallest image the loader accepts: one empty segment of one module, nothing imported.
    static std::string BootImage() {
        constexpr std::uint64_t kSize = 0x4000;
        std::string boot = "TSRBOOT1";
        const std::uint64_t fields[] = {kSize, 0, 1, 0, 0, 0,      // size, entry, segments, relocations, imports, flags
                                        0, 0, 0, 0, 0,             // process parameters, main TLS
                                        1, 0, kSize, 0, 0, 0, 0, 0, // one module
                                        0,                         // bindings
                                        0, kSize, 5};              // one segment
        for (const std::uint64_t field : fields) {
            for (int byte = 0; byte < 8; ++byte) {
                boot += static_cast<char>(field >> (8 * byte));
            }
        }
        return boot + std::string(kSize, '\0');
    }

    void Set(const char* key, const std::string& value) {
        LauncherSettings settings(user / "tsr.ini");
        settings.Set(key, value);
        settings.Save();
    }

    int Run(const std::vector<std::string>& options = {}, const char* script = "quit") {
        const Environment scripted(kScript, std::string(script));
        std::vector<std::string> arguments{Utf8(CurrentExecutablePath()), Utf8(image / "boot.bin"), "--app0", Utf8(app0),
                                           "--user", Utf8(user), "--logs", Utf8(logs)};
        arguments.insert(arguments.end(), options.begin(), options.end());
        return RunProgram(arguments);
    }

    std::string Reported() const { return Read(report); }
    size_t Times(std::string_view what) const { return Count(Reported(), what); }
    // The processes whose report holds `what`.
    std::set<std::string> Processes(std::string_view what) const {
        std::set<std::string> processes;
        const std::string text = Reported();
        for (size_t start = 0, end; (end = text.find('\n', start)) != std::string::npos; start = end + 1) {
            const std::string_view line = std::string_view(text).substr(start, end - start);
            if (line.find(what) != std::string_view::npos) {
                processes.emplace(line.substr(0, line.find(' ')));
            }
        }
        return processes;
    }
};

// ------------------------------------------------- 141-150 the entries ---

void NormalEntry() {
    Game game;
    const FakeVulkan vulkan("good");
    CHECK(game.Run() == 0);
    CHECK(game.Times(" launcher\n") == 1 && game.Times(" shown\n") == 1 && game.Times(" gpu ") == 0);
}

void DetectionEntry() {
    Game game;
    const FakeVulkan vulkan("good");
    ChildProbe child;
    std::atomic<bool> cancel{false};
    const ProbeResult result = RunProbe(child, MakeProbeToken(), 10s, cancel);
    CHECK(result.end == ProbeEnd::kAnswered && result.report.usable());
    CHECK(game.Reported().empty()); // neither the launcher nor the game started there
}

void SkippingTheLauncher() {
    Game game;
    game.Set(kRendererKey, "opengl");
    const FakeVulkan vulkan("hang");
    CHECK(game.Run({"--tsr-skip-launcher"}) == 0);
    CHECK(game.Times(" shown\n") == 0);
    CHECK(game.Times("gpu renderer=OpenGL asked=0 vulkan=0") == 1);
}

void UnknownOption() {
    Game game;
    CHECK(game.Run({"--no-such-option"}) == 1);
    CHECK(game.Reported().empty());
}

void GameProcessMode() {
    Game game;
    game.Set(kRendererKey, TsrRenderer::Direct3D11Available ? "d3d11" : "opengl");
    const FakeVulkan vulkan("hang");
    CHECK(game.Run({"--tsr-game"}) == 0);
    CHECK(game.Times(" launcher\n") == 0 && game.Times("asked=0 vulkan=0") == 1);
    CHECK(game.Times(TsrRenderer::Direct3D11Available ? "renderer=Direct3D 11" : "renderer=OpenGL") == 1);
}

void PlayWithoutVulkanRenderers() {
    const FakeVulkan vulkan("hang");
    std::vector<std::pair<const char*, const char*>> renderers{{"opengl", "renderer=OpenGL "}};
    if (TsrRenderer::Direct3D11Available) {
        renderers.emplace_back("d3d11", "renderer=Direct3D 11 via ANGLE ");
    }
    for (const auto& [setting, started] : renderers) {
        Game game;
        game.Set(kRendererKey, setting);
        CHECK(game.Run({}, "play") == 0);
        CHECK(game.Times(started) == 1 && game.Times("asked=0 vulkan=0") == 1);
    }
}

// Auto's choice made in the launcher reaches the game, also when Vulkan would answer by then.
bool FallbackStands(const char* defect) {
    Game game;
    game.Set(kRendererKey, "auto");
    const FakeVulkan vulkan("incompatible-driver");
    const Environment injected(kVariant, std::string(defect));
    CHECK(game.Run({}, "play") == 0);
    CHECK(game.Times("returned vulkan=0") == 1);
    return game.Times("renderer=OpenGL asked=0 vulkan=0 skip=No Vulkan graphics driver was found.") == 1;
}

void AutoFallbackReachesTheGame() {
    CHECK(FallbackStands("recovers"));
}

void UsableVulkanReachesTheGame() {
    Game game;
    game.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("good");
    CHECK(game.Run({}, "play") == 0);
    CHECK(game.Times("returned vulkan=0") == 1); // the launcher's process never loaded it
    CHECK(game.Times("gpu renderer=Vulkan asked=0") == 1);
}

void MissingGameOpensTheLauncher() {
    Game game;
    const Environment missing(kInstalled, std::string("0"));
    const FakeVulkan vulkan("good");
    CHECK(game.Run({"--tsr-skip-launcher"}) == 0);
    CHECK(game.Times(" shown\n") == 1 && game.Times(" gpu ") == 0);
}

void OverlayPrograms() {
    Game game;
    game.Set(kRendererKey, "opengl");
    game.Set(kAllowOverlayProgramsKey, "1");
    const FakeVulkan vulkan("hang");
    CHECK(game.Run({}, "play") == 0);
    CHECK(Eventually([&] { return game.Times(" gpu ") == 1; }));
    CHECK(game.Times(" launcher\n") == 1);
    // Windows starts the game as a process of its own, which does not open the launcher again.
#ifdef _WIN32
    CHECK(game.Processes(" gpu ") != game.Processes(" launcher"));
#else
    CHECK(game.Processes(" gpu ") == game.Processes(" launcher"));
#endif
}

// The launcher leaves the AppImage's libraries to this program only: its detection finds them, a browser does not.
void MountHiddenFromOtherPrograms() {
    Game game;
    game.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("good");
    const std::string mount = Utf8(game.folder.path() / "mount"), given = mount + "/usr/lib/compat:/opt/keep";
    const Environment app_dir(kAppDir, mount), library(kLibraryPath, given);
    CHECK(game.Run({}, "play") == 0);
    CHECK(game.Processes(" started=[" + given + "]").size() >= 2);
    CHECK(game.Processes(" started=") == game.Processes(" started=[" + given + "]"));
#ifdef _WIN32
    const std::string left = given;
#else
    const std::string left = "/opt/keep";
#endif
    CHECK(game.Times(" launcher\n") == 1 && game.Times(" library=[" + left + "]\n") == 1);
}

// -------------------------------------------------- 206-207 counterproofs ---

bool OneLauncherProcess(const char* defect) {
    Game game;
    game.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("good");
    const Environment injected(kVariant, std::string(defect));
    CHECK(game.Run({}, "play") == 0);
    return game.Processes(" launcher").size() == 1;
}

void LauncherInsideTheDetection() {
    CHECK(OneLauncherProcess(""));
    CHECK(!OneLauncherProcess("plain-child"));
}

void VulkanAskedAgainAfterFallback() {
    CHECK(FallbackStands(""));
    CHECK(!FallbackStands("lost-decision"));
}

const Scenario kScenarios[] = {
    {141, "loader: the normal entry opens the launcher and Quit ends it", NormalEntry},
    {142, "loader: the detection entry only detects", DetectionEntry},
    {143, "loader: --tsr-skip-launcher goes to the game without a window", SkippingTheLauncher},
    {144, "loader: an unknown option starts nothing", UnknownOption},
    {145, "loader: the game process opens no launcher", GameProcessMode},
    {146, "loader: PLAY with OpenGL or Direct3D 11 never asks Vulkan", PlayWithoutVulkanRenderers},
    {147, "loader: Auto's fallback stands in the game", AutoFallbackReachesTheGame},
    {148, "loader: PLAY with usable Vulkan reaches the game's renderer", UsableVulkanReachesTheGame},
    {149, "loader: missing game files open the launcher anyway", MissingGameOpensTheLauncher},
    {150, "loader: overlay programs get a game process that opens no launcher", OverlayPrograms},
    {206, "counterproof: the launcher started inside the detection process", LauncherInsideTheDetection},
    {207, "counterproof: Vulkan asked again after the fallback to OpenGL", VulkanAskedAgainAfterFallback},
    {225, "loader: programs it opens do not search the AppImage, its detection does", MountHiddenFromOtherPrograms},
};

} // namespace

// ------------------------------------------------------- the loader's calls ---

extern "C" int tsr_test_probe_child(int argc, char** argv) {
    if (!Variable(kAppDir).empty()) {
        Report("started=[" + Variable(kLibraryPath) + "]");
    }
    return ProbeChild(argc, argv);
}

// A failure would raise the product's message box: the test ends instead.
extern "C" int tsr_test_memory_prepare(void) {
    if (runtime_memory_prepare()) {
        std::_Exit(3);
    }
    return 0;
}

extern "C" TsrLauncherResult tsr_test_launcher_run(const TsrLauncherConfig* config) {
    Report("launcher");
    if (!Variable(kAppDir).empty()) {
        Report("library=[" + Variable(kLibraryPath) + "]");
    }
    const std::string script = Variable(kScript), defect = Variable(kVariant);
    LauncherSeams seams;
    seams.check_game = [](const GamePaths&) {
        GameCheck check;
        check.state = Variable(kInstalled) == "0" ? GameFileState::kMissing : GameFileState::kValid;
        check.build = &SupportedBuilds().front();
        return check;
    };
    seams.probe_timeout = 6s;
    if (defect == "plain-child") {
        const std::vector<std::string> arguments{
            Utf8(CurrentExecutablePath()), Utf8(PathFromUtf8(config->image_dir) / "boot.bin"), "--app0", config->app0,
            "--user", config->user_dir, "--logs", config->logs_dir};
        seams.spawn_probe = [arguments]() -> std::unique_ptr<ProbeProcess> {
            return std::make_unique<PlainChild>(arguments);
        };
    }
    int frames = 0;
    const auto start = std::chrono::steady_clock::now();
    seams.frame_shown = [&](trg::Launcher*, trg::SettingsStore&) {
        if (++frames == 1) {
            Report("shown");
            if (script == "play") {
                Press(SDLK_RETURN, SDL_SCANCODE_RETURN);
            }
        } else if ((script == "quit" && frames == 3) || std::chrono::steady_clock::now() - start > 20s) {
            Close();
        }
    };
    const TsrLauncherResult result = RunLauncher(*config, seams);
    Report(std::string("returned vulkan=") + (VulkanLoadedHere() ? "1" : "0"));
    if (defect == "recovers") {
        SetVariable(kModeVariable, "good");
    } else if (defect == "lost-decision") {
        SetVariable(TsrGpuProbe::kAutoSkipVulkanVariable, "");
    }
    return result;
}

// The game's renderer selection as tsrgpu_init makes it, then the end of the process.
extern "C" int tsr_test_gpu_init(const TsrGpuConfig* config) {
    TsrSettings::Load(config->settings_file);
    int asked = 0;
    const TsrRenderer::Backend backend = TsrGpuProbe::SelectRenderer([&asked](std::string& problem) {
        ++asked;
        const std::string library = Variable(kLibraryVariable);
        const TsrGpuProbe::Report report = TsrGpuProbe::ProbeSystem(library.empty() ? nullptr : library.c_str());
        problem = report.cause;
        return report.usable();
    });
    Report(std::string("gpu renderer=") + TsrRenderer::BackendName(backend) + " asked=" + std::to_string(asked) +
           " vulkan=" + (VulkanLoadedHere() ? "1" : "0") + " skip=" + Variable(TsrGpuProbe::kAutoSkipVulkanVariable));
    std::_Exit(0);
}

int main(int argc, char** argv) {
    if (!Variable(kLoader).empty()) {
        return tsr_loader_main(argc, argv);
    }
    fixture::TempFolder folder;
    PrepareEnvironment(folder.path() / "release.json");
    return RunScenarios("launcher_no_vulkan_loader_tests", kScenarios);
}
