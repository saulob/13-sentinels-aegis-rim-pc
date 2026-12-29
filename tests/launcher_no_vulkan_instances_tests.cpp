// Several launchers at once, the markers they leave, and systems with unusual graphics: real processes, the real marker
// files in temporary folders, the test's Vulkan library and the real launcher on SDL's dummy driver. The hardware of
// each system is simulated. Part of the LauncherNoVulkan group.
#include "launcher_harness.h"

#include <mutex>

#include "game_process.h"
#include "graphics_card_row.h"
#include "graphics_probe.h"
#include "scripted_probe.h"

using namespace fixture;
using namespace harness;
using namespace tsr;
using TsrGpuProbe::Status;
using Renderer = TsrRenderer::Choice;

namespace {

constexpr char kName[] = "gpu_probe";
constexpr char kFolderVariable[] = "TSR_TEST_MARKER_FOLDER";
constexpr ProcessIdentity kGone{0x7ffffffe, 1};

// A launcher of its own: another identity, so two can live in one test process.
struct Launcher {
    Launcher(const fs::path& folder, ProcessIdentity self, InstanceMarkers::Query query) : folder_(folder), self_(self), query_(query) {
        GraphicsDetection::Options options;
        options.spawn = [this] { return std::make_unique<ScriptedProbe>(script); };
        options.marker.emplace(folder_, kName, self_, query_);
        options.timeout = 60s;
        options.log = [this](const std::string& line) { log.push_back(line); };
        detection.emplace(std::move(options));
    }
    fs::path marker() const { return InstanceMarkers(folder_, kName).PathOf(self_); }

    Script script;
    std::vector<std::string> log;
    std::optional<GraphicsDetection> detection;

private:
    fs::path folder_;
    ProcessIdentity self_;
    InstanceMarkers::Query query_;
};

// Every identity in the set is a running launcher; the others are gone.
InstanceMarkers::Query AliveAre(std::vector<std::uint64_t> alive) {
    return [alive = std::move(alive)](const ProcessIdentity& process) {
        return std::find(alive.begin(), alive.end(), process.id) != alive.end() ? ProcessState::kRunning
                                                                              : ProcessState::kGone;
    };
}

Script Usable(std::chrono::milliseconds lasts = 0ms) {
    Script script;
    script.report.status = Status::Usable;
    script.report.runtime = (1u << 22) | (3u << 12);
    script.report.devices = {{"Sim GPU", script.report.runtime, {}}};
    script.lasts = lasts;
    return script;
}

void Leave(const fs::path& folder, const ProcessIdentity& process) {
    Write(InstanceMarkers(folder, kName).PathOf(process), "pending\n");
}

size_t Files(const fs::path& folder) {
    return static_cast<size_t>(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
}

// ------------------------------------------- 181-195 markers and launchers ---

void EachWritesItsOwn() {
    TempFolder folder;
    Launcher first(folder.path(), {100, 1}, AliveAre({100, 200})), second(folder.path(), {200, 1}, AliveAre({100, 200}));
    first.script = second.script = Usable(30s);
    first.detection->Begin();
    second.detection->Begin();
    CHECK(Exists(first.marker()) && Exists(second.marker()) && Files(folder.path()) == 2);
}

void AnotherDetectingDoesNotStopThisOne() {
    TempFolder folder;
    Leave(folder.path(), {100, 1});
    Launcher second(folder.path(), {200, 1}, AliveAre({100, 200}));
    CHECK(second.detection->state() == GraphicsDetection::State::kNotAsked);
    second.script = Usable();
    second.detection->Begin();
    second.detection->Wait();
    CHECK(second.detection->result()->end == ProbeEnd::kAnswered);
    CHECK(Exists(InstanceMarkers(folder.path(), kName).PathOf({100, 1})) && Files(folder.path()) == 1);
}

void InterruptedIsSkippedOnce() {
    TempFolder folder;
    Leave(folder.path(), {100, 1});
    Launcher next(folder.path(), {200, 1}, AliveAre({200}));
    CHECK(next.detection->state() == GraphicsDetection::State::kSkipped);
    CHECK(Files(folder.path()) == 0);
    Launcher after(folder.path(), {300, 1}, AliveAre({300}));
    CHECK(after.detection->state() == GraphicsDetection::State::kNotAsked);
}

void CloseRemovesOnlyItsOwn() {
    TempFolder folder;
    Launcher first(folder.path(), {100, 1}, AliveAre({100, 200}));
    first.script = Usable(30s);
    first.detection->Begin();
    {
        Launcher second(folder.path(), {200, 1}, AliveAre({100, 200}));
        second.script = Usable(30s);
        second.detection->Begin();
        second.detection->Shutdown();
        CHECK(!Exists(second.marker()));
    }
    CHECK(Exists(first.marker()) && Files(folder.path()) == 1);
}

void CrashKeptUntilAnAnswer() {
    TempFolder folder;
    Launcher launcher(folder.path(), {100, 1}, AliveAre({100}));
    launcher.script = Usable();
    launcher.script.exit_code = 139;
    launcher.detection->Begin();
    launcher.detection->Wait();
    CHECK(launcher.detection->result()->end == ProbeEnd::kCrashed && Exists(launcher.marker()));
    launcher.script = Usable();
    launcher.detection->Begin(); // asked again by the player
    launcher.detection->Wait();
    CHECK(launcher.detection->result()->end == ProbeEnd::kAnswered && !Exists(launcher.marker()));
}

void KilledLauncherIsNoticed() {
    TempFolder folder;
    const Environment where(kFolderVariable, Utf8(folder.path()));
    ChildProbe launcher({}, {"hold"});
    REQUIRE(launcher.Start(MakeProbeToken()));
    fs::path marker;
    REQUIRE(Eventually([&] {
        launcher.WaitExit(10ms);
        marker = InstanceMarkers(folder.path(), kName).PathOf(IdentityOf(launcher.process_id()));
        return Exists(marker);
    }));
    CHECK(!InstanceMarkers(folder.path(), kName).TakeInterrupted() && Exists(marker)); // still running
    launcher.Kill();
    REQUIRE(launcher.WaitExit(5s));
    CHECK(InstanceMarkers(folder.path(), kName).TakeInterrupted() && !Exists(marker));
}

void ReusedNumber() {
    TempFolder folder;
    const ProcessIdentity self = CurrentProcessIdentity();
    CHECK(StateOf(self) == ProcessState::kRunning);
    // The same number, started at another moment: the launcher that wrote it is gone.
    Leave(folder.path(), {self.id, self.started + 1});
    CHECK(StateOf({self.id, self.started + 1}) == ProcessState::kGone);
    CHECK(InstanceMarkers(folder.path(), kName).TakeInterrupted() && Files(folder.path()) == 0);
}

void UnknownIsLeftAlone() {
    TempFolder folder;
    Leave(folder.path(), {100, 1});
    InstanceMarkers markers(folder.path(), kName, {200, 1}, [](const ProcessIdentity&) { return ProcessState::kUnknown; });
    CHECK(!markers.TakeInterrupted() && Files(folder.path()) == 1);
}

void InvalidNamesAreCleaned() {
    TempFolder folder;
    for (const char* name : {"gpu_probe.abc.pending", "gpu_probe.0.0.pending", "gpu_probe.12.pending",
                             "gpu_probe.1.2.3.pending"}) {
        Write(folder.path() / name, "x");
    }
    Write(folder.path() / "gpu_probe.log", "kept");
    Write(folder.path() / "tsr.ini", "kept");
    CHECK(!InstanceMarkers(folder.path(), kName).TakeInterrupted());
    CHECK(Files(folder.path()) == 2);
}

void EmptyMarkerCounts() {
    TempFolder folder;
    Write(InstanceMarkers(folder.path(), kName).PathOf(kGone), "");
    CHECK(InstanceMarkers(folder.path(), kName).TakeInterrupted() && Files(folder.path()) == 0);
}

void CannotBeWritten() {
    TempFolder folder;
    const fs::path not_a_folder = folder.path() / "file";
    Write(not_a_folder, "x");
    Launcher launcher(not_a_folder, {100, 1}, AliveAre({100}));
    CHECK(launcher.detection->state() == GraphicsDetection::State::kNotAsked);
    launcher.script = Usable();
    launcher.detection->Begin();
    launcher.detection->Wait();
    CHECK(launcher.detection->result()->end == ProbeEnd::kAnswered);
    CHECK(std::any_of(launcher.log.begin(), launcher.log.end(),
                      [](const std::string& line) { return line.find("could not be written") != std::string::npos; }));
}

// A folder with something in it, named as a marker: it cannot be removed, so no start is skipped for ever.
void CannotBeRemoved() {
    TempFolder folder;
    const fs::path stuck = InstanceMarkers(folder.path(), kName).PathOf(kGone);
    fs::create_directory(stuck);
    Write(stuck / "inside", "x");
    for (int start = 0; start < 3; ++start) {
        Launcher launcher(folder.path(), {200, 1}, AliveAre({200}));
        CHECK(launcher.detection->state() == GraphicsDetection::State::kNotAsked);
    }
    CHECK(Exists(stuck));
}

void OnlyOneTakesIt() {
    TempFolder folder;
    int once = 0, twice = 0;
    for (int round = 0; round < 40; ++round) {
        Leave(folder.path(), {100, 1});
        std::atomic<bool> go{false};
        std::atomic<int> taken{0};
        std::vector<std::thread> starts;
        for (std::uint64_t i = 0; i < 4; ++i) {
            starts.emplace_back([&, i] {
                while (!go) {
                }
                taken += InstanceMarkers(folder.path(), kName, {200 + i, 1}, AliveAre({200, 201, 202, 203})).TakeInterrupted();
            });
        }
        go = true;
        for (std::thread& start : starts) {
            start.join();
        }
        once += taken == 1;
        twice += taken > 1;
    }
    // Something else reading the file at that moment may leave it for the next start.
    CHECK(twice == 0 && once >= 30);
}

void AbandonedDoNotPile() {
    TempFolder folder;
    for (std::uint64_t i = 1; i <= 25; ++i) {
        Leave(folder.path(), {i, 1});
    }
    CHECK(InstanceMarkers(folder.path(), kName, {200, 1}, AliveAre({200})).TakeInterrupted());
    CHECK(Files(folder.path()) == 0);
}

// An answer to an earlier question, or one that arrives after closing, is not taken.
void LateAnswers() {
    class Earlier final : public ProbeProcess {
    public:
        bool Start(const std::string&) override {
            output_ = TsrGpuProbe::Format(Usable().report, "1-1");
            return true;
        }
        bool WaitExit(std::chrono::milliseconds) override { return true; }
        void Kill() override {}
        std::uint32_t ExitCode() const override { return 0; }
        const std::string& Output() const override { return output_; }

    private:
        std::string output_;
    } earlier;
    std::atomic<bool> cancel{false};
    CHECK(RunProbe(earlier, "2-2", 1s, cancel).end == ProbeEnd::kCrashed);

    TempFolder folder;
    Launcher launcher(folder.path(), {100, 1}, AliveAre({100}));
    launcher.script = Usable(30s);
    GraphicsPlayCheck play;
    CHECK(play.Request(*launcher.detection, TsrRenderer::Vulkan).verdict == PlayVerdict::kWait);
    launcher.detection->Shutdown();
    CHECK(play.Update(*launcher.detection, TsrRenderer::Vulkan).verdict == PlayVerdict::kWait);
}

// ------------------------------------------- 196-200, 221 unusual systems ---

// What the real launcher shows on the Display page over one simulated system.
std::string DisplayPage(Lab& lab, const char* until) {
    std::string shown;
    lab.Launch([&](const Frame& frame) {
        if (frame.number == 1) {
            frame.Page("Display");
            frame.Tall();
        } else if (frame.Said(until)) {
            shown = screen_text;
            frame.Quit();
        }
    });
    return shown;
}

Outcome PressPlay(Lab& lab) {
    return lab.Launch([](const Frame& frame) {
        if (frame.number == 1) {
            frame.Enter();
        } else if (frame.Said("cannot start the game")) {
            frame.Quit();
        }
    });
}

void RemoteDesktop() {
    Lab lab;
    const FakeVulkan vulkan("basic-render");
    const std::string shown = DisplayPage(lab, "Microsoft Basic Render Driver");
    CHECK(shown.find("lacks required Vulkan features") != std::string::npos);
    lab.Set(kRendererKey, "auto");
    CHECK(PressPlay(lab).result == TSR_LAUNCHER_PLAY);
    lab.Set(kRendererKey, "vulkan");
    CHECK(PressPlay(lab).result == TSR_LAUNCHER_QUIT);
}

void VirtualMachine() {
    Lab lab;
    const FakeVulkan vulkan("virtual-gpu");
    const std::string shown = DisplayPage(lab, "Virtual GPU");
    CHECK(shown.find("supports only Vulkan 1.1") != std::string::npos);
    const Outcome run = PressPlay(lab);
    CHECK(run.result == TSR_LAUNCHER_QUIT && run.Logged("not usable, lacks Vulkan 1.3") >= 1);
}

void HybridGraphics() {
    Lab lab;
    const FakeVulkan vulkan("hybrid");
    const std::string shown = DisplayPage(lab, "Discrete Card");
    CHECK(shown.find("Integrated Graphics") == std::string::npos); // only in the closed list
    lab.Set(kRendererKey, "vulkan");
    const Outcome run = PressPlay(lab);
    CHECK(run.result == TSR_LAUNCHER_PLAY && run.Logged("lacks nullDescriptor") == 1);
}

void CardTakenAway() {
    Lab lab;
    lab.Set(kGraphicsCardKey, "External Card");
    lab.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("good");
    const std::string shown = DisplayPage(lab, "saved card cannot be used");
    CHECK(shown.find("the game uses Sim GPU") != std::string::npos);
    CHECK(PressPlay(lab).result == TSR_LAUNCHER_PLAY);
    CHECK(lab.Setting(kGraphicsCardKey) == "External Card"); // it may come back
}

void DriverArrivesLater() {
    Lab lab;
    lab.Set(kRendererKey, "vulkan");
    const FakeVulkan vulkan("incompatible-driver");
    int step = 0, at = 0;
    const Outcome run = lab.Launch([&](const Frame& frame) {
        if (frame.number == 1) {
            frame.Enter();
        } else if (step == 0 && frame.Said("cannot start the game")) {
            SetVariable(kModeVariable, "good"); // installed while the launcher is open
            frame.Enter();
            step = 1, at = frame.number;
        } else if (step == 1 && frame.number > at + 5) {
            frame.Enter();
            step = 2;
        }
    });
    CHECK(run.result == TSR_LAUNCHER_PLAY && !run.stuck && lab.spawned == 2);
    // Nothing is kept between starts: the next one asks again and hears the new answer.
    SetVariable(kModeVariable, "incompatible-driver");
    CHECK(PressPlay(lab).result == TSR_LAUNCHER_QUIT);
}

void TwoCardsOfOneName() {
    Lab lab;
    const FakeVulkan vulkan("twins");
    const ProbeResult result = [] {
        ChildProbe child;
        std::atomic<bool> cancel{false};
        return RunProbe(child, MakeProbeToken(), 10s, cancel);
    }();
    CHECK(result.report.devices.size() == 2 && result.report.UsableNames().size() == 1);
    const auto cards = GraphicsCards(result.report);
    CHECK(cards.size() == 1 && GraphicsCardLabel(cards.front()) == "Twin Card (x2)");
    CHECK(DisplayPage(lab, "Twin Card").find("Twin Card") != std::string::npos);
}

// A process that answers and ends by itself in the instant its time runs out, or one the deadline really ends.
void AnswerAtTheDeadline() {
    class Deadline final : public ProbeProcess {
    public:
        explicit Deadline(std::uint32_t exit_code) : exit_code_(exit_code) {}
        bool Start(const std::string& token) override {
            output_ = TsrGpuProbe::Format(Usable().report, token);
            return true;
        }
        bool WaitExit(std::chrono::milliseconds wait) override {
            if (!killed_) {
                std::this_thread::sleep_for(wait);
            }
            return killed_;
        }
        void Kill() override { killed_ = true; }
        std::uint32_t ExitCode() const override { return exit_code_; }
        const std::string& Output() const override { return output_; }

    private:
        std::uint32_t exit_code_;
        bool killed_ = false;
        std::string output_;
    } answered(0), ended(1);
    std::atomic<bool> cancel{false};
    const ProbeResult kept = RunProbe(answered, "1-1", 100ms, cancel);
    CHECK(kept.end == ProbeEnd::kAnswered && kept.report.usable());
    CHECK(RunProbe(ended, "1-2", 100ms, cancel).end == ProbeEnd::kTimedOut);
}

// -------------------------------------------------- 213-215 counterproofs ---

template <typename Check, typename Right, typename Wrong>
void Counterproof(Check check, Right right, Wrong wrong) {
    CHECK(check(right));
    CHECK(!check(wrong));
}

// One name for every launcher, as a single marker file would be.
void DeletingAnotherMarker() {
    Counterproof(
        [](bool own_file) {
            TempFolder folder;
            Launcher first(folder.path(), {100, 1}, AliveAre({100, 200}));
            first.script = Usable(30s);
            first.detection->Begin();
            Launcher second(folder.path(), {own_file ? 200u : 100u, 1}, AliveAre({100, 200}));
            second.script = Usable();
            second.detection->Begin();
            second.detection->Wait();
            return Exists(first.marker());
        },
        true, false);
}

void ActiveTakenForInterrupted() {
    Counterproof(
        [](InstanceMarkers::Query query) {
            TempFolder folder;
            ChildProbe other({}, {"hang"});
            REQUIRE(other.Start(MakeProbeToken()));
            Leave(folder.path(), IdentityOf(other.process_id()));
            const bool skipped = InstanceMarkers(folder.path(), kName, CurrentProcessIdentity(), query).TakeInterrupted();
            return !skipped && Files(folder.path()) == 1;
        },
        InstanceMarkers::Query(StateOf), InstanceMarkers::Query([](const ProcessIdentity&) { return ProcessState::kGone; }));
}

void NumberAloneTrusted() {
    Counterproof(
        [](InstanceMarkers::Query query) {
            TempFolder folder;
            const ProcessIdentity self = CurrentProcessIdentity();
            Leave(folder.path(), {self.id, self.started + 1});
            return InstanceMarkers(folder.path(), kName, {200, 1}, query).TakeInterrupted();
        },
        InstanceMarkers::Query(StateOf), InstanceMarkers::Query([](const ProcessIdentity& process) {
            return IdentityOf(process.id).started ? ProcessState::kRunning : ProcessState::kGone;
        }));
}

const Scenario kScenarios[] = {
    {181, "instances: each launcher has a marker of its own", EachWritesItsOwn},
    {182, "instances: another launcher's detection does not stop this one", AnotherDetectingDoesNotStopThisOne},
    {183, "instances: an interrupted detection is skipped once", InterruptedIsSkippedOnce},
    {184, "instances: closing removes only one's own marker", CloseRemovesOnlyItsOwn},
    {185, "instances: a crash is kept until a detection answers", CrashKeptUntilAnAnswer},
    {186, "instances: a killed launcher is noticed, a running one is not", KilledLauncherIsNoticed},
    {187, "instances: a reused process number is another process", ReusedNumber},
    {188, "instances: a process that cannot be asked about keeps its marker", UnknownIsLeftAlone},
    {189, "instances: invalid marker names are removed without skipping", InvalidNamesAreCleaned},
    {190, "instances: an empty marker still counts", EmptyMarkerCounts},
    {191, "instances: a marker that cannot be written stops nothing", CannotBeWritten},
    {192, "instances: a marker that cannot be removed skips nothing for good", CannotBeRemoved},
    {193, "instances: of launchers starting together one acts on a marker", OnlyOneTakesIt},
    {194, "instances: abandoned markers do not pile up", AbandonedDoNotPile},
    {195, "instances: late answers are not taken", LateAnswers},
    {196, "systems: Remote Desktop's basic render driver (simulated)", RemoteDesktop},
    {197, "systems: a virtual machine's Vulkan 1.1 card (simulated)", VirtualMachine},
    {198, "systems: an incompatible integrated card beside a compatible one (simulated)", HybridGraphics},
    {199, "systems: the saved external card was taken away (simulated)", CardTakenAway},
    {200, "systems: a driver installed or removed between tries (simulated)", DriverArrivesLater},
    {213, "counterproof: a launcher deleting another's marker", DeletingAnotherMarker},
    {214, "counterproof: a running detection taken for an interrupted one", ActiveTakenForInterrupted},
    {215, "counterproof: a process number trusted alone", NumberAloneTrusted},
    {221, "systems: two cards of one name (simulated)", TwoCardsOfOneName},
    {222, "instances: an answer arriving as the time runs out is taken", AnswerAtTheDeadline},
};

} // namespace

int main(int argc, char** argv) {
    // A launcher that marked and is still at it, to be killed by the scenario.
    if (argc > 4 && std::string_view(argv[1]) == kGpuProbeArgument && std::string_view(argv[4]) == "hold") {
        InstanceMarkers(PathFromUtf8(Variable(kFolderVariable)), kName).Mark();
        for (;;) {
            std::this_thread::sleep_for(1s);
        }
    }
    if (const int probe = ProbeChild(argc, argv); probe >= 0) {
        EndProbeProcess(probe);
    }
    fixture::TempFolder folder;
    PrepareEnvironment(folder.path() / "release.json");
    return RunScenarios("launcher_no_vulkan_instances_tests", kScenarios);
}
