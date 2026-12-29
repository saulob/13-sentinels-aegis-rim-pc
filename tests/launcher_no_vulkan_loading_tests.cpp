// Vulkan loading as the product does it, through test libraries in detection processes: missing, damaged, old, refusing,
// crashing and hanging ones. And what a program needs before main, on the programs these tests built. No system file,
// registry or driver is touched. Part of the LauncherNoVulkan group.
#include "launcher_harness.h"

#include "game_process.h"
#include "graphics_probe.h"

using namespace fixture;
using namespace harness;
using namespace tsr;
using TsrGpuProbe::Status;

namespace {

ProbeResult Ask(std::chrono::milliseconds timeout = 10s) {
    ChildProbe child;
    std::atomic<bool> cancel{false};
    return RunProbe(child, MakeProbeToken(), timeout, cancel);
}

ProbeResult AskWith(const char* mode, std::chrono::milliseconds timeout = 10s) {
    const FakeVulkan vulkan(mode);
    return Ask(timeout);
}

bool Answered(const ProbeResult& result, Status status) {
    return result.end == ProbeEnd::kAnswered && result.report.status == status;
}

// ------------------------------------------------- 166-180 the library ---

void NoSuchLibrary() {
    const FakeVulkan vulkan("good", "tsr-no-such-vulkan-library");
    CHECK(Answered(Ask(), Status::NoLoader));
}

void LibraryWithoutEntryPoint() {
    const FakeVulkan vulkan("good", TSR_EMPTY_VULKAN);
    CHECK(Answered(Ask(), Status::NoEntryPoint));
}

void DamagedLibrary() {
    CHECK(Answered(AskWith("damaged"), Status::NoEntryPoint));
}

void OldRuntime() {
    const ProbeResult result = AskWith("old");
    CHECK(Answered(result, Status::OldRuntime));
    CHECK(result.report.cause.find("1.2") != std::string::npos);
}

void VersionUnknown() {
    CHECK(Answered(AskWith("version-fails"), Status::OldRuntime));
    CHECK(Answered(AskWith("no-version-function"), Status::OldRuntime));
}

void IncompatibleDriver() {
    CHECK(Answered(AskWith("incompatible-driver"), Status::NoDriver));
}

void InstanceRefused() {
    const ProbeResult result = AskWith("refused");
    CHECK(Answered(result, Status::InstanceFailed));
    CHECK(result.report.instance == "ErrorInitializationFailed");
}

void ZeroDevices() {
    CHECK(Answered(AskWith("no-devices"), Status::NoDevice));
}

void IncompatibleAndCompatible() {
    CHECK(Answered(AskWith("incompatible-device"), Status::Incompatible));
    const ProbeResult mixed = AskWith("hybrid");
    CHECK(Answered(mixed, Status::Usable));
    CHECK((mixed.report.UsableNames() == std::vector<std::string>{"Discrete Card"}));
}

void CompatibleDevice() {
    const ProbeResult result = AskWith("good");
    CHECK(Answered(result, Status::Usable));
    CHECK((result.report.UsableNames() == std::vector<std::string>{"Sim GPU"}));
    CHECK(!VulkanLoadedHere()); // only the detection process loaded it
}

void EnumerationNeverCompletes() {
    CHECK(AskWith("incomplete", 1500ms).end == ProbeEnd::kTimedOut);
}

void EnumerationErrors() {
    CHECK(Answered(AskWith("device-lost"), Status::EnumerationFailed));
    CHECK(Answered(AskWith("invalid-result"), Status::EnumerationFailed));
}

void DriverCrashesOrHangs() {
    const ProbeResult crashed = AskWith("crash");
    CHECK(crashed.end == ProbeEnd::kCrashed && crashed.exit_code != 0);
    CHECK(AskWith("hang", 1000ms).end == ProbeEnd::kTimedOut);
}

void DestroyCrashes() {
    CHECK(AskWith("destroy-crash").end == ProbeEnd::kCrashed);
}

// The detection process ends without unloading anything, so a driver that fails while leaving has already answered.
void UnloadCrashes() {
    const ProbeResult result = AskWith("unload-crash");
    CHECK(Answered(result, Status::Usable) && result.exit_code == 0);
}

// ---------------------------------- 211-212 what a program needs at start ---

bool ReleaseAccepts(const fs::path& program) {
#ifdef _WIN32
    const fs::path script = PathFromUtf8(TSR_SOURCE_DIR) / "tests/launcher_no_vulkan_release_tests.ps1";
    const std::wstring command = L"powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" +
                                 script.wstring() + L"\" -Program \"" + program.wstring() + L"\"";
    return _wsystem(command.c_str()) == 0;
#else
    const std::string command = "bash \"" + Utf8(PathFromUtf8(TSR_SOURCE_DIR) / "tools/package-linux.sh") +
                                "\" --check-loader \"" + Utf8(program) + "\"";
    return std::system(command.c_str()) == 0;
#endif
}

// This program links what the game links for its launcher; the other one is the same kind of start with the loader.
void DirectDependency() {
    CHECK(ReleaseAccepts(CurrentExecutablePath()));
    CHECK(!ReleaseAccepts(PathFromUtf8(TSR_VULKAN_LINKED)));
}

void TransitiveDependency() {
    CHECK(ReleaseAccepts(CurrentExecutablePath()));
#ifdef _WIN32
    const fs::path script = PathFromUtf8(TSR_SOURCE_DIR) / "tests/launcher_no_vulkan_release_tests.ps1";
    const std::wstring command = L"powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" +
                                 script.wstring() + L"\" -Transitive \"" + PathFromUtf8(TSR_VULKAN_TRANSITIVE).wstring() + L"\"";
    CHECK(_wsystem(command.c_str()) == 0);
#else
    CHECK(!ReleaseAccepts(PathFromUtf8(TSR_VULKAN_TRANSITIVE)));
#endif
}

const Scenario kScenarios[] = {
    {166, "loading: no Vulkan library", NoSuchLibrary},
    {167, "loading: a library without vkGetInstanceProcAddr", LibraryWithoutEntryPoint},
    {168, "loading: a library without the functions it needs", DamagedLibrary},
    {169, "loading: a runtime below Vulkan 1.3", OldRuntime},
    {170, "loading: no version query, or one that fails", VersionUnknown},
    {171, "loading: an incompatible driver", IncompatibleDriver},
    {172, "loading: instance creation refused", InstanceRefused},
    {173, "loading: no devices", ZeroDevices},
    {174, "loading: an incompatible card, alone and beside a compatible one", IncompatibleAndCompatible},
    {175, "loading: a compatible card, the library only in its own process", CompatibleDevice},
    {176, "loading: a device list that never completes", EnumerationNeverCompletes},
    {177, "loading: a lost device and an impossible result", EnumerationErrors},
    {178, "loading: a driver that crashes or hangs", DriverCrashesOrHangs},
    {179, "loading: a crash while destroying the instance", DestroyCrashes},
    {180, "loading: a crash while unloading comes after the answer", UnloadCrashes},
    {211, "counterproof: the loader needed by the program", DirectDependency},
    {212, "counterproof: the loader needed through a library", TransitiveDependency},
};

} // namespace

int main(int argc, char** argv) {
    if (const int probe = ProbeChild(argc, argv); probe >= 0) {
        EndProbeProcess(probe);
    }
    fixture::TempFolder folder;
    PrepareEnvironment(folder.path() / "release.json");
    return RunScenarios("launcher_no_vulkan_loading_tests", kScenarios);
}
