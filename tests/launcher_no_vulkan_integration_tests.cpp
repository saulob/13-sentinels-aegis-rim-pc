// The real launcher and its window host on SDL's dummy video driver, over the test's Vulkan library in real detection
// processes. Nothing is shown; the game files are said to be there. Part of the LauncherNoVulkan group.
#include "launcher_harness.h"

#include "host.h"
#include "launcher_renderer.h"
#include "startup_phase.h"
#include "tsr_png.h"

using namespace fixture;
using namespace harness;
using namespace tsr;

namespace {

constexpr char kHeadline[] = "The Vulkan renderer cannot start the game.";
constexpr char kNoDriver[] = "No Vulkan graphics driver was found.";
#ifdef _WIN32
constexpr bool kOnWindows = true;
#else
constexpr bool kOnWindows = false;
#endif

// The product's process, remembering which one it was.
class Tracked final : public ProbeProcess {
public:
    explicit Tracked(std::uint64_t& id) : id_(id) {}
    bool Start(const std::string& token) override {
        const bool started = child_.Start(token);
        id_ = child_.process_id();
        return started;
    }
    bool WaitExit(std::chrono::milliseconds wait) override { return child_.WaitExit(wait); }
    void Kill() override { child_.Kill(); }
    std::uint32_t ExitCode() const override { return child_.ExitCode(); }
    const std::string& Output() const override { return child_.Output(); }

private:
    ChildProbe child_;
    std::uint64_t& id_;
};

// Press Enter in the first frame, leave when `until` says so.
FrameScript PlayThen(std::function<bool(const Frame&)> until = {}) {
    return [until](const Frame& frame) {
        if (frame.number == 1) {
            frame.Enter();
        } else if (until && until(frame)) {
            frame.Quit();
        }
    };
}

// ------------------------------------------- 121-140 the launcher itself ---

void FirstFrameBeforeDetection() {
    Lab lab;
    const FakeVulkan vulkan("good");
    bool clean = false;
    const Outcome run = lab.Launch([&](const Frame& frame) {
        if (frame.number == 1) {
            clean = lab.spawned == 0 && !VulkanLoadedHere();
        } else if (lab.spawned > 0) {
            frame.Quit();
        }
    });
    CHECK(run.video == "dummy" && !run.stuck);
    CHECK(clean);
    CHECK(run.Before("first frame presented", "graphics detection started"));
    CHECK(lab.spawned == 1 && run.result == TSR_LAUNCHER_QUIT);
}

void AnswerReachesTheLauncher() {
    Lab lab;
    const FakeVulkan vulkan("good");
    const Outcome run = lab.Launch([](const Frame& frame) {
        if (frame.number == 1) {
            frame.Page("Display");
            frame.Tall();
        } else if (frame.Said("Sim GPU")) {
            frame.Quit();
        }
    });
    CHECK(!run.stuck && run.Logged("graphics detection answered") == 1);
    CHECK(run.Logged("graphics device \"Sim GPU\"") == 1);
    CHECK(!VulkanLoadedHere());
}

void ListHoldsTheUsableCard() {
    Lab lab;
    const FakeVulkan vulkan("hybrid");
    std::string shown;
    const Outcome run = lab.Launch([&](const Frame& frame) {
        if (frame.number == 1) {
            frame.Page("Display");
            frame.Tall();
        } else if (frame.Said("Discrete Card")) {
            shown = screen_text;
            frame.Quit();
        }
    });
    CHECK(!run.stuck && !shown.empty());
    CHECK(shown.find("Detecting graphics cards") == std::string::npos);
    CHECK(run.Logged("lacks nullDescriptor") == 1);
}

void PlayOpenGl() {
    Lab lab;
    lab.Set(kRendererKey, "opengl");
    lab.seams.probe_timeout = 60s;
    const FakeVulkan vulkan("hang");
    const Outcome run = lab.Launch(PlayThen());
    CHECK(run.result == TSR_LAUNCHER_PLAY && !run.stuck && run.seconds < 30.0);
    CHECK(lab.spawned == 0 && !VulkanLoadedHere());
    CHECK(run.Logged("settings saved, starting the game") == 1);
}

void PlayDirect3d11() {
    Lab lab;
    lab.Set(kRendererKey, "d3d11");
    const FakeVulkan vulkan(kOnWindows ? "hang" : "good");
    const Outcome run = lab.Launch(PlayThen());
    CHECK(run.result == TSR_LAUNCHER_PLAY && !run.stuck);
    // Linux has no Direct3D 11: a setting carried over from Windows is read as Vulkan there.
    CHECK(lab.spawned == (kOnWindows ? 0 : 1));
}

void PlayUsableVulkan() {
    Lab lab;
    lab.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("good");
    const Outcome run = lab.Launch(PlayThen());
    CHECK(run.result == TSR_LAUNCHER_PLAY && !run.stuck);
    CHECK(lab.spawned == 1 && run.Logged("renderer configured vulkan") == 1);
    CHECK(Variable(TsrGpuProbe::kAutoSkipVulkanVariable).empty());
}

void RefusedVulkanIsExplained() {
    Lab lab;
    lab.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("incompatible-driver");
    std::string dialog;
    const Outcome run = lab.Launch(PlayThen([&](const Frame& frame) {
        if (!frame.Said(kHeadline)) {
            return false;
        }
        dialog = screen_text;
        return true;
    }));
    CHECK(!run.stuck && run.result == TSR_LAUNCHER_QUIT);
    CHECK(dialog.find(kNoDriver) != std::string::npos);
    CHECK(dialog.find("You can also choose OpenGL") != std::string::npos);
    CHECK(run.Logged("PLAY refused for the Vulkan renderer") == 1 && run.Logged("starting the game") == 0);
}

void DialogClosesAndStays() {
    Lab lab;
    lab.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("incompatible-driver");
    int closed_at = 0;
    bool shown_again = false;
    const Outcome run = lab.Launch(PlayThen([&](const Frame& frame) {
        if (!closed_at && frame.Said(kHeadline)) {
            frame.Enter();
            closed_at = frame.number;
        }
        if (closed_at && frame.number > closed_at + 20) {
            shown_again = frame.Said(kHeadline);
            return true;
        }
        return false;
    }));
    CHECK(!run.stuck && closed_at > 0 && !shown_again);
    // The key that closed the dialog did not press PLAY again.
    CHECK(lab.spawned == 1 && run.Logged("PLAY refused") == 1);
}

void AnotherRendererAfterRefusal() {
    Lab lab;
    lab.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("incompatible-driver");
    int step = 0, at = 0;
    const Outcome run = lab.Launch(PlayThen([&](const Frame& frame) {
        if (step == 0 && frame.Said(kHeadline)) {
            frame.Enter();
            step = 1, at = frame.number;
        } else if (step == 1 && frame.number > at + 5 && !frame.Said(kHeadline)) {
            frame.settings.Set(kRendererKey, "opengl"); // as the Renderer list does
            frame.Enter();
            step = 2;
        }
        return false;
    }));
    CHECK(!run.stuck && step == 2 && run.result == TSR_LAUNCHER_PLAY);
    CHECK(lab.Setting(kRendererKey) == "opengl" && lab.spawned == 1);
}

void AutoStartsWithoutVulkan() {
    Lab lab;
    lab.Set(kRendererKey, "auto");
    const FakeVulkan vulkan("incompatible-driver");
    const Outcome run = lab.Launch(PlayThen());
    CHECK(run.result == TSR_LAUNCHER_PLAY && !run.stuck);
    CHECK(Variable(TsrGpuProbe::kAutoSkipVulkanVariable) == kNoDriver);
    CHECK(run.Logged("renderer configured auto, using OpenGL") == 1 && run.Logged("PLAY refused") == 0);
}

void CloseWhileDetectionHangs() {
    Lab lab;
    lab.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("hang");
    std::uint64_t child = 0;
    lab.seams.spawn_probe = [&child] { return std::make_unique<Tracked>(child); };
    lab.seams.probe_timeout = 60s;
    const Outcome run = lab.Launch(PlayThen([&](const Frame& frame) { return frame.seconds > 1.5; }));
    CHECK(run.result == TSR_LAUNCHER_QUIT && !run.stuck && run.seconds < 30.0);
    CHECK(child != 0 && Eventually([&] { return !Running(child); }));
    CHECK(lab.Markers() == 0 && run.Logged("starting the game") == 0);
}

void NormalCloseLeavesNothing() {
    Lab lab;
    const FakeVulkan vulkan("good");
    int markers_while_open = -1;
    const Outcome run = lab.Launch([&](const Frame& frame) {
        if (frame.number == 1) {
            frame.Page("Display");
            frame.Tall();
        } else if (frame.Said("Sim GPU")) {
            markers_while_open = lab.Markers();
            frame.Quit();
        }
    });
    CHECK(!run.stuck && markers_while_open == 0);
    CHECK(lab.Markers() == 0);
}

void HiddenLauncherRefusedOpens() {
    Lab lab;
    lab.Set(kRendererKey, "vulkan");
    lab.Set(kShowLauncherKey, "0");
    const FakeVulkan vulkan("incompatible-driver");
    const Outcome run = lab.Launch([](const Frame& frame) {
        if (frame.launcher && frame.Said(kHeadline)) {
            frame.Quit();
        }
    });
    CHECK(!run.stuck && run.result == TSR_LAUNCHER_QUIT);
    CHECK(run.Logged("skipped (show_launcher off") == 1 && run.Logged("PLAY refused") == 1);
}

void HiddenLauncherWithoutVulkan() {
    Lab lab;
    lab.Set(kRendererKey, "opengl");
    lab.Set(kShowLauncherKey, "0");
    const FakeVulkan vulkan("hang");
    const Outcome run = lab.Launch([](const Frame&) {});
    CHECK(run.result == TSR_LAUNCHER_PLAY && run.frames == 0);
    CHECK(lab.spawned == 0 && SDL_WasInit(SDL_INIT_VIDEO) == 0);
}

void RowExplainsAMissingDriver() {
    Lab lab;
    const FakeVulkan vulkan("incompatible-driver");
    std::string shown;
    const Outcome run = lab.Launch([&](const Frame& frame) {
        if (frame.number == 1) {
            frame.Page("Display");
            frame.Tall();
        } else if (frame.Said(kNoDriver)) {
            shown = screen_text;
            frame.Quit();
        }
    });
    CHECK(!run.stuck && shown.find("Try again") != std::string::npos);
}

void InterruptedDetectionIsSkipped() {
    Lab lab;
    const FakeVulkan vulkan("good");
    const fs::path left = InstanceMarkers(lab.user(), kProbeMarkerName).PathOf({0x7ffffffe, 1});
    Write(left, "pending\n");
    std::string shown;
    const Outcome run = lab.Launch([&](const Frame& frame) {
        if (frame.number == 1) {
            frame.Page("Display");
            frame.Tall();
        } else if (frame.seconds > 1.5) {
            shown = screen_text;
            frame.Quit();
        }
    });
    CHECK(lab.spawned == 0 && run.Logged("did not finish") == 1);
    CHECK(shown.find("Not checked") != std::string::npos && !Exists(left));
}

void CrashedDetectionIsExplained() {
    Lab lab;
    lab.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("crash");
    std::string dialog;
    const Outcome run = lab.Launch(PlayThen([&](const Frame& frame) {
        if (!frame.Said(kHeadline)) {
            return false;
        }
        dialog = screen_text;
        return true;
    }));
    CHECK(!run.stuck && dialog.find("stopped while Vulkan was being checked") != std::string::npos);
    CHECK(lab.Markers() == 1); // the next start does not ask on its own
}

void HungDetectionDoesNotStopFrames() {
    Lab lab;
    lab.Set(kRendererKey, "vulkan");
    lab.seams.probe_timeout = 1500ms;
    const FakeVulkan vulkan("hang");
    std::string dialog;
    const Outcome run = lab.Launch(PlayThen([&](const Frame& frame) {
        if (!frame.Said(kHeadline)) {
            return false;
        }
        dialog = screen_text;
        return true;
    }));
    CHECK(!run.stuck && dialog.find("did not answer the Vulkan check in time") != std::string::npos);
    CHECK(run.longest_gap < 0.75 && run.frames > 20);
}

int NoGraphics(char* cause, size_t cause_size, char* advice, size_t advice_size) {
    std::snprintf(cause, cause_size, "This processor cannot run the game.");
    std::snprintf(advice, advice_size, "Nothing can be changed.");
    return 0;
}

void ExplainedWithoutTheLauncher() {
    Lab lab;
    lab.Set(kShowLauncherKey, "0");
    lab.check_graphics = NoGraphics;
    bool alone = true, said = false;
    const Outcome run = lab.Launch([&](const Frame& frame) {
        alone &= !frame.launcher;
        if (frame.Said("This processor cannot run the game.")) {
            said = true;
            frame.Enter();
        }
    });
    CHECK(run.result == TSR_LAUNCHER_BLOCKED && !run.stuck);
    CHECK(alone && said && lab.spawned == 0);
}

void OpenedAgain() {
    Lab lab;
    const FakeVulkan vulkan("good");
    for (int start = 0; start < 3; ++start) {
        const Outcome run = lab.Launch([](const Frame& frame) {
            if (frame.number == 3) {
                frame.Quit();
            }
        });
        CHECK(!run.stuck && run.frames >= 3 && run.result == TSR_LAUNCHER_QUIT);
    }
    CHECK(lab.Markers() == 0 && SDL_WasInit(0) == 0);
}

void EveryRecognizedBuild() {
    CHECK(SupportedBuilds().size() >= 9);
    const FakeVulkan vulkan("incompatible-driver");
    for (const GameBuild& build : SupportedBuilds()) {
        Lab lab;
        lab.build = &build;
        lab.Set(kRendererKey, "auto");
        const Outcome run = lab.Launch(PlayThen());
        CHECK(run.result == TSR_LAUNCHER_PLAY && !run.stuck);
        CHECK(Variable(TsrGpuProbe::kAutoSkipVulkanVariable) == kNoDriver);
    }
}

// ----------------------------------------------- 151-165 the window host ---

struct Renderers {
    std::vector<std::string> tried;
    std::function<SDL_Renderer*(SDL_Window*, const char*)> make = [](SDL_Window* window, const char* name) {
        return SDL_CreateRenderer(window, name);
    };
    HostOptions Options(const fs::path& markers = {}) {
        HostOptions options;
        options.title = "test";
        options.width = 640;
        options.height = 480;
        options.min_width = 320;
        options.min_height = 240;
        options.renderer_marker_folder = markers;
        options.create_renderer = [this](SDL_Window* window, const char* name) {
            tried.emplace_back(name);
            return make(window, name);
        };
        return options;
    }
};

void DrawSomething(LauncherHost& host, const char* capture = nullptr) {
    host.BeginFrame();
    ImGui::Begin("frame");
    ImGui::TextUnformatted("The launcher draws in memory.");
    ImGui::End();
    host.EndFrame(ImVec4(0.0f, 0.0f, 0.0f, 1.0f), capture);
}

bool NothingLeft() {
    return SDL_WasInit(0) == 0 && ImGui::GetCurrentContext() == nullptr;
}

void HostOpens() {
    Renderers renderers;
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options()));
    CHECK(std::string_view(SDL_GetCurrentVideoDriver()) == "dummy");
    CHECK(ImGui::GetCurrentContext() != nullptr && OnlyWindow() != nullptr);
    CHECK(std::string_view(SDL_GetRendererName(SDL_GetRenderer(OnlyWindow()))) == "software");
    host.Close();
    CHECK(NothingLeft());
}

TsrPng::Image Captured(const fs::path& file) {
    const std::string bytes = Read(file);
    TsrPng::Image image;
    REQUIRE(TsrPng::DecodeRgba(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(), image));
    return image;
}

size_t Lit(const TsrPng::Image& image) {
    size_t lit = 0;
    for (size_t i = 0; i + 3 < image.rgba.size(); i += 4) {
        lit += image.rgba[i] > 128 && image.rgba[i + 1] > 128;
    }
    return lit;
}

void FirstFrameInMemory() {
    TempFolder folder;
    Renderers renderers;
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options()));
    DrawSomething(host); // a new window is sized by its first frame
    const std::string file = Utf8(folder.path() / "frame.png");
    DrawSomething(host, file.c_str());
    const TsrPng::Image image = Captured(file);
    CHECK(image.width >= 320 && image.height >= 240);
    CHECK(Lit(image) > 50 && Lit(image) < static_cast<size_t>(image.width) * image.height / 2);
}

void SoftwareFirstOnWindows() {
    Renderers renderers;
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options()));
    if (kOnWindows) {
        CHECK(renderers.tried == std::vector<std::string>{"software"});
    } else {
        CHECK(!renderers.tried.empty() && renderers.tried.front() == "opengl");
        CHECK(renderers.tried.back() == "software");
    }
}

void NoRendererAtAll() {
    TempFolder folder;
    Renderers renderers;
    renderers.make = [](SDL_Window*, const char*) -> SDL_Renderer* { return nullptr; };
    LauncherHost host;
    CHECK(!host.Open(renderers.Options(folder.path())));
    CHECK(!renderers.tried.empty() && renderers.tried.back() == "software");
    CHECK(NothingLeft() && fs::is_empty(folder.path()));
}

void RefusedBySdl() {
    Renderers renderers;
    renderers.make = [](SDL_Window* window, const char*) { return SDL_CreateRenderer(window, "no-such-renderer"); };
    LauncherHost host;
    CHECK(!host.Open(renderers.Options()));
    CHECK(NothingLeft());
}

// The dummy driver has no OpenGL: on Linux the accelerated attempts fail for real and software takes over.
void AcceleratedFailsForReal() {
    TempFolder folder;
    Renderers renderers;
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options(folder.path())));
    DrawSomething(host);
    if (kOnWindows) {
        CHECK(Count(renderers.tried.front(), "opengl") == 0);
    } else {
        CHECK(renderers.tried.size() == 3 && renderers.tried[1] == "opengles2");
    }
    CHECK(std::string_view(SDL_GetRendererName(SDL_GetRenderer(OnlyWindow()))) == "software");
}

void DeadStartRecovers() {
    TempFolder folder;
    const fs::path left = InstanceMarkers(folder.path(), kRendererMarkerName).PathOf({0x7ffffffe, 1});
    Write(left, "pending\n");
    Renderers renderers;
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options(folder.path())));
    CHECK(renderers.tried == std::vector<std::string>{"software"});
    CHECK(!Exists(left));
}

void LivingLauncherKeepsItsMarker() {
    TempFolder folder;
    ChildProbe other({}, {"hang"});
    REQUIRE(other.Start(MakeProbeToken()));
    const fs::path theirs =
        InstanceMarkers(folder.path(), kRendererMarkerName).PathOf(IdentityOf(other.process_id()));
    Write(theirs, "pending\n");
    Renderers renderers;
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options(folder.path())));
    DrawSomething(host);
    host.Close();
    CHECK(Exists(theirs) && std::distance(fs::directory_iterator(folder.path()), {}) == 1);
}

void TexturesAndContextGo() {
    Renderers renderers;
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options()));
    const std::vector<uint8_t> pixels(16 * 16 * 4, 200);
    CHECK(host.CreateTexture(pixels.data(), 16, 16) != ImTextureID{});
    CHECK(host.CreateTexture(nullptr, 16, 16) == ImTextureID{});
    DrawSomething(host);
    host.Close();
    CHECK(NothingLeft());
    CHECK(host.CreateTexture(pixels.data(), 16, 16) == ImTextureID{});
}

void ReopenedAfterQuit() {
    Renderers renderers;
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options()));
    Close();
    CHECK(!host.PumpEvents());
    host.Close();
    REQUIRE(host.Open(renderers.Options()));
    CHECK(host.PumpEvents());
}

void TenTimesOver() {
    Renderers renderers;
    for (int i = 0; i < 10; ++i) {
        LauncherHost host;
        REQUIRE(host.Open(renderers.Options()));
        DrawSomething(host);
        host.Close();
        CHECK(NothingLeft());
    }
}

void NoVideoSystem() {
    Renderers renderers;
    LauncherHost host;
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "no-such-video", SDL_HINT_OVERRIDE);
    CHECK(!host.Open(renderers.Options()));
    CHECK(renderers.tried.empty() && SDL_WasInit(SDL_INIT_VIDEO) == 0);
    SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
    CHECK(host.Open(renderers.Options()));
}

void FullscreenKey() {
    Renderers renderers;
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options()));
    CHECK(!host.Fullscreen());
    Press(SDLK_F11, SDL_SCANCODE_F11);
    host.PumpEvents();
    SDL_SyncWindow(OnlyWindow());
    CHECK(host.Fullscreen() && host.State().has_value());
}

// SDL runs a property's cleanup when its owner is destroyed.
void DestroyedInOrder() {
    static std::vector<std::string> order;
    order.clear();
    const auto watch = [](SDL_PropertiesID properties, const char* name) {
        SDL_SetPointerPropertyWithCleanup(
            properties, "tsr.test", const_cast<char*>(name),
            [](void*, void* value) { order.emplace_back(static_cast<const char*>(value)); }, nullptr);
    };
    Renderers renderers;
    SDL_Renderer* made = nullptr;
    renderers.make = [&made](SDL_Window* window, const char* name) { return made = SDL_CreateRenderer(window, name); };
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options()));
    const std::vector<uint8_t> pixels(4 * 4 * 4, 255);
    const ImTextureID texture = host.CreateTexture(pixels.data(), 4, 4);
    watch(SDL_GetTextureProperties(reinterpret_cast<SDL_Texture*>(static_cast<uintptr_t>(texture))), "texture");
    watch(SDL_GetRendererProperties(made), "renderer");
    watch(SDL_GetWindowProperties(OnlyWindow()), "window");
    DrawSomething(host);
    host.Close();
    CHECK((order == std::vector<std::string>{"texture", "renderer", "window"}));
}

void FramesFollowTheSize() {
    TempFolder folder;
    Renderers renderers;
    LauncherHost host;
    REQUIRE(host.Open(renderers.Options()));
    SDL_SetWindowSize(OnlyWindow(), 800, 500);
    host.PumpEvents();
    DrawSomething(host);
    const std::string file = Utf8(folder.path() / "sized.png");
    DrawSomething(host, file.c_str());
    const TsrPng::Image image = Captured(file);
    CHECK(image.width == 800 && image.height == 500);
}

const Scenario kScenarios[] = {
    {121, "integration: the first frame comes before any detection, and Vulkan stays out", FirstFrameBeforeDetection},
    {122, "integration: the detection process answers the launcher", AnswerReachesTheLauncher},
    {123, "integration: the card list holds the usable card", ListHoldsTheUsableCard},
    {124, "integration: PLAY with OpenGL and a hung driver starts at once", PlayOpenGl},
    {125, "integration: PLAY with a saved Direct3D 11", PlayDirect3d11},
    {126, "integration: PLAY with usable Vulkan", PlayUsableVulkan},
    {127, "integration: unusable Vulkan is explained", RefusedVulkanIsExplained},
    {128, "integration: closing the dialog keeps the launcher and presses nothing", DialogClosesAndStays},
    {129, "integration: another renderer chosen after a refusal starts", AnotherRendererAfterRefusal},
    {130, "integration: Auto starts without Vulkan and tells the game", AutoStartsWithoutVulkan},
    {131, "integration: closing while the detection hangs ends its process", CloseWhileDetectionHangs},
    {132, "integration: a normal close leaves no marker", NormalCloseLeavesNothing},
    {133, "integration: a launcher not shown opens to explain a refusal", HiddenLauncherRefusedOpens},
    {134, "integration: a launcher not shown opens no window for OpenGL", HiddenLauncherWithoutVulkan},
    {135, "integration: the card row explains a missing driver and offers another try", RowExplainsAMissingDriver},
    {136, "integration: a detection that never ended is not repeated on its own", InterruptedDetectionIsSkipped},
    {137, "integration: a crashing driver is explained", CrashedDetectionIsExplained},
    {138, "integration: a hung driver never stops the frames", HungDetectionDoesNotStopFrames},
    {139, "integration: a system that cannot run the game is told without the launcher", ExplainedWithoutTheLauncher},
    {140, "integration: the launcher opens again and again in one process", OpenedAgain},
    {223, "integration: every recognized build gets the same detection and fallback", EveryRecognizedBuild},
    {151, "host: opens on the dummy video driver with the software renderer", HostOpens},
    {152, "host: the first frame is drawn into memory", FirstFrameInMemory},
    {153, "host: the renderers this platform tries, in order", SoftwareFirstOnWindows},
    {154, "host: no renderer at all leaves nothing open", NoRendererAtAll},
    {155, "host: SDL refusing a renderer leaves nothing open", RefusedBySdl},
    {156, "host: accelerated renderers that fail give way to software", AcceleratedFailsForReal},
    {157, "host: a start that died making a renderer recovers in software", DeadStartRecovers},
    {158, "host: a running launcher keeps its renderer marker", LivingLauncherKeepsItsMarker},
    {159, "host: textures and the ImGui context go with the window", TexturesAndContextGo},
    {160, "host: a closed host opens again", ReopenedAfterQuit},
    {161, "host: ten opens and closes", TenTimesOver},
    {162, "host: no video system, then one", NoVideoSystem},
    {163, "host: F11 switches to fullscreen", FullscreenKey},
    {164, "host: textures, renderer and window are destroyed in that order", DestroyedInOrder},
    {165, "host: frames follow the window's size", FramesFollowTheSize},
};

} // namespace

int main(int argc, char** argv) {
    if (const int probe = ProbeChild(argc, argv); probe >= 0) {
        EndProbeProcess(probe);
    }
    fixture::TempFolder folder;
    PrepareEnvironment(folder.path() / "release.json");
    return RunScenarios("launcher_no_vulkan_integration_tests", kScenarios);
}
