// The real launcher on SDL's dummy video driver for the LauncherNoVulkan tests: real window host, renderer, ImGui,
// pages and detection processes; nothing is shown on screen. Keys are SDL events, text is what ImGui drew.
#pragma once

#include "install_fixture.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <csignal>
#include <fcntl.h>
#include <link.h>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h"

#include "game_files.h"
#include "gpu_probe_process.h"
#include "instance_marker.h"
#include "launcher_run.h"
#include "settings.h"
#include "trg/launcher.h"
#include "tsr_gpu_probe.h"

namespace harness {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

inline constexpr char kLibraryVariable[] = "TSR_TEST_VULKAN_LIBRARY";
inline constexpr char kModeVariable[] = "TSR_TEST_VULKAN_MODE";

inline void SetVariable(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    if (value.empty()) {
        unsetenv(name);
    } else {
        setenv(name, value.c_str(), 1);
    }
#endif
}

inline std::string Variable(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

// The detection process of a test program: the product's, asking the library the test names. An extra "hang" argument
// stands for a detection that never answers.
inline int ProbeChild(int argc, char** argv) {
    const bool hang = argc > 4 && std::string_view(argv[4]) == "hang";
    return tsr::RunGpuProbeChild(argc, argv, [hang](std::string_view token) {
        while (hang) {
            std::this_thread::sleep_for(1s);
        }
        const std::string library = Variable(kLibraryVariable);
        return TsrGpuProbe::Format(TsrGpuProbe::ProbeSystem(library.empty() ? nullptr : library.c_str()), token);
    });
}

// Call first in main, before anything reads the environment through SDL.
inline void PrepareEnvironment(const fs::path& release_json) {
    SetVariable("SDL_VIDEO_DRIVER", "dummy");
    SetVariable("SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT", "0x0000/0x0001");
    // The updater reads this file instead of asking GitHub.
    fixture::Write(release_json, "{}");
    SetVariable("TSR_UPDATE_TEST", "1");
    SetVariable("TSR_UPDATE_TEST_RELEASE_JSON", tsr::Utf8(release_json));
}

inline bool ModuleLoaded(const char* part) {
#ifdef _WIN32
    return GetModuleHandleA(part) != nullptr;
#else
    return dl_iterate_phdr(
               [](dl_phdr_info* info, size_t, void* wanted) {
                   return std::strstr(info->dlpi_name, static_cast<const char*>(wanted)) ? 1 : 0;
               },
               const_cast<char*>(part)) != 0;
#endif
}

// Either the system's Vulkan loader or the test's stand-in for it.
inline bool VulkanLoadedHere() {
#ifdef _WIN32
    return ModuleLoaded("vulkan-1.dll") || ModuleLoaded("tsr-launcher-no-vulkan-fake-driver.dll");
#else
    return ModuleLoaded("libvulkan") || ModuleLoaded("tsr-launcher-no-vulkan-fake-driver");
#endif
}

#ifdef TSR_FAKE_VULKAN
// The made-up library behaving as `mode` says, for this process and the ones it starts.
class FakeVulkan {
public:
    explicit FakeVulkan(const char* mode, const char* library = TSR_FAKE_VULKAN)
        : library_(kLibraryVariable, std::string(library)), mode_(kModeVariable, std::string(mode)) {}

private:
    fixture::Environment library_, mode_;
};
#endif

// Standard output in a file until the end of the scope.
class Capture {
public:
    explicit Capture(fs::path file) : file_(std::move(file)) {
        std::fflush(stdout);
#ifdef _WIN32
        saved_ = _dup(1);
        const int target = _wopen(file_.wstring().c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, 0600);
        _dup2(target, 1);
        _close(target);
#else
        saved_ = dup(1);
        const int target = open(file_.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        dup2(target, 1);
        close(target);
#endif
    }
    ~Capture() { Restore(); }
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;

    std::string Finish() {
        Restore();
        return fixture::Read(file_);
    }

private:
    void Restore() {
        if (saved_ < 0) {
            return;
        }
        std::fflush(stdout);
#ifdef _WIN32
        _dup2(saved_, 1);
        _close(saved_);
#else
        dup2(saved_, 1);
        close(saved_);
#endif
        saved_ = -1;
    }

    fs::path file_;
    int saved_ = -1;
};

inline size_t Count(std::string_view text, std::string_view part) {
    size_t count = 0;
    for (size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, at + part.size())) {
        ++count;
    }
    return count;
}

// ------------------------------------------------------------ the screen ---

inline std::string screen_text; // what the last complete frame drew

inline void WatchScreen() {
    constexpr ImGuiID kOwner = 0x54535254;
    ImGuiContext& context = *ImGui::GetCurrentContext();
    for (const ImGuiContextHook& hook : context.Hooks) {
        if (hook.Owner == kOwner) {
            return;
        }
    }
    ImGuiContextHook start{};
    start.Type = ImGuiContextHookType_NewFramePost;
    start.Owner = kOwner;
    start.Callback = [](ImGuiContext*, ImGuiContextHook*) { ImGui::LogToBuffer(); };
    ImGui::AddContextHook(&context, &start);
    ImGuiContextHook end{};
    end.Type = ImGuiContextHookType_EndFramePre;
    end.Owner = kOwner;
    end.Callback = [](ImGuiContext* current, ImGuiContextHook*) {
        if (current->LogEnabled) {
            screen_text = current->LogBuffer.c_str();
            ImGui::LogFinish();
        }
    };
    ImGui::AddContextHook(&context, &end);
}

inline SDL_Window* OnlyWindow() {
    int count = 0;
    SDL_Window** windows = SDL_GetWindows(&count);
    SDL_Window* window = count == 1 ? windows[0] : nullptr;
    SDL_free(windows);
    return window;
}

inline void Press(SDL_Keycode key, SDL_Scancode scancode) {
    SDL_Event event{};
    event.key.windowID = SDL_GetWindowID(OnlyWindow());
    event.key.scancode = scancode;
    event.key.key = key;
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.down = true;
    SDL_PushEvent(&event);
    event.type = SDL_EVENT_KEY_UP;
    event.key.down = false;
    SDL_PushEvent(&event);
}

inline void Close() {
    SDL_Event event{};
    event.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&event);
}

// One shown frame of the launcher, as the script sees it.
struct Frame {
    trg::Launcher* launcher; // null in the window that only explains
    trg::SettingsStore& settings;
    int number;              // from 1
    double seconds;          // since the launcher was started

    bool Said(std::string_view part) const { return screen_text.find(part) != std::string::npos; }
    void Enter() const { Press(SDLK_RETURN, SDL_SCANCODE_RETURN); }
    void Escape() const { Press(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE); }
    void Quit() const { Close(); }
    void Page(std::string_view name) const {
        if (launcher) {
            launcher->GoToPage(launcher->FindPage(name));
        }
    }
    // Tall enough that nothing on a page is scrolled out of sight.
    void Tall() const { SDL_SetWindowSize(OnlyWindow(), 1280, 2400); }
};

using FrameScript = std::function<void(const Frame&)>;

struct Outcome {
    TsrLauncherResult result = TSR_LAUNCHER_QUIT;
    std::string log;
    int frames = 0;
    double longest_gap = 0.0; // seconds between two shown frames
    double seconds = 0.0;
    bool stuck = false;       // the script never ended the launcher
    std::string video;        // SDL's video driver

    size_t Logged(std::string_view part) const { return Count(log, part); }
    bool Before(std::string_view first, std::string_view second) const {
        const size_t a = log.find(first), b = log.find(second);
        return a != std::string::npos && b != std::string::npos && a < b;
    }
};

// One launcher's folders, settings and seams; the game check says the made-up game is installed.
class Lab {
public:
    Lab() {
        game_ = folder.path() / "game";
        image_ = folder.path() / "image";
        user_ = folder.path() / "user";
        fs::create_directories(game_);
        fs::create_directories(image_);
        fs::create_directories(user_);
        seams.check_game = [this](const tsr::GamePaths&) {
            tsr::GameCheck check;
            check.state = installed ? tsr::GameFileState::kValid : tsr::GameFileState::kMissing;
            check.build = build;
            return check;
        };
        // The product's process, counted.
        seams.spawn_probe = [this]() -> std::unique_ptr<tsr::ProbeProcess> {
            ++spawned;
            return std::make_unique<tsr::ChildProbe>();
        };
        seams.probe_timeout = 6s;
    }

    fs::path settings_file() const { return user_ / "tsr.ini"; }
    fs::path user() const { return user_; }

    void Set(const char* key, const std::string& value) {
        tsr::LauncherSettings settings(settings_file());
        settings.Set(key, value);
        settings.Save();
    }
    std::string Setting(const char* key) const { return tsr::LauncherSettings(settings_file()).Get(key); }

    // Markers of any kind left in the user folder.
    int Markers() const {
        int count = 0;
        for (const fs::directory_entry& entry : fs::directory_iterator(user_)) {
            count += entry.path().extension() == ".pending";
        }
        return count;
    }

    const tsr::GameBuild* build = &tsr::SupportedBuilds().front(); // the one said to be installed

    TsrLauncherConfig Config() {
        app0_ = tsr::Utf8(game_);
        image_text_ = tsr::Utf8(image_);
        user_text_ = tsr::Utf8(user_);
        settings_text_ = tsr::Utf8(settings_file());
        TsrLauncherConfig config{};
        config.app0 = app0_.c_str();
        config.image_dir = image_text_.c_str();
        config.user_dir = user_text_.c_str();
        config.settings_file = settings_text_.c_str();
        config.skip_once = skip_once;
        config.check_graphics = check_graphics;
        return config;
    }

    Outcome Launch(const FrameScript& script, std::chrono::seconds limit = 20s) {
        Outcome outcome;
        const auto start = std::chrono::steady_clock::now();
        auto last = start;
        screen_text.clear();
        tsr::LauncherSeams observed = seams;
        observed.frame_shown = [&](trg::Launcher* launcher, trg::SettingsStore& settings) {
            const auto now = std::chrono::steady_clock::now();
            const double seconds = std::chrono::duration<double>(now - start).count();
            if (++outcome.frames == 1) {
                outcome.video = SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "";
            } else {
                outcome.longest_gap = std::max(outcome.longest_gap, std::chrono::duration<double>(now - last).count());
            }
            last = now;
            WatchScreen();
            if (std::chrono::duration<double>(now - start) > limit) {
                outcome.stuck = true;
                Close();
                return;
            }
            script(harness::Frame{launcher, settings, outcome.frames, seconds});
        };
        const TsrLauncherConfig config = Config();
        Capture capture(folder.path() / "launcher.log");
        outcome.result = tsr::RunLauncher(config, observed);
        outcome.log = capture.Finish();
        outcome.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        return outcome;
    }

    fixture::TempFolder folder;
    tsr::LauncherSeams seams;
    bool installed = true;
    int skip_once = 0;
    TsrGraphicsCheck check_graphics = nullptr;
    std::atomic<int> spawned{0};

private:
    fs::path game_, image_, user_;
    std::string app0_, image_text_, user_text_, settings_text_;
};

// A program run to its end: the exit code, or -1 when it had to be ended.
inline int RunProgram(const std::vector<std::string>& arguments, std::chrono::seconds limit = 30s) {
#ifdef _WIN32
    std::wstring command;
    for (const std::string& argument : arguments) {
        command += L"\"" + tsr::PathFromUtf8(argument).wstring() + L"\" ";
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(tsr::PathFromUtf8(arguments.front()).c_str(), command.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
        return -1;
    }
    DWORD code = static_cast<DWORD>(-1);
    if (WaitForSingleObject(process.hProcess, static_cast<DWORD>(limit.count() * 1000)) == WAIT_OBJECT_0) {
        GetExitCodeProcess(process.hProcess, &code);
    } else {
        TerminateProcess(process.hProcess, 1);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<int>(code);
#else
    std::vector<std::string> copy = arguments;
    std::vector<char*> argv;
    for (std::string& argument : copy) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawn(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) {
        return -1;
    }
    const auto deadline = std::chrono::steady_clock::now() + limit;
    int status = 0;
    while (waitpid(pid, &status, WNOHANG) == 0) {
        if (std::chrono::steady_clock::now() >= deadline) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            return -1;
        }
        std::this_thread::sleep_for(10ms);
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

template <typename Done> bool Eventually(Done done, std::chrono::milliseconds limit = 10s) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

inline bool Running(std::uint64_t process) {
    return tsr::StateOf(tsr::IdentityOf(process)) == tsr::ProcessState::kRunning;
}

} // namespace harness
