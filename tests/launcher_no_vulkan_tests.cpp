// The launcher without Vulkan: the detection over a made-up driver, its process (real crashes, hangs and cancels), what
// PLAY does with the answer, the launcher's own renderer, and counterproofs. No loader, graphics card or window.
// The UI half is launcher_no_vulkan_ui_tests.cpp; numbers 101-120 are the counterproofs.
#include "install_fixture.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

#ifndef _WIN32
#include <cerrno>
#include <link.h>
#include <sys/wait.h>
#endif

#include "vulkan_probe_driver.h"

#include "game_process.h"
#include "gpu_probe_process.h"
#include "graphics_probe.h"
#include "instance_marker.h"
#include "launcher_renderer.h"
#include "log_scrubber.h"
#include "play_gate.h"
#include "scripted_probe.h"
#include "settings.h"
#include "sdl_window.h"
#include "tsr_gpu_list.h"
#include "tsr_toggles.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_platform.h"

// Normally the loader's: this test links the video core without it.
extern "C" {
std::uint64_t runtime_disabled_optimizations = 0;
__thread sigjmp_buf* runtime_fault_recover = nullptr;
#ifdef _WIN32
int tsr_setjmp(sigjmp_buf) {
    std::abort(); // only draw preparation calls it
}
#endif
}

using namespace fixture;
using namespace tsr;
using namespace std::chrono_literals;
using TsrGpuProbe::Report;
using TsrGpuProbe::Status;
using Renderer = TsrRenderer::Choice;

namespace {

constexpr Renderer kVulkan = TsrRenderer::Vulkan, kAuto = TsrRenderer::Auto, kOpenGl = TsrRenderer::OpenGL,
                   kD3d11 = TsrRenderer::Direct3D11;

bool mapped_at_start = false;

bool VulkanMapped() {
#ifdef _WIN32
    return GetModuleHandleW(L"vulkan-1.dll") != nullptr;
#else
    return dl_iterate_phdr(
               [](dl_phdr_info* info, size_t, void*) {
                   return std::strstr(info->dlpi_name, "libvulkan") ? 1 : 0;
               },
               nullptr) != 0;
#endif
}

// A process that has ended but was not yet collected is not running.
bool Running(std::uint64_t process) {
#ifdef _WIN32
    return StateOf(IdentityOf(process)) == ProcessState::kRunning;
#else
    std::ifstream stat("/proc/" + std::to_string(process) + "/stat");
    std::string text((std::istreambuf_iterator<char>(stat)), std::istreambuf_iterator<char>());
    const size_t name_end = text.rfind(')');
    return name_end != std::string::npos && name_end + 2 < text.size() && text[name_end + 2] != 'Z';
#endif
}

template <typename Done>
bool Eventually(Done done, std::chrono::milliseconds limit = 8s) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

Report ProbeSim() {
    return TsrGpuProbe::Probe({true, &sim::GetInstanceProc});
}

Report ProbeWith(const std::function<void(sim::Driver&)>& arrange) {
    sim::driver = {};
    arrange(sim::driver);
    return ProbeSim();
}

Report ProbeDevices(std::vector<sim::Device> devices) {
    return ProbeWith([&devices](sim::Driver& driver) { driver.devices = std::move(devices); });
}

Report UsableReport(const char* name = "Sim GPU") {
    Report report;
    report.status = Status::Usable;
    report.runtime = VK_API_VERSION_1_3;
    report.instance = "Success";
    report.devices = {{name, VK_API_VERSION_1_3, {}}};
    return report;
}

Report UnusableReport() {
    Report report;
    report.status = Status::NoDriver;
    report.cause = "No Vulkan graphics driver was found.";
    report.advice = "Install or update your graphics driver and try again.";
    return report;
}

// ------------------------------------------------- the started processes ---

std::string Answer(std::string_view token, int argc, char** argv) {
    const std::string mode = argc > 4 ? argv[4] : "good";
    const auto send = [token](const Report& report) { return TsrGpuProbe::Format(report, token); };
    const auto hang = [] {
        for (;;) {
            std::this_thread::sleep_for(1s);
        }
    };
    if (mode == "segfault") {
        volatile int* nothing = nullptr;
        *nothing = 1;
    } else if (mode == "abort") {
        std::abort();
    } else if (mode == "exit7") {
        std::_Exit(7);
    } else if (mode == "hang") {
        hang();
    } else if (mode == "garbage") {
        return "not an answer\n";
    } else if (mode == "truncated") {
        const std::string whole = send(ProbeSim());
        return whole.substr(0, whole.size() - 9);
    } else if (mode == "stale") {
        return TsrGpuProbe::Format(ProbeSim(), "1-1");
    } else if (mode == "huge") {
        return std::string(4 * TsrGpuProbe::kMaxAnswerBytes, 'x');
    } else if (mode == "modules") {
        if (mapped_at_start) {
            std::_Exit(3);
        }
    } else if (mode == "safe-create" || mode == "fatal-create" || mode == "safe-old" || mode == "old-windows") {
        if (mode == "safe-old" || mode == "old-windows") {
            sim::driver.loader_version = VK_API_VERSION_1_2;
        } else {
            sim::driver.create = VK_ERROR_INCOMPATIBLE_DRIVER;
        }
        if (mode == "safe-create" || mode == "safe-old") {
            return send(ProbeSim());
        }
        // The enumeration as the launcher once did it: the renderer's own instance, which asserts.
        Vulkan::vulkan_entry_point = &sim::GetInstanceProc;
        auto instance = Vulkan::CreateInstance(Frontend::WindowSystemType::Headless, false, false);
        std::_Exit(0);
    } else if (mode == "spawn-hang" && argc > 5) {
        ChildProbe child({}, {"hang"});
        if (child.Start(MakeProbeToken())) {
            // Named under the temporary folder: the extra arguments are ASCII.
            const fs::path file = fs::temp_directory_path() / argv[5];
            std::ofstream(fs::path(file).concat(".part")) << child.process_id();
            fs::rename(fs::path(file).concat(".part"), file);
        }
        hang();
    } else if (mode == "fake-survive") {
        // A launcher whose detection's driver ends its process.
        ChildProbe child({}, {"abort"});
        std::atomic<bool> cancel{false};
        if (RunProbe(child, MakeProbeToken(), 10s, cancel).end != ProbeEnd::kCrashed) {
            std::_Exit(9);
        }
    } else if (mode == "fake-inline") {
        std::abort(); // the same driver, asked in the launcher's own process
    }
    return send(ProbeSim());
}

ProbeResult RunChild(std::vector<std::string> mode, std::chrono::milliseconds timeout = 15s) {
    ChildProbe child({}, std::move(mode));
    std::atomic<bool> cancel{false};
    return RunProbe(child, MakeProbeToken(), timeout, cancel);
}

// ------------------------------------------------------------ detections ---

struct Bench {
    TempFolder folder;
    std::deque<Script> scripts;
    std::vector<std::string> log;
    fs::path marker = InstanceMarkers(folder.path(), kProbeMarkerName).own(); // this process's

    // Each detection takes the next script; the last one repeats.
    GraphicsDetection::Options Options(std::chrono::milliseconds timeout = 10s) {
        GraphicsDetection::Options options;
        options.spawn = [this] {
            Script script = scripts.empty() ? Script{UsableReport()} : scripts.front();
            if (scripts.size() > 1) {
                scripts.pop_front();
            }
            return std::make_unique<ScriptedProbe>(std::move(script));
        };
        options.marker.emplace(folder.path(), kProbeMarkerName);
        options.timeout = timeout;
        options.log = [this](const std::string& line) { log.push_back(line); };
        return options;
    }
    bool Logged(std::string_view part) const {
        return std::any_of(log.begin(), log.end(),
                           [part](const std::string& line) { return line.find(part) != std::string::npos; });
    }
};

// PLAY until it starts or is refused, as the launcher's frames do.
PlayAnswer Play(GraphicsPlayCheck& check, GraphicsDetection& detection, Renderer choice) {
    PlayAnswer answer = check.Request(detection, choice);
    Eventually([&] {
        if (check.waiting()) {
            answer = check.Update(detection, choice);
        }
        return !check.waiting();
    });
    return answer;
}

PlayAnswer PlayWith(Script script, Renderer choice) {
    Bench bench;
    bench.scripts = {std::move(script)};
    GraphicsDetection detection(bench.Options(300ms));
    GraphicsPlayCheck check;
    return Play(check, detection, choice);
}

std::uint64_t EndedProcess() {
    ChildProbe child({}, {"exit7"});
    std::atomic<bool> cancel{false};
    RunProbe(child, MakeProbeToken(), 10s, cancel);
    return child.process_id();
}

// --------------------------------------------- 001-015 loader and instance ---

void Refused(const Report& report, Status status, const char* said) {
    CHECK(report.status == status);
    CHECK(!report.usable() && report.UsableNames().empty());
    CHECK(report.cause.find(said) != std::string::npos);
    CHECK(!report.advice.empty());
}

void NoLoader() {
    Refused(TsrGpuProbe::Probe({false, nullptr}), Status::NoLoader, "not installed");
}
void NoEntryPoint() {
    Refused(TsrGpuProbe::Probe({true, nullptr}), Status::NoEntryPoint, "damaged");
}
void NoCreateInstance() {
    Refused(ProbeWith([](sim::Driver& d) { d.absent = {"vkCreateInstance"}; }), Status::NoEntryPoint, "damaged");
}
void NoVersionFunction() {
    const Report report = ProbeWith([](sim::Driver& d) { d.absent = {"vkEnumerateInstanceVersion"}; });
    Refused(report, Status::OldRuntime, "supports only 1.0");
    CHECK(sim::driver.instances_created == 0);
}
void OldRuntime(std::uint32_t version, const char* text) {
    const Report report = ProbeWith([version](sim::Driver& d) { d.loader_version = version; });
    Refused(report, Status::OldRuntime, text);
    CHECK(report.cause.find("1.3 or newer") != std::string::npos);
    CHECK(sim::driver.instances_created == 0);
}
void Runtime10() {
    OldRuntime(VK_API_VERSION_1_0, "supports only 1.0");
}
void Runtime11() {
    OldRuntime(VK_API_VERSION_1_1, "supports only 1.1");
}
void Runtime12() {
    OldRuntime(VK_API_VERSION_1_2, "supports only 1.2");
}
void VersionQueryFails() {
    Refused(ProbeWith([](sim::Driver& d) { d.version_result = VK_ERROR_OUT_OF_HOST_MEMORY; }), Status::OldRuntime,
            "supports only 1.0");
}
void CreateFails(VkResult result, Status status, const char* said, const char* result_name) {
    const Report report = ProbeWith([result](sim::Driver& d) { d.create = result; });
    Refused(report, status, said);
    CHECK(report.instance == result_name);
    CHECK(sim::driver.instances_destroyed == 0);
}
void RuntimeWithoutDriver() {
    CreateFails(VK_ERROR_INCOMPATIBLE_DRIVER, Status::NoDriver, "No Vulkan graphics driver", "ErrorIncompatibleDriver");
}
void InitializationFails() {
    CreateFails(VK_ERROR_INITIALIZATION_FAILED, Status::InstanceFailed, "could not be started",
                "ErrorInitializationFailed");
}
void InstanceOutOfMemory() {
    CreateFails(VK_ERROR_OUT_OF_HOST_MEMORY, Status::InstanceFailed, "ErrorOutOfHostMemory", "ErrorOutOfHostMemory");
}
void InstanceLacksExtension() {
    CreateFails(VK_ERROR_EXTENSION_NOT_PRESENT, Status::InstanceFailed, "ErrorExtensionNotPresent",
                "ErrorExtensionNotPresent");
}
void Damaged(const char* entry, int created) {
    const Report report = ProbeWith([entry](sim::Driver& d) { d.absent = {entry}; });
    Refused(report, Status::NoEntryPoint, "damaged");
    CHECK(sim::driver.instances_created == created);
}
void NoEnumerateDevices() {
    Damaged("vkEnumeratePhysicalDevices", 1);
    CHECK(sim::driver.instances_destroyed == 1);
}
void NoDestroyInstance() {
    Damaged("vkDestroyInstance", 1);
}
void NoFeatureQuery() {
    Damaged("vkGetPhysicalDeviceFeatures2", 1);
    CHECK(sim::driver.instances_destroyed == 1);
    Damaged("vkEnumerateDeviceExtensionProperties", 1);
}

// ------------------------------------------------------------ 016-030 devices ---

void EnumerationFails() {
    const Report report = ProbeWith([](sim::Driver& d) { d.enumerate = VK_ERROR_INITIALIZATION_FAILED; });
    Refused(report, Status::EnumerationFailed, "ErrorInitializationFailed");
    CHECK(sim::driver.instances_destroyed == 1);
}
void NoDevices() {
    Refused(ProbeDevices({}), Status::NoDevice, "No Vulkan graphics driver");
}
void OneUsable() {
    const Report report = ProbeDevices({sim::Device{}});
    CHECK(report.usable() && report.cause.empty());
    CHECK(report.UsableNames() == std::vector<std::string>{"Sim GPU"});
    CHECK(report.runtime == VK_API_VERSION_1_3 && report.instance == "Success");
    CHECK(sim::driver.instances_created == 1 && sim::driver.instances_destroyed == 1);
}
void Lacks(const sim::Device& device, const char* missing) {
    const Report report = ProbeDevices({device});
    Refused(report, Status::Incompatible, "No graphics card here supports");
    CHECK(report.devices.size() == 1 && report.devices[0].missing.find(missing) != std::string::npos);
}
void DeviceTooOld() {
    sim::Device device;
    device.api = VK_API_VERSION_1_2;
    Lacks(device, "Vulkan 1.3");
}
void LacksSwapchain() {
    Lacks(sim::Without(VK_KHR_SWAPCHAIN_EXTENSION_NAME), VK_KHR_SWAPCHAIN_EXTENSION_NAME);
}
void LacksPushDescriptor() {
    Lacks(sim::Without(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME), VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME);
}
void LacksDivisor() {
    Lacks(sim::Without(VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME), VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME);
}
void LacksRobustness() {
    Lacks(sim::Without(VK_EXT_ROBUSTNESS_2_EXTENSION_NAME), VK_EXT_ROBUSTNESS_2_EXTENSION_NAME);
}
void LacksRobustBuffer() {
    sim::Device device;
    device.robust_buffer = false;
    Lacks(device, "robustBufferAccess2");
}
void LacksRobustImage() {
    sim::Device device;
    device.robust_image = false;
    Lacks(device, "robustImageAccess2");
}
void LacksNullDescriptor() {
    sim::Device device;
    device.null_descriptor = false;
    Lacks(device, "nullDescriptor");
}
void ExtensionQueryFails() {
    sim::Device device;
    device.extension_query_fails = true;
    Lacks(device, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
}
void OldAndNewCards() {
    sim::Device old{"Old integrated"};
    old.api = VK_API_VERSION_1_1;
    const Report report = ProbeDevices({old, sim::Device{"New discrete"}});
    CHECK(report.usable() && report.devices.size() == 2);
    CHECK(report.UsableNames() == std::vector<std::string>{"New discrete"});
    CHECK(!report.devices[0].missing.empty());
}
void OrderKept() {
    const Report report = ProbeDevices({sim::Device{"B card"}, sim::Device{"A card"}});
    CHECK((report.UsableNames() == std::vector<std::string>{"B card", "A card"}));
}
void DuplicatesAndMany() {
    const Report many = ProbeDevices(std::vector<sim::Device>(TsrGpuProbe::kMaxDevices + 4));
    CHECK(many.usable() && many.devices.size() == TsrGpuProbe::kMaxDevices);
    CHECK(TsrGpuProbe::Parse(TsrGpuProbe::Format(many, "7-1"), "7-1").has_value());
    sim::Device old{"Twin"};
    old.api = VK_API_VERSION_1_2;
    const Report report = ProbeDevices({old, sim::Device{"Twin"}, sim::Device{"Twin"}});
    CHECK(report.devices.size() == 3);
    CHECK(report.UsableNames() == std::vector<std::string>{"Twin"});
}

// ------------------------------------- 031-045 start, renderer and recovery ---

void Frames(GraphicsDetection& detection, int count, double seconds, bool wanted = true) {
    for (int i = 0; i < count; ++i) {
        detection.FrameShown(seconds, wanted);
    }
}
void NotBeforeThreeFrames() {
    Bench bench;
    GraphicsDetection detection(bench.Options());
    Frames(detection, kProbeAfterFrames - 1, 5.0);
    CHECK(detection.started() == 0 && detection.state() == GraphicsDetection::State::kNotAsked);
    CHECK(!fs::exists(bench.marker));
}
void NotBeforeHalfASecond() {
    Bench bench;
    GraphicsDetection detection(bench.Options());
    Frames(detection, 20, 0.2);
    CHECK(detection.started() == 0);
}
void StartsOnce() {
    Bench bench;
    GraphicsDetection detection(bench.Options());
    Frames(detection, 10, 0.6);
    CHECK(detection.started() == 1);
    detection.Wait();
    Frames(detection, 10, 0.6);
    CHECK(detection.started() == 1 && detection.result() && detection.result()->report.usable());
}
void NotForOtherRenderers() {
    Bench bench;
    GraphicsDetection detection(bench.Options());
    Frames(detection, 30, 2.0, UsesVulkan(kOpenGl));
    Frames(detection, 30, 2.0, UsesVulkan(kD3d11));
    CHECK(detection.started() == 0);
    CHECK(UsesVulkan(kVulkan) && UsesVulkan(kAuto));
}
void StartsWhenVulkanIsChosen() {
    Bench bench;
    GraphicsDetection detection(bench.Options());
    Frames(detection, 30, 2.0, false);
    Frames(detection, 1, 2.0, true);
    CHECK(detection.started() == 1);
}
void FramesDoNotWait() {
    Bench bench;
    bench.scripts = {{UsableReport(), 0, 60s}};
    GraphicsDetection detection(bench.Options(60s));
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 50; ++i) {
        detection.FrameShown(1.0, true);
        detection.Poll();
    }
    CHECK(std::chrono::steady_clock::now() - start < 1s);
    CHECK(detection.state() == GraphicsDetection::State::kPending);
    detection.Shutdown();
    CHECK(detection.result() && detection.result()->end == ProbeEnd::kCancelled);
}
void NoLoaderAtStart() {
    CHECK(!mapped_at_start);
    const ProbeResult result = RunChild({"modules"});
    CHECK(result.end == ProbeEnd::kAnswered && result.exit_code == 0);
}
std::string Names(const std::vector<RendererAttempt>& attempts) {
    std::string names;
    for (const RendererAttempt& attempt : attempts) {
        names += std::string(attempt.name) + (attempt.framebuffer_hint ? std::string("(") + attempt.framebuffer_hint + ")"
                                                                      : std::string()) + " ";
    }
    return names;
}
void WindowsStaysSoftware() {
    CHECK(Names(LauncherRendererAttempts(true, false, "windows")) == "software(0) ");
    CHECK(Names(LauncherRendererAttempts(true, true, "windows")) == "software(0) ");
}
void LinuxNeverAsksVulkan() {
    for (const char* video : {"x11", "wayland", "kmsdrm"}) {
        const std::string names = Names(LauncherRendererAttempts(false, false, video));
        CHECK(names.starts_with("opengl opengles2 software("));
        CHECK(names.find("vulkan") == std::string::npos && names.find("gpu") == std::string::npos);
    }
}
void RecoveryIsSoftware() {
    CHECK(Names(LauncherRendererAttempts(false, true, "x11")) == "software(0) ");
}
void SoftwareSurface() {
    CHECK(Names(LauncherRendererAttempts(false, true, "wayland")) == "software(opengl) ");
}
struct Made {
    int id;
};
// Which attempts are created and which of those draw, by position; the chosen one's position, or -1.
int Chosen(const std::vector<RendererAttempt>& attempts, std::set<std::string> creates, std::set<std::string> draws,
           int* destroyed = nullptr) {
    std::deque<Made> made;
    Made* chosen = FirstRenderer(
        attempts,
        [&](const RendererAttempt& attempt) -> Made* {
            if (!creates.contains(attempt.name)) {
                return nullptr;
            }
            for (int i = 0; i < static_cast<int>(attempts.size()); ++i) {
                if (std::string_view(attempts[i].name) == attempt.name) {
                    made.push_back({i});
                }
            }
            return &made.back();
        },
        [&](Made* renderer) { return draws.contains(attempts[renderer->id].name); },
        [&](Made*) {
            if (destroyed) {
                ++*destroyed;
            }
        });
    return chosen ? chosen->id : -1;
}
void FallsBackWhenNotCreated() {
    const auto attempts = LauncherRendererAttempts(false, false, "x11");
    CHECK(Chosen(attempts, {"opengl", "software"}, {"opengl"}) == 0);
    CHECK(Chosen(attempts, {"software"}, {}) == 2);
}
void FallsBackWhenNotDrawing() {
    int destroyed = 0;
    CHECK(Chosen(LauncherRendererAttempts(false, false, "x11"), {"opengl", "opengles2", "software"}, {}, &destroyed) == 2);
    CHECK(destroyed == 2);
}
void NothingWorks() {
    CHECK(Chosen(LauncherRendererAttempts(false, false, "x11"), {}, {}) == -1);
}
void RendererMarker() {
    TempFolder folder;
    InstanceMarkers markers(folder.path(), kRendererMarkerName);
    CHECK(!markers.TakeInterrupted());
    CHECK(markers.Mark() && fs::exists(markers.own()));
    // The start that made it is gone.
    InstanceMarkers later(folder.path(), kRendererMarkerName, {1, 1},
                          [](const ProcessIdentity&) { return ProcessState::kGone; });
    CHECK(later.TakeInterrupted());
    CHECK(!later.TakeInterrupted());
    CHECK(markers.Mark() && markers.Clear());
    CHECK(!later.TakeInterrupted() && !InstanceMarkers({}, kRendererMarkerName).TakeInterrupted());
}

// ----------------------------------------------- 046-060 choice and PLAY ---

std::string Saved(const fs::path& file, std::string_view contents) {
    Write(file, contents);
    return LauncherSettings(file).Get(kRendererKey, kDefaultRenderer);
}
void OldConfigurations() {
    TempFolder folder;
    CHECK(TsrRenderer::ParseChoice(Saved(folder.path() / "a.ini", "renderer=opengl\n")) == kOpenGl);
    CHECK(TsrRenderer::ParseChoice(Saved(folder.path() / "b.ini", "renderer=auto\n")) == kAuto);
    CHECK(TsrRenderer::ParseChoice(Saved(folder.path() / "c.ini", "display_mode=windowed\n")) == kVulkan);
    CHECK(TsrRenderer::ParseChoice(Saved(folder.path() / "d.ini", "renderer=d3d11\n")) ==
          (TsrRenderer::Direct3D11Available ? kD3d11 : kVulkan));
}
void MissingOrInvalidConfiguration() {
    TempFolder folder;
    CHECK(LauncherSettings(folder.path() / "none.ini").Get(kRendererKey, kDefaultRenderer) == "vulkan");
    CHECK(Saved(folder.path() / "bad.ini", "renderer=directx\n\x01\x02 junk\n=\n") == "vulkan");
}
void PreferencesKept() {
    TempFolder folder;
    const fs::path file = folder.path() / "tsr.ini";
    Write(file, "# kept\nrenderer=opengl\ngraphics_card=Old GPU\nother_key=1\n");
    LauncherSettings settings(file);
    settings.Set(kVSyncKey, "0");
    CHECK(settings.Save());
    std::ifstream in(file);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(text.find("renderer=opengl") != std::string::npos && text.find("graphics_card=Old GPU") != std::string::npos);
    CHECK(text.find("other_key=1") != std::string::npos && text.find("# kept") != std::string::npos);
}
void StartsWithoutDetection(Renderer choice) {
    Bench bench;
    bench.scripts = {{UnusableReport(), 1}};
    GraphicsDetection detection(bench.Options());
    GraphicsPlayCheck check;
    const PlayAnswer answer = check.Request(detection, choice);
    CHECK(answer.verdict == PlayVerdict::kStart && answer.skip_vulkan.empty() && !check.waiting());
    CHECK(detection.started() == 0);
}
void OpenGlStartsAtOnce() {
    StartsWithoutDetection(kOpenGl);
}
void Direct3dStartsAtOnce() {
    StartsWithoutDetection(kD3d11);
}
void VulkanUsableStarts() {
    Bench bench;
    GraphicsDetection detection(bench.Options());
    GraphicsPlayCheck check;
    CHECK(Play(check, detection, kVulkan).verdict == PlayVerdict::kStart);
    // The answer is good for the next PLAY too.
    CHECK(check.Request(detection, kVulkan).verdict == PlayVerdict::kStart && detection.started() == 1);
}
void Refusal(const PlayAnswer& answer, const char* cause) {
    CHECK(answer.verdict == PlayVerdict::kRefuse && answer.skip_vulkan.empty());
    CHECK(answer.cause.find(cause) != std::string::npos);
    CHECK(answer.advice.find("OpenGL") != std::string::npos);
}
void VulkanUnusableRefused() {
    Refusal(PlayWith({UnusableReport()}, kVulkan), "No Vulkan graphics driver");
}
void VulkanCrashRefused() {
    Refusal(PlayWith({Report{}, 0xC0000005u}, kVulkan), "driver stopped");
}
void VulkanTimeoutRefused() {
    Refusal(PlayWith({UsableReport(), 0, 60s}, kVulkan), "did not answer");
}
void AnsweredAsTimeRanOut() {
    CHECK(PlayWith({UsableReport(), 0, 60s, true, true}, kVulkan).verdict == PlayVerdict::kStart);
    Refusal(PlayWith({UnusableReport(), 0, 60s, true, true}, kVulkan), "No Vulkan graphics driver");
    Refusal(PlayWith({UsableReport(), 5, 60s, true, true}, kVulkan), "did not answer");
}
void CheckCannotRun() {
    const PlayAnswer answer = PlayWith({UsableReport(), 0, 0ms, false}, kVulkan);
    CHECK(answer.verdict == PlayVerdict::kStart && answer.cause.empty());
}
void AutoUsable() {
    const PlayAnswer answer = PlayWith({UsableReport()}, kAuto);
    CHECK(answer.verdict == PlayVerdict::kStart && answer.skip_vulkan.empty());
}
void AutoUnusable() {
    const PlayAnswer answer = PlayWith({UnusableReport()}, kAuto);
    CHECK(answer.verdict == PlayVerdict::kStart);
    CHECK(answer.skip_vulkan == UnusableReport().cause);
}
void AutoCrash() {
    const PlayAnswer answer = PlayWith({Report{}, 134}, kAuto);
    CHECK(answer.verdict == PlayVerdict::kStart && answer.skip_vulkan.find("driver stopped") != std::string::npos);
}
void ChangedWhileWaiting() {
    Bench bench;
    bench.scripts = {{UsableReport(), 0, 60s}};
    GraphicsDetection detection(bench.Options(60s));
    GraphicsPlayCheck check;
    CHECK(check.Request(detection, kVulkan).verdict == PlayVerdict::kWait && check.waiting());
    CHECK(check.Update(detection, kVulkan).verdict == PlayVerdict::kWait && check.waiting());
    CHECK(check.Update(detection, kOpenGl).verdict == PlayVerdict::kStart && !check.waiting());
}
void TheGameIsToldToSkip() {
    int asked = 0;
    const auto vulkan = [&asked](std::string&) {
        ++asked;
        return true;
    };
    SetAutoSkipVulkan("The driver stopped.");
    const char* handed = std::getenv(TsrGpuProbe::kAutoSkipVulkanVariable);
    CHECK(handed && std::string(handed) == "The driver stopped.");
    const auto resolution = TsrRenderer::ResolveAtStart(kAuto, handed, vulkan);
    CHECK(resolution.backend == TsrRenderer::Backend::OpenGL && asked == 0);
    SetAutoSkipVulkan("");
    const char* cleared = std::getenv(TsrGpuProbe::kAutoSkipVulkanVariable);
    CHECK(!cleared || !*cleared);
    CHECK(TsrRenderer::ResolveAtStart(kAuto, cleared, vulkan).backend == TsrRenderer::Backend::Vulkan && asked == 1);
}

// ------------------------------------------------- 061-075 the process ---

void ChildAnswers() {
    const ProbeResult result = RunChild({"good"});
    CHECK(result.end == ProbeEnd::kAnswered && result.exit_code == 0);
    CHECK(result.report.usable() && result.report.UsableNames() == std::vector<std::string>{"Sim GPU"});
}
void Crashes(const char* mode) {
    const ProbeResult result = RunChild({mode});
    CHECK(result.end == ProbeEnd::kCrashed && result.exit_code != 0);
    CHECK(!TroubleOf(result).cause.empty());
}
void ChildSegfaults() {
    Crashes("segfault");
}
void ChildAborts() {
    Crashes("abort");
}
void ChildExits() {
    const ProbeResult result = RunChild({"exit7"});
    CHECK(result.end == ProbeEnd::kCrashed && result.exit_code == 7);
}
void ChildHangs() {
    ChildProbe child({}, {"hang"});
    std::atomic<bool> cancel{false};
    const ProbeResult result = RunProbe(child, MakeProbeToken(), 400ms, cancel);
    CHECK(result.end == ProbeEnd::kTimedOut && result.ms >= 400 && result.ms < 5000);
    CHECK(child.process_id() && Eventually([&] { return !Running(child.process_id()); }));
}
void ChildCancelled() {
    ChildProbe child({}, {"hang"});
    std::atomic<bool> cancel{false};
    std::thread later([&cancel] {
        std::this_thread::sleep_for(200ms);
        cancel = true;
    });
    const ProbeResult result = RunProbe(child, MakeProbeToken(), 60s, cancel);
    later.join();
    CHECK(result.end == ProbeEnd::kCancelled && result.ms < 5000);
    CHECK(Eventually([&] { return !Running(child.process_id()); }));
}
void Unreadable(const char* mode) {
    const ProbeResult result = RunChild({mode});
    CHECK(result.end == ProbeEnd::kCrashed && result.report.devices.empty());
}
void ChildSendsGarbage() {
    Unreadable("garbage");
}
void ChildSendsCutAnswer() {
    Unreadable("truncated");
}
void ChildSendsOldAnswer() {
    Unreadable("stale");
}
void ChildSendsTooMuch() {
    Unreadable("huge");
}
void NoProgram() {
    TempFolder folder;
    ChildProbe child(folder.path() / "no-such-program", {"good"});
    std::atomic<bool> cancel{false};
    const ProbeResult result = RunProbe(child, MakeProbeToken(), 10s, cancel);
#ifdef _WIN32
    CHECK(result.end == ProbeEnd::kNotStarted);
#else
    CHECK(result.end == ProbeEnd::kNotStarted || result.end == ProbeEnd::kCrashed);
#endif
}
void TwoAtOnce() {
    const std::string first_token = MakeProbeToken(), second_token = MakeProbeToken();
    CHECK(first_token != second_token);
    ProbeResult first, second;
    std::thread other([&first] { first = RunChild({"good"}); });
    second = RunChild({"good"});
    other.join();
    CHECK(first.end == ProbeEnd::kAnswered && second.end == ProbeEnd::kAnswered);
}
void DroppedProbeEndsItsProcess() {
    std::uint64_t process = 0;
    {
        ChildProbe child({}, {"hang"});
        CHECK(child.Start(MakeProbeToken()));
        process = child.process_id();
        CHECK(Running(process));
    }
    CHECK(Eventually([process] { return !Running(process); }));
}
void KilledLauncherTakesItsProbe() {
    TempFolder folder;
    const fs::path file = folder.path() / "grandchild";
    ChildProbe launcher({}, {"spawn-hang", file.lexically_relative(fs::temp_directory_path()).generic_string()});
    CHECK(launcher.Start(MakeProbeToken()));
    REQUIRE(Eventually([&] { return fs::exists(file); }));
    std::uint64_t probe = 0;
    std::ifstream(file) >> probe;
    CHECK(probe && Running(probe));
    launcher.Kill();
    CHECK(launcher.WaitExit(5s));
    CHECK(Eventually([probe] { return !Running(probe); }));
}
int OpenHandles() {
#ifdef _WIN32
    DWORD count = 0;
    GetProcessHandleCount(GetCurrentProcess(), &count);
    return static_cast<int>(count);
#else
    int count = 0;
    for ([[maybe_unused]] const auto& entry : fs::directory_iterator("/proc/self/fd")) {
        ++count;
    }
    return count;
#endif
}
void NothingLeaks() {
    RunChild({"good"});
    const int before = OpenHandles();
    for (int i = 0; i < 4; ++i) {
        RunChild({"good"});
        RunChild({"abort"});
        RunChild({"hang"}, 100ms);
    }
#ifdef _WIN32
    CHECK(OpenHandles() <= before + 6); // the system's own come and go
#else
    CHECK(OpenHandles() == before);
#endif
    ChildProbe child({}, {"abort"});
    std::atomic<bool> cancel{false};
    RunProbe(child, MakeProbeToken(), 10s, cancel);
    CHECK(!Running(child.process_id()));
#ifndef _WIN32
    int status = 0;
    CHECK(waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD);
#endif
}

// ------------------------------------- 076-081 later starts and instances ---

// Leaves the detection's marker as the launcher with that process number would.
fs::path Owner(const Bench& bench, std::uint64_t process) {
    const fs::path file = InstanceMarkers(bench.folder.path(), kProbeMarkerName).PathOf(IdentityOf(process));
    Write(file, "pending\n");
    return file;
}
void CrashIsRememberedOnce() {
    Bench bench;
    bench.scripts = {{Report{}, 139}};
    {
        GraphicsDetection detection(bench.Options());
        detection.Begin();
        detection.Wait();
        CHECK(detection.result()->end == ProbeEnd::kCrashed && fs::exists(bench.marker));
    }
    fs::remove(bench.marker); // that launcher closed, leaving it behind
    const fs::path left = Owner(bench, EndedProcess());
    GraphicsDetection next(bench.Options());
    CHECK(next.state() == GraphicsDetection::State::kSkipped && !fs::exists(left));
    Frames(next, 20, 2.0);
    CHECK(next.started() == 0 && bench.Logged("did not finish"));
}
void TheStartAfterAsksAgain() {
    Bench bench;
    Owner(bench, EndedProcess());
    { GraphicsDetection skipped(bench.Options()); }
    GraphicsDetection next(bench.Options());
    CHECK(next.state() == GraphicsDetection::State::kNotAsked);
    Frames(next, 5, 2.0);
    CHECK(next.started() == 1);
}
void AnswerClearsTheMarker() {
    Bench bench;
    GraphicsDetection detection(bench.Options());
    detection.Begin();
    CHECK(fs::exists(bench.marker));
    detection.Wait();
    CHECK(!fs::exists(bench.marker));
}
void ClosingClearsTheMarker() {
    Bench bench;
    bench.scripts = {{UsableReport(), 0, 60s}};
    {
        GraphicsDetection detection(bench.Options(60s));
        detection.Begin();
        CHECK(fs::exists(bench.marker));
    }
    CHECK(!fs::exists(bench.marker) && bench.Logged("cancelled"));
}
void AnotherLauncherStillAsking() {
    Bench bench;
    ChildProbe other({}, {"hang"});
    CHECK(other.Start(MakeProbeToken()));
    const fs::path theirs = Owner(bench, other.process_id());
    GraphicsDetection detection(bench.Options());
    CHECK(detection.state() == GraphicsDetection::State::kNotAsked && fs::exists(theirs));
    detection.Begin();
    detection.Wait();
    CHECK(fs::exists(theirs) && !fs::exists(bench.marker));
}
void PlayAsksAfterSkip() {
    Bench bench;
    Owner(bench, EndedProcess());
    GraphicsDetection detection(bench.Options());
    GraphicsPlayCheck check;
    CHECK(Play(check, detection, kVulkan).verdict == PlayVerdict::kStart && detection.started() == 1);
}

// ------------------------------------------- 091-100 log and packaging ---

void LogOfAnAnswer() {
    ProbeResult result{ProbeEnd::kAnswered, ProbeDevices({sim::Device{"Card"}}), 0, 42};
    const std::string line = DetectionLogLines(result).front();
    for (const char* part : {"42 ms", "Vulkan loader found", "runtime 1.3", "required 1.3", "instance Success",
                             "1 device(s)", "1 usable"}) {
        CHECK(line.find(part) != std::string::npos);
    }
}
void LogOfEachDevice() {
    sim::Device old{"Old"};
    old.api = VK_API_VERSION_1_1;
    const auto lines = DetectionLogLines({ProbeEnd::kAnswered, ProbeDevices({old}), 0, 1});
    CHECK(lines.size() == 3);
    CHECK(lines[1].find("graphics device \"Old\": Vulkan 1.1, not usable, lacks Vulkan 1.3") == 0);
    CHECK(lines[2].find("Vulkan unavailable: No graphics card") == 0);
}
void LogOfACrash() {
    CHECK(DetectionLogLines({ProbeEnd::kCrashed, {}, 0xC0000005u, 9}).front().find("exit code 0xc0000005") !=
          std::string::npos);
    CHECK(DetectionLogLines({ProbeEnd::kCrashed, {}, 0, 9}).front().find("unreadable answer") != std::string::npos);
}
void LogOfOtherEnds() {
    CHECK(DetectionLogLines({ProbeEnd::kTimedOut, {}, 0, 15000}).front().find("timed out after 15000 ms") !=
          std::string::npos);
    CHECK(DetectionLogLines({ProbeEnd::kCancelled, {}, 0, 1}).front().find("cancelled") != std::string::npos);
    CHECK(DetectionLogLines({}).front().find("could not start") != std::string::npos);
}
void NoLinePerFrame() {
    Bench bench;
    GraphicsDetection detection(bench.Options());
    Frames(detection, 5, 1.0);
    detection.Wait();
    const size_t lines = bench.log.size();
    for (int i = 0; i < 500; ++i) {
        detection.FrameShown(9.0, true);
        detection.Poll();
    }
    CHECK(lines >= 2 && bench.log.size() == lines);
}
void LogSurvivesScrubbing() {
    Bench bench;
    bench.scripts = {{UsableReport("NVIDIA GeForce RTX 3080")}};
    GraphicsDetection detection(bench.Options());
    detection.Begin();
    detection.Wait();
    std::string text;
    for (const std::string& line : bench.log) {
        text += "Launcher: " + line + "\n";
    }
    PrivateFacts facts;
    facts.user_names = {"Alice"};
    facts.install_folders = {Utf8(bench.folder.path())};
    CHECK(ScrubText(text, facts) == text);
    CHECK(text.find("NVIDIA GeForce RTX 3080") != std::string::npos);
    CHECK(text.find(Utf8(bench.folder.path().filename())) == std::string::npos);
}
void LogStaysSmall() {
    std::vector<sim::Device> devices(TsrGpuProbe::kMaxDevices, sim::Device{std::string(250, 'g')});
    for (sim::Device& device : devices) {
        device.extensions.clear();
    }
    size_t bytes = 0;
    const Report report = ProbeDevices(devices);
    for (const std::string& line : DetectionLogLines({ProbeEnd::kAnswered, report, 0, 1})) {
        bytes += line.size() + 1;
    }
    CHECK(bytes < 16 * 1024);
    CHECK(TsrGpuProbe::Format(report, "1-1").size() < TsrGpuProbe::kMaxAnswerBytes);
}
void AnswerRoundTrip() {
    Report report = UnusableReport();
    report.cause = "two\nlines\tand a tab";
    report.devices = {{"name\nwith\tbreaks", VK_API_VERSION_1_2, "Vulkan 1.3"}};
    report.loader_ms = 3, report.instance_ms = 4, report.devices_ms = 5;
    const auto back = TsrGpuProbe::Parse(TsrGpuProbe::Format(report, "9-2"), "9-2");
    REQUIRE(back.has_value());
    CHECK(back->cause == "two lines and a tab" && back->devices[0].name == "name with breaks");
    CHECK(back->status == report.status && back->loader_ms == 3 && back->instance_ms == 4 && back->devices_ms == 5);
    // A claim that contradicts the devices is no answer.
    report.status = Status::Usable;
    CHECK(!TsrGpuProbe::Parse(TsrGpuProbe::Format(report, "9-2"), "9-2"));
}
void ReleaseGuard() {
    const fs::path source = PathFromUtf8(TSR_SOURCE_DIR);
#ifdef _WIN32
    const auto quoted = [](const fs::path& path) { return L"\"" + path.wstring() + L"\""; };
    const std::wstring command = L"powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File " +
                                 quoted(source / "tests/launcher_no_vulkan_release_tests.ps1") + L" -Program " +
                                 quoted(CurrentExecutablePath()) + L" -Linked " + quoted(PathFromUtf8(TSR_VULKAN_LINKED));
    CHECK(_wsystem(command.c_str()) == 0);
#else
    const std::string command = "bash \"" + Utf8(source / "tools/package-linux.sh") + "\" --self-test";
    CHECK(std::system(command.c_str()) == 0);
#endif
}
void ProbeAgreesWithTheRenderer() {
    sim::Device old{"Old"}, weak{"Weak"};
    old.api = VK_API_VERSION_1_2;
    weak.null_descriptor = false;
    const Report report = ProbeDevices({sim::Device{}, old, weak, sim::Without(VK_KHR_SWAPCHAIN_EXTENSION_NAME)});
    auto [result, instance] = Vulkan::CreateProbeInstance();
    REQUIRE(result == vk::Result::eSuccess);
    const auto [devices_result, devices] = instance->enumeratePhysicalDevices();
    REQUIRE(devices.size() == report.devices.size());
    for (size_t i = 0; i < devices.size(); ++i) {
        CHECK(Vulkan::IsDeviceUsable(devices[i]) == report.devices[i].missing.empty());
    }
}

// ------------------------------------------------- 101-120 counterproofs ---

// The check accepts the launcher's behaviour and rejects the defect.
template <typename Check, typename Right, typename Wrong>
void Counterproof(Check check, Right right, Wrong wrong) {
    CHECK(check(right));
    CHECK(!check(wrong));
}

void FatalCreateInstance() {
    Counterproof(
        [](const char* mode) {
            const ProbeResult result = RunChild({mode});
            return result.end == ProbeEnd::kAnswered && result.report.status == Status::NoDriver;
        },
        "safe-create", "fatal-create");
}
void WindowsSkippingTheCheck() {
    Counterproof(
        [](const char* mode) {
            const ProbeResult result = RunChild({mode});
            return result.end == ProbeEnd::kAnswered && result.report.status == Status::OldRuntime;
        },
        "safe-old", "old-windows");
}
void LoaderNeededToStart() {
    Counterproof(
        [](const fs::path& program) {
            ChildProbe child(program, {"modules"});
            std::atomic<bool> cancel{false};
            const ProbeResult result = RunProbe(child, MakeProbeToken(), 15s, cancel);
            return result.end != ProbeEnd::kNotStarted && result.exit_code == 0;
        },
        fs::path(), fs::path(TSR_VULKAN_LINKED));
}
using Asker = std::function<PlayAnswer(GraphicsPlayCheck&, GraphicsDetection&, Renderer)>;
bool StartsAtOnce(Renderer choice, const Asker& play) {
    Bench bench;
    bench.scripts = {{UnusableReport()}};
    GraphicsDetection detection(bench.Options());
    GraphicsPlayCheck check;
    return play(check, detection, choice).verdict == PlayVerdict::kStart && detection.started() == 0;
}
const Asker kAsIs = [](GraphicsPlayCheck& check, GraphicsDetection& detection, Renderer choice) {
    return Play(check, detection, choice);
};
const Asker kAlwaysVulkan = [](GraphicsPlayCheck& check, GraphicsDetection& detection, Renderer) {
    return Play(check, detection, kVulkan);
};
void Direct3dNeedingVulkan() {
    Counterproof([](const Asker& play) { return StartsAtOnce(kD3d11, play); }, kAsIs, kAlwaysVulkan);
}
void OpenGlNeedingVulkan() {
    Counterproof([](const Asker& play) { return StartsAtOnce(kOpenGl, play); }, kAsIs, kAlwaysVulkan);
}
void FirstFrameWaiting() {
    Counterproof(
        [](void (*step)(GraphicsDetection&)) {
            Bench bench;
            bench.scripts = {{UsableReport(), 0, 60s}};
            GraphicsDetection detection(bench.Options(700ms));
            bool smooth = true;
            for (int i = 0; i < 8; ++i) {
                const auto start = std::chrono::steady_clock::now();
                step(detection);
                smooth &= std::chrono::steady_clock::now() - start < 600ms;
            }
            return smooth;
        },
        +[](GraphicsDetection& detection) {
            detection.FrameShown(1.0, true);
            detection.Poll();
        },
        +[](GraphicsDetection& detection) {
            detection.FrameShown(1.0, true);
            detection.Wait();
        });
}
void FailureEndsTheLauncher() {
    Counterproof([](const char* mode) { return RunChild({mode}).end == ProbeEnd::kAnswered; }, "fake-survive",
                 "fake-inline");
}
void NoTimeout() {
    Counterproof(
        [](std::chrono::milliseconds timeout) {
            GraphicsDetection::Options options;
            options.spawn = [] { return std::make_unique<ChildProbe>(fs::path(), std::vector<std::string>{"hang"}); };
            options.timeout = timeout;
            GraphicsDetection detection(options);
            detection.Begin();
            // The test's own bound: a detection without one is ended when the scenario leaves.
            return Eventually(
                [&detection] {
                    detection.Poll();
                    return detection.result() && detection.result()->end == ProbeEnd::kTimedOut;
                },
                4s);
        },
        std::chrono::milliseconds(500), std::chrono::milliseconds(1h));
    CHECK(kProbeTimeout >= 5s && kProbeTimeout <= 30s);
}
class Forgetful final : public ProbeProcess {
public:
    explicit Forgetful(ChildProbe& child) : child_(child) {}
    bool Start(const std::string& token) override { return child_.Start(token); }
    bool WaitExit(std::chrono::milliseconds wait) override { return child_.WaitExit(wait); }
    void Kill() override {}
    std::uint32_t ExitCode() const override { return child_.ExitCode(); }
    const std::string& Output() const override { return child_.Output(); }

private:
    ChildProbe& child_; // outlives this: nothing ends it
};
void OrphanedProcess() {
    std::vector<std::unique_ptr<ChildProbe>> left;
    Counterproof(
        [&left](bool ends_it) {
            auto child = std::make_unique<ChildProbe>(fs::path(), std::vector<std::string>{"hang"});
            std::atomic<bool> cancel{false};
            std::uint64_t process = 0;
            if (ends_it) {
                RunProbe(*child, MakeProbeToken(), 200ms, cancel);
                process = child->process_id();
                child.reset();
            } else {
                Forgetful probe(*child);
                RunProbe(probe, MakeProbeToken(), 200ms, cancel);
                process = child->process_id();
                left.push_back(std::move(child));
            }
            return Eventually([process] { return !Running(process); }, 2s);
        },
        true, false);
}
using Parser = std::function<bool(std::string, std::string_view)>;
const Parser kParse = [](std::string text, std::string_view token) {
    return TsrGpuProbe::Parse(text, token).has_value();
};
void CutAnswerAccepted() {
    Counterproof(
        [](const Parser& accepts) {
            const std::string whole = TsrGpuProbe::Format(UsableReport(), "5-1");
            bool refused = accepts(whole, "5-1");
            for (size_t length = 0; refused && length < whole.size(); ++length) {
                refused = !accepts(whole.substr(0, length), "5-1");
            }
            return refused;
        },
        kParse, Parser([](std::string text, std::string_view token) {
            if (!text.ends_with("\nend\n")) {
                text += "\nend\n";
            }
            return TsrGpuProbe::Parse(text, token).has_value();
        }));
}
void EarlierAnswerAccepted() {
    Counterproof(
        [](const Parser& accepts) { return !accepts(TsrGpuProbe::Format(UsableReport(), "5-1"), "5-2"); }, kParse,
        Parser([](std::string text, std::string_view) {
            const size_t start = text.find("token=") + 6;
            const std::string own = text.substr(start, text.find('\n', start) - start);
            return TsrGpuProbe::Parse(text, own).has_value();
        }));
}
void WeakCardAccepted() {
    Counterproof(
        [](bool (*usable)(const Report&)) {
            sim::Device weak;
            weak.robust_image = false;
            return !usable(ProbeDevices({weak}));
        },
        +[](const Report& report) { return report.usable(); },
        +[](const Report& report) { return report.devices[0].api >= VK_API_VERSION_1_3; });
}
void ExplicitChoiceReplaced() {
    Counterproof(
        [](const Asker& play) {
            Bench bench;
            bench.scripts = {{UnusableReport()}};
            GraphicsDetection detection(bench.Options());
            GraphicsPlayCheck check;
            const PlayAnswer answer = play(check, detection, kVulkan);
            return answer.verdict == PlayVerdict::kRefuse && answer.skip_vulkan.empty();
        },
        kAsIs, Asker([](GraphicsPlayCheck& check, GraphicsDetection& detection, Renderer) {
            return Play(check, detection, kAuto);
        }));
}
void PlayTwice() {
    // Two presses while the answer is on its way, one after it: how often the game starts.
    const auto starts = [](bool guarded) {
        Bench bench;
        bench.scripts = {{UsableReport(), 0, 100ms}};
        GraphicsDetection detection(bench.Options());
        GraphicsPlayCheck only;
        std::vector<std::unique_ptr<GraphicsPlayCheck>> each;
        PlayGate gate;
        int started = 0;
        const auto apply = [&](const PlayAnswer& answer) {
            if (answer.verdict == PlayVerdict::kStart) {
                started += guarded ? gate.Request(false, true, [] { return true; }) == PlayRequest::kStarting : 1;
            }
        };
        const auto press = [&] {
            if (!guarded) {
                each.push_back(std::make_unique<GraphicsPlayCheck>());
                apply(each.back()->Request(detection, kVulkan));
            } else if (!gate.starting() && !only.waiting()) {
                apply(only.Request(detection, kVulkan));
            }
        };
        const auto frame = [&] {
            if (guarded && only.waiting()) {
                const PlayAnswer answer = only.Update(detection, kVulkan);
                if (!only.waiting()) {
                    apply(answer);
                }
            }
            for (auto& check : each) {
                if (check->waiting()) {
                    apply(check->Update(detection, kVulkan));
                }
            }
        };
        press();
        press();
        Eventually([&] {
            frame();
            detection.Poll();
            return detection.result() != nullptr;
        });
        frame();
        press();
        return started;
    };
    Counterproof([&starts](bool guarded) { return starts(guarded) == 1; }, true, false);
}
void DetectionEveryFrame() {
    Counterproof(
        [](bool per_frame) {
            Bench bench;
            GraphicsDetection detection(bench.Options());
            for (int i = 0; i < 40; ++i) {
                detection.FrameShown(2.0, true);
                if (per_frame) {
                    detection.Begin();
                }
                detection.Wait();
            }
            return detection.started() == 1;
        },
        false, true);
}
void FailureKeptForGood() {
    Counterproof(
        [](bool cached) {
            Bench bench;
            bench.scripts = {{Report{}, 139}, {UsableReport()}};
            GraphicsDetection detection(bench.Options());
            GraphicsPlayCheck check;
            if (Play(check, detection, kVulkan).verdict != PlayVerdict::kRefuse) {
                return false;
            }
            if (cached) {
                return TroubleOf(*detection.result()).cause.empty();
            }
            return Play(check, detection, kVulkan).verdict == PlayVerdict::kStart;
        },
        false, true);
}
void NoSoftwareFallback() {
    auto without = LauncherRendererAttempts(false, false, "x11");
    without.pop_back();
    Counterproof(
        [](const std::vector<RendererAttempt>& attempts) {
            const int chosen = Chosen(attempts, {"software"}, {});
            return chosen >= 0 && std::string_view(attempts[chosen].name) == "software";
        },
        LauncherRendererAttempts(false, false, "x11"), without);
}
class Stoppable final : public ProbeProcess {
public:
    explicit Stoppable(std::atomic<bool>& stop) : child_({}, {"hang"}), stop_(stop) {}
    bool Start(const std::string& token) override { return child_.Start(token); }
    bool WaitExit(std::chrono::milliseconds wait) override {
        if (stop_) {
            child_.Kill(); // ended from outside, with no cancel
        }
        return child_.WaitExit(wait);
    }
    void Kill() override { child_.Kill(); }
    std::uint32_t ExitCode() const override { return child_.ExitCode(); }
    const std::string& Output() const override { return child_.Output(); }

private:
    ChildProbe child_;
    std::atomic<bool>& stop_;
};
void ClosingTakenForACrash() {
    Counterproof(
        [](bool cancels) {
            Bench bench;
            std::atomic<bool> stop{false};
            GraphicsDetection::Options options = bench.Options(60s);
            options.spawn = [&stop] { return std::make_unique<Stoppable>(stop); };
            GraphicsDetection detection(options);
            detection.Begin();
            std::this_thread::sleep_for(100ms);
            if (cancels) {
                detection.Shutdown();
            } else {
                stop = true;
                detection.Wait();
            }
            return detection.result()->end == ProbeEnd::kCancelled && !fs::exists(bench.marker);
        },
        true, false);
}
void RecoveryAskingVulkan() {
    Counterproof(
        [](bool recovering) {
            for (const RendererAttempt& attempt : LauncherRendererAttempts(false, recovering, "x11")) {
                if (std::string_view(attempt.name) != "software" || !attempt.framebuffer_hint) {
                    return false;
                }
            }
            return true;
        },
        true, false);
}

const Scenario kScenarios[] = {
    {1, "no Vulkan loader", NoLoader},
    {2, "a loader without vkGetInstanceProcAddr", NoEntryPoint},
    {3, "a loader without vkCreateInstance", NoCreateInstance},
    {4, "a loader without vkEnumerateInstanceVersion", NoVersionFunction},
    {5, "Vulkan 1.0 runtime", Runtime10},
    {6, "Vulkan 1.1 runtime", Runtime11},
    {7, "Vulkan 1.2 runtime", Runtime12},
    {8, "the version query fails", VersionQueryFails},
    {9, "a runtime without a driver", RuntimeWithoutDriver},
    {10, "instance creation fails", InitializationFails},
    {11, "instance creation out of memory", InstanceOutOfMemory},
    {12, "instance extension refused", InstanceLacksExtension},
    {13, "no device enumeration function", NoEnumerateDevices},
    {14, "no instance destruction function", NoDestroyInstance},
    {15, "no feature or extension query", NoFeatureQuery},
    {16, "device enumeration returns an error", EnumerationFails},
    {17, "no devices", NoDevices},
    {18, "one usable device", OneUsable},
    {19, "device below Vulkan 1.3", DeviceTooOld},
    {20, "no swapchain", LacksSwapchain},
    {21, "no push descriptors", LacksPushDescriptor},
    {22, "no vertex attribute divisor", LacksDivisor},
    {23, "no robustness2", LacksRobustness},
    {24, "no robustBufferAccess2", LacksRobustBuffer},
    {25, "no robustImageAccess2", LacksRobustImage},
    {26, "no nullDescriptor", LacksNullDescriptor},
    {27, "the extension query fails", ExtensionQueryFails},
    {28, "incompatible integrated, compatible discrete card", OldAndNewCards},
    {29, "several usable cards, in order", OrderKept},
    {30, "cards of the same name, and more than the list holds", DuplicatesAndMany},
    {31, "no detection before the third frame", NotBeforeThreeFrames},
    {32, "no detection before half a second", NotBeforeHalfASecond},
    {33, "one detection after the first frames", StartsOnce},
    {34, "OpenGL and Direct3D 11 start no detection", NotForOtherRenderers},
    {35, "choosing Vulkan later starts one", StartsWhenVulkanIsChosen},
    {36, "frames go on while a detection hangs", FramesDoNotWait},
    {37, "the program starts without the Vulkan loader", NoLoaderAtStart},
    {38, "Windows keeps the software renderer", WindowsStaysSoftware},
    {39, "Linux never tries SDL's Vulkan renderers", LinuxNeverAsksVulkan},
    {40, "recovery uses the software renderer", RecoveryIsSoftware},
    {41, "the software surface on Wayland", SoftwareSurface},
    {42, "a renderer that cannot be created", FallsBackWhenNotCreated},
    {43, "a renderer that does not draw", FallsBackWhenNotDrawing},
    {44, "no renderer at all", NothingWorks},
    {45, "the renderer marker is used once", RendererMarker},
    {46, "settings of 0.1.0", OldConfigurations},
    {47, "missing and damaged settings", MissingOrInvalidConfiguration},
    {48, "other preferences are kept", PreferencesKept},
    {49, "PLAY with OpenGL", OpenGlStartsAtOnce},
    {50, "PLAY with Direct3D 11", Direct3dStartsAtOnce},
    {51, "PLAY with usable Vulkan", VulkanUsableStarts},
    {52, "PLAY with unusable Vulkan", VulkanUnusableRefused},
    {53, "PLAY after the driver crashed", VulkanCrashRefused},
    {54, "PLAY after the driver hung", VulkanTimeoutRefused},
    {224, "PLAY after an answer given as the time ran out", AnsweredAsTimeRanOut},
    {55, "PLAY when the check cannot run", CheckCannotRun},
    {56, "Auto with usable Vulkan", AutoUsable},
    {57, "Auto with unusable Vulkan", AutoUnusable},
    {58, "Auto after the driver crashed", AutoCrash},
    {59, "renderer changed while PLAY waits", ChangedWhileWaiting},
    {60, "the game is told to leave Vulkan alone", TheGameIsToldToSkip},
    {61, "the process answers", ChildAnswers},
    {62, "the process crashes on a bad address", ChildSegfaults},
    {63, "the process aborts", ChildAborts},
    {64, "the process exits with an error", ChildExits},
    {65, "a hung process is ended", ChildHangs},
    {66, "a cancelled process is ended", ChildCancelled},
    {67, "garbage instead of an answer", ChildSendsGarbage},
    {68, "a cut answer", ChildSendsCutAnswer},
    {69, "the answer to an earlier question", ChildSendsOldAnswer},
    {70, "an answer without end", ChildSendsTooMuch},
    {71, "no program to start", NoProgram},
    {72, "two detections at once", TwoAtOnce},
    {73, "a dropped detection ends its process", DroppedProbeEndsItsProcess},
    {74, "a killed launcher takes its detection with it", KilledLauncherTakesItsProbe},
    {75, "no handles, descriptors or processes left behind", NothingLeaks},
    {76, "a crash is remembered for one start", CrashIsRememberedOnce},
    {77, "the start after that asks again", TheStartAfterAsksAgain},
    {78, "an answer clears the marker", AnswerClearsTheMarker},
    {79, "closing during a detection clears the marker", ClosingClearsTheMarker},
    {80, "another launcher still asking", AnotherLauncherStillAsking},
    {81, "PLAY asks after a skipped detection", PlayAsksAfterSkip},
    {91, "log of an answer", LogOfAnAnswer},
    {92, "log of each device", LogOfEachDevice},
    {93, "log of a crash", LogOfACrash},
    {94, "log of timeout, cancel and no start", LogOfOtherEnds},
    {95, "nothing is logged per frame", NoLinePerFrame},
    {96, "the log passes the Bug Report's privacy filter", LogSurvivesScrubbing},
    {97, "log and answer stay small", LogStaysSmall},
    {98, "the answer's text form", AnswerRoundTrip},
    {99, "packaging refuses a program that needs Vulkan", ReleaseGuard},
    {100, "the detection and the renderer agree on each card", ProbeAgreesWithTheRenderer},
    {101, "counterproof: fatal instance creation in the detection", FatalCreateInstance},
    {102, "counterproof: Windows skipping the version check", WindowsSkippingTheCheck},
    {103, "counterproof: the loader needed to open", LoaderNeededToStart},
    {104, "counterproof: Direct3D 11 needing Vulkan", Direct3dNeedingVulkan},
    {105, "counterproof: OpenGL needing Vulkan", OpenGlNeedingVulkan},
    {106, "counterproof: the first frame waiting", FirstFrameWaiting},
    {107, "counterproof: a failed detection ending the launcher", FailureEndsTheLauncher},
    {108, "counterproof: no timeout", NoTimeout},
    {109, "counterproof: an orphaned process", OrphanedProcess},
    {110, "counterproof: a cut answer accepted", CutAnswerAccepted},
    {111, "counterproof: an earlier answer accepted", EarlierAnswerAccepted},
    {113, "counterproof: a card without the features accepted", WeakCardAccepted},
    {114, "counterproof: the chosen renderer replaced", ExplicitChoiceReplaced},
    {115, "counterproof: PLAY taken twice", PlayTwice},
    {116, "counterproof: a detection per frame", DetectionEveryFrame},
    {117, "counterproof: a failure kept for good", FailureKeptForGood},
    {118, "counterproof: no software fallback", NoSoftwareFallback},
    {119, "counterproof: closing taken for a crash", ClosingTakenForACrash},
    {120, "counterproof: recovery asking Vulkan", RecoveryAskingVulkan},
};

} // namespace

int main(int argc, char** argv) {
    mapped_at_start = VulkanMapped();
    const int probe = RunGpuProbeChild(argc, argv, [argc, argv](std::string_view token) {
        return Answer(token, argc, argv);
    });
    if (probe >= 0) {
        std::fflush(nullptr);
        std::_Exit(probe);
    }
    return RunScenarios("launcher without Vulkan", kScenarios);
}
