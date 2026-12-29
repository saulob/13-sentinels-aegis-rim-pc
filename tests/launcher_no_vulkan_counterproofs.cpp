// The launcher's defences, each removed: the same check passes on the product's code and fails with the defect put in.
// The launcher and its window host here are the product's sources built around launcher_no_vulkan_defects.h; the video
// driver is SDL's dummy one and Vulkan the test's library. Part of the LauncherNoVulkan group.
#include "launcher_harness.h"

#include "host.h"
#include "launcher_no_vulkan_defects.h"

using namespace fixture;
using namespace harness;
using namespace tsr;

namespace {

constexpr char kHeadline[] = "The Vulkan renderer cannot start the game.";
constexpr char kSavedAndStarting[] = "settings saved, starting the game";

// `correct` is asked with no defect, then the same question with the scenario's defect in.
template <typename Oracle> void Counterproof(int number, Oracle correct) {
    struct Reset {
        ~Reset() {
            defect::active = 0;
            defect::release = {};
        }
    } reset;
    CHECK(correct());
    defect::active = number;
    CHECK(!correct());
}

// Enter in the first frame; the launcher is closed once it says Vulkan cannot start the game.
FrameScript Play() {
    return [](const Frame& frame) {
        if (frame.number == 1) {
            frame.Enter();
        } else if (frame.Said(kHeadline)) {
            frame.Quit();
        }
    };
}

// A detection process seen through: what it is asked for can be altered.
class Watched : public ProbeProcess {
public:
    explicit Watched(std::vector<std::string> extra = {}) : child_({}, std::move(extra)) {}
    bool Start(const std::string& token) override { return child_.Start(token); }
    bool WaitExit(std::chrono::milliseconds wait) override { return child_.WaitExit(wait); }
    void Kill() override { child_.Kill(); }
    std::uint32_t ExitCode() const override { return child_.ExitCode(); }
    const std::string& Output() const override { return child_.Output(); }
    std::uint64_t process_id() const { return child_.process_id(); }

private:
    ChildProbe child_;
};

// ------------------------------------------------------------ 201-205 ---

// Vulkan enumerated while the launcher starts up, before its window.
void EnumerationBeforeTheFirstFrame() {
    const FakeVulkan vulkan("good");
    const auto clean_first_frame = [](bool defective) {
        Lab lab;
        if (defective) {
            lab.seams.check_game = [check = lab.seams.check_game](const GamePaths& paths) {
                TsrGpuProbe::ProbeSystem(TSR_FAKE_VULKAN);
                return check(paths);
            };
        }
        bool clean = false;
        lab.Launch([&](const Frame& frame) {
            clean = !VulkanLoadedHere();
            frame.Quit();
        });
        return clean;
    };
    CHECK(clean_first_frame(false));
    CHECK(!clean_first_frame(true));
}

// The detection's answer lost on its way to the launcher.
void LostAnswer() {
    class Mute final : public Watched {
    public:
        const std::string& Output() const override { return nothing_; }

    private:
        std::string nothing_;
    };
    const FakeVulkan vulkan("good");
    const auto card_listed = [](bool defective) {
        Lab lab;
        if (defective) {
            lab.seams.spawn_probe = [] { return std::make_unique<Mute>(); };
        }
        bool listed = false;
        lab.Launch([&](const Frame& frame) {
            if (frame.number == 1) {
                frame.Page("Display");
                frame.Tall();
            } else if (frame.Said("Sim GPU") || frame.Said("Try again")) {
                listed = frame.Said("Sim GPU");
                frame.Quit();
            }
        });
        return listed;
    };
    CHECK(card_listed(false));
    CHECK(!card_listed(true));
}

// PLAY starts at once and asks nothing of Vulkan, with the renderer the player saved.
bool StartsWithoutAsking(const char* renderer) {
    Lab lab;
    lab.Set(kRendererKey, renderer);
    lab.seams.probe_timeout = 1500ms;
    const Outcome run = lab.Launch(Play());
    return run.result == TSR_LAUNCHER_PLAY && lab.spawned == 0;
}

void ChosenRendererIgnored() {
    const FakeVulkan vulkan("hang");
    Counterproof(203, [] { return StartsWithoutAsking("opengl"); });
}

void OldResultOverNewSetting() {
    const FakeVulkan vulkan("hang");
    Counterproof(204, [] {
        Lab lab;
        lab.Set(kRendererKey, "vulkan");
        lab.seams.probe_timeout = 1500ms;
        const Outcome run = lab.Launch([](const Frame& frame) {
            if (frame.number == 1) {
                frame.Enter();
            } else if (frame.number == 4) {
                frame.settings.Set(kRendererKey, "opengl"); // changed while Vulkan is being asked
            } else if (frame.Said(kHeadline)) {
                frame.Quit();
            }
        });
        return run.result == TSR_LAUNCHER_PLAY;
    });
}

void StartedTwice() {
    Counterproof(205, [] {
        Lab lab;
        lab.Set(kRendererKey, "opengl");
        const Outcome run = lab.Launch([](const Frame& frame) {
            if (frame.number == 1 || frame.number == 6) {
                frame.Enter();
            }
        });
        return !run.stuck && run.Logged(kSavedAndStarting) == 1;
    });
}

// ------------------------------------------------------------ 208-210 ---

void VulkanRequiredWithoutIt() {
    const FakeVulkan vulkan("hang");
    Counterproof(208, [] { return StartsWithoutAsking(TsrRenderer::Direct3D11Available ? "d3d11" : "opengl"); });
}

struct Renderers {
    std::vector<std::string> tried;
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
            return SDL_CreateRenderer(window, name);
        };
        return options;
    }
};

void AcceleratedWhileRecovering() {
    Counterproof(209, [] {
        TempFolder folder;
        Write(InstanceMarkers(folder.path(), kRendererMarkerName).PathOf({0x7ffffffe, 1}), "pending\n");
        Renderers renderers;
        LauncherHost host;
        REQUIRE(host.Open(renderers.Options(folder.path())));
        return renderers.tried == std::vector<std::string>{"software"};
    });
}

// The dummy driver has no OpenGL, so only the software renderer can open the window here.
void NoSoftwareFallback() {
    Counterproof(210, [] {
        Renderers renderers;
        LauncherHost host;
        return host.Open(renderers.Options());
    });
}

// ------------------------------------------------------------ 216-220 ---

void AppliedAfterCancel() {
    const FakeVulkan vulkan("hang");
    Counterproof(216, [] {
        GraphicsDetection::Options options;
        options.spawn = [] { return std::make_unique<ChildProbe>(); };
        GraphicsDetection detection(std::move(options));
        DefectivePlayCheck play;
        play.Request(detection, TsrRenderer::Vulkan);
        detection.Shutdown();
        return play.Update(detection, TsrRenderer::Vulkan).verdict == PlayVerdict::kWait;
    });
}

// A launcher that lets go of its detection process without ending it. The process is started from a thread that lives on,
// as on Linux a process ends with the thread that started it.
struct Abandoned {
    ChildProbe child{{}, {"hang"}};
    std::atomic<bool> started{false}, over{false};
    std::thread keeper;
    ~Abandoned() {
        over = true;
        if (keeper.joinable()) {
            keeper.join();
        }
    }
};

class Leaking final : public ProbeProcess {
public:
    explicit Leaking(Abandoned& left) : left_(left) {}
    bool Start(const std::string& token) override {
        left_.keeper = std::thread([&left = left_, token] {
            left.child.Start(token);
            left.started = true;
            while (!left.over) {
                std::this_thread::sleep_for(5ms);
            }
        });
        while (!left_.started) {
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }
    bool WaitExit(std::chrono::milliseconds wait) override {
        if (!killed_) {
            std::this_thread::sleep_for(wait);
        }
        return killed_;
    }
    void Kill() override { killed_ = true; } // says so, ends nothing
    std::uint32_t ExitCode() const override { return 1; }
    const std::string& Output() const override { return nothing_; }

private:
    Abandoned& left_;
    bool killed_ = false;
    std::string nothing_;
};

void ProcessLeftRunning() {
    const auto ended_with_the_launcher = [](bool defective) {
        Lab lab;
        lab.Set(kRendererKey, "vulkan");
        lab.seams.probe_timeout = 60s;
        Abandoned left;
        std::uint64_t process = 0;
        class Noted final : public Watched {
        public:
            explicit Noted(std::uint64_t& process) : Watched({"hang"}), process_(process) {}
            bool Start(const std::string& token) override {
                const bool started = Watched::Start(token);
                process_ = process_id();
                return started;
            }

        private:
            std::uint64_t& process_;
        };
        lab.seams.spawn_probe = [&]() -> std::unique_ptr<ProbeProcess> {
            if (defective) {
                return std::make_unique<Leaking>(left);
            }
            return std::make_unique<Noted>(process);
        };
        lab.Launch([](const Frame& frame) {
            if (frame.number == 1) {
                frame.Enter();
            } else if (frame.seconds > 1.5) {
                frame.Quit();
            }
        });
        if (defective) {
            process = left.child.process_id();
        }
        CHECK(process != 0);
        return Eventually([&] { return !Running(process); }, 2s);
    };
    CHECK(ended_with_the_launcher(false));
    CHECK(!ended_with_the_launcher(true));
}

void FramesFrozenByTheCheck() {
    const FakeVulkan vulkan("hang");
    Counterproof(218, [] {
        Lab lab;
        lab.Set(kRendererKey, "vulkan");
        lab.seams.probe_timeout = 1500ms;
        const Outcome run = lab.Launch(Play());
        return !run.stuck && run.longest_gap < 0.75;
    });
}

void BadAnswerStarts() {
    for (const char* mode : {"crash", "incompatible-device"}) {
        const FakeVulkan vulkan(mode);
        Counterproof(219, [] {
            Lab lab;
            lab.Set(kRendererKey, "vulkan");
            return lab.Launch(Play()).result == TSR_LAUNCHER_QUIT;
        });
    }
}

void ReleasedWhileInUse() {
    class Guarded final : public Watched {
    public:
        Guarded(const std::atomic<bool>& released, std::atomic<int>& violations)
            : Watched({"hang"}), released_(released), violations_(violations) {}
        bool WaitExit(std::chrono::milliseconds wait) override {
            violations_ += released_.load();
            return Watched::WaitExit(wait);
        }
        void Kill() override {
            violations_ += released_.load();
            Watched::Kill();
        }

    private:
        const std::atomic<bool>& released_;
        std::atomic<int>& violations_;
    };
    Counterproof(220, [] {
        Lab lab;
        lab.Set(kRendererKey, "vulkan");
        lab.seams.probe_timeout = 60s;
        std::atomic<bool> released{false};
        std::atomic<int> violations{0};
        defect::release = [&released] { released = true; };
        lab.seams.spawn_probe = [&] { return std::make_unique<Guarded>(released, violations); };
        lab.Launch([](const Frame& frame) {
            if (frame.number == 1) {
                frame.Enter();
            } else if (frame.seconds > 1.0) {
                frame.Quit();
            }
        });
        defect::release = {};
        return violations == 0;
    });
}

const Scenario kScenarios[] = {
    {202, "counterproof: the detection's answer not reaching the launcher", LostAnswer},
    {203, "counterproof: the chosen renderer ignored", ChosenRendererIgnored},
    {204, "counterproof: an old result over a newer setting", OldResultOverNewSetting},
    {205, "counterproof: the game started twice", StartedTwice},
    {208, "counterproof: Vulkan required for a renderer without it", VulkanRequiredWithoutIt},
    {209, "counterproof: an accelerated renderer while recovering in software", AcceleratedWhileRecovering},
    {210, "counterproof: no software fallback", NoSoftwareFallback},
    {216, "counterproof: a result applied after it was cancelled", AppliedAfterCancel},
    {217, "counterproof: the detection process left running", ProcessLeftRunning},
    {218, "counterproof: the window frozen until the detection times out", FramesFrozenByTheCheck},
    {219, "counterproof: a crashed or incompatible answer taken as a start", BadAnswerStarts},
    {220, "counterproof: the detection's process released while in use", ReleasedWhileInUse},
    // Last: its defect leaves the test's library loaded in this process.
    {201, "counterproof: Vulkan enumerated before the first frame", EnumerationBeforeTheFirstFrame},
};

} // namespace

int main(int argc, char** argv) {
    if (const int probe = ProbeChild(argc, argv); probe >= 0) {
        EndProbeProcess(probe);
    }
    fixture::TempFolder folder;
    PrepareEnvironment(folder.path() / "release.json");
    return RunScenarios("launcher_no_vulkan_counterproofs", kScenarios);
}
