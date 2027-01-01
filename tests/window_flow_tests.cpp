// The game's window as the port makes and drives it (gpu/shim/window.cpp) over a simulated desktop: only SDL's calls and the
// two of Windows are replaced. No window is opened and SDL's video is never started.
#include "announced.h"

#include <cmath>
#include <deque>

#include <SDL3/SDL.h>

#ifdef _WIN32
#include <windows.h>
static HWND FakeForegroundWindow();
static BOOL FakeIsIconic(HWND window);
#define GetForegroundWindow FakeForegroundWindow
#define IsIconic FakeIsIconic
#endif
#include "../gpu/shim/window.cpp"
#ifdef _WIN32
#undef GetForegroundWindow
#undef IsIconic
#endif

#include "game_process.h"
#include "tsr_launcher.h"
#include "tsr_window_loop.h"

using namespace fixture;

namespace {

constexpr int kFrameTop = 31, kFrameSide = 8, kFrameBottom = 8; // at 100%

struct Monitor {
    SDL_DisplayID id;
    const char* name;
    SDL_Rect bounds, usable;
    float scale = 1.0f, refresh = 60.0f;
};
bool Same(const SDL_Rect& a, const SDL_Rect& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }
std::string Text(const SDL_Rect& rect) {
    return std::to_string(rect.w) + "x" + std::to_string(rect.h) + " at " + std::to_string(rect.x) + "," + std::to_string(rect.y);
}

// The desktop as SDL shows it: one window, which goes back to its place when it stops being full screen.
struct Desktop {
    std::vector<Monitor> monitors;
    bool open = false, shown = false, minimized = false, focused = false, borderless = false, may_come = true;
    SDL_Rect place{}, windowed{};
    std::string title;
    std::deque<SDL_Event> events;
    std::map<std::string, Sint64> numbers;
    std::map<std::string, bool> flags;
    int raised = 0, restored = 0, destroyed = 0, titles = 0, text_input = 0;
    bool cursor = true, full_screen_refused = false, init_fails = false, create_fails = false;
    SDL_DisplayMode mode{};

    const Monitor& MonitorOf(const SDL_Rect& rect) const {
        const int x = rect.x + rect.w / 2, y = rect.y + rect.h / 2;
        for (const Monitor& monitor : monitors) {
            if (x >= monitor.bounds.x && y >= monitor.bounds.y && x < monitor.bounds.x + monitor.bounds.w && y < monitor.bounds.y + monitor.bounds.h) return monitor;
        }
        return monitors.front();
    }
    void Send(Uint32 type) {
        SDL_Event event{};
        event.type = type;
        events.push_back(event);
    }
    void Key(SDL_Scancode key, bool repeat = false, bool down = true) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.scancode = key;
        event.key.repeat = repeat;
        events.push_back(event);
    }
    void Move(const SDL_Rect& to) {
        const bool resized = to.w != place.w || to.h != place.h;
        place = to;
        if (resized) Send(SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED);
    }
    // As a monitor that is switched off: what was on it goes to the first one.
    void Disconnect(SDL_DisplayID id) {
        const bool here = MonitorOf(place).id == id;
        std::erase_if(monitors, [&](const Monitor& monitor) { return monitor.id == id; });
        if (!here) return;
        const Monitor& first = monitors.front();
        windowed.x = first.usable.x + kFrameSide;
        windowed.y = first.usable.y + kFrameTop;
        Move(borderless ? first.bounds : SDL_Rect{windowed.x, windowed.y, place.w, place.h});
    }
};
Desktop desktop;
SDL_Window* const kWindow = reinterpret_cast<SDL_Window*>(uintptr_t(0x5000));
void* const kNative = reinterpret_cast<void*>(uintptr_t(0x6000));
constexpr SDL_PropertiesID kCreation = 1, kWindowProperties = 2;

struct Overlay {
    u64 frames = 0;
    bool captures = false, takes_events = false;
    float scale = 0;
} overlay;

#ifdef _WIN32
constexpr const char* kDriver = "windows";
#else
constexpr const char* kDriver = "x11";
#endif

} // namespace

#ifdef _WIN32
static HWND FakeForegroundWindow() { return desktop.focused && !desktop.minimized ? HWND(kNative) : HWND(uintptr_t(0x7000)); }
static BOOL FakeIsIconic(HWND) { return desktop.minimized; }
#endif

// ------------------------------------------------------------------------------ SDL, as far as the window uses it ---

extern "C" {
bool SDLCALL SDL_InitSubSystem(SDL_InitFlags) { return !desktop.init_fails; }
const char* SDLCALL SDL_GetError(void) { return "simulated"; }
const char* SDLCALL SDL_GetHint(const char*) { return "1"; }
bool SDLCALL SDL_SetHint(const char*, const char*) { return true; }
void SDLCALL SDL_free(void* memory) { std::free(memory); }

SDL_DisplayID* SDLCALL SDL_GetDisplays(int* count) {
    auto* const ids = static_cast<SDL_DisplayID*>(std::calloc(desktop.monitors.size() + 1, sizeof(SDL_DisplayID)));
    for (size_t i = 0; i < desktop.monitors.size(); ++i) ids[i] = desktop.monitors[i].id;
    *count = int(desktop.monitors.size());
    return ids;
}
SDL_DisplayID SDLCALL SDL_GetPrimaryDisplay(void) { return desktop.monitors.empty() ? 0 : desktop.monitors.front().id; }
static const Monitor* MonitorNamed(SDL_DisplayID id) {
    const auto found = std::ranges::find(desktop.monitors, id, &Monitor::id);
    return found == desktop.monitors.end() ? nullptr : &*found;
}
const char* SDLCALL SDL_GetDisplayName(SDL_DisplayID id) { return MonitorNamed(id) ? MonitorNamed(id)->name : nullptr; }
bool SDLCALL SDL_GetDisplayBounds(SDL_DisplayID id, SDL_Rect* rect) { return MonitorNamed(id) && (*rect = MonitorNamed(id)->bounds, true); }
bool SDLCALL SDL_GetDisplayUsableBounds(SDL_DisplayID id, SDL_Rect* rect) { return MonitorNamed(id) && (*rect = MonitorNamed(id)->usable, true); }
float SDLCALL SDL_GetDisplayContentScale(SDL_DisplayID id) { return MonitorNamed(id) ? MonitorNamed(id)->scale : 0; }
SDL_DisplayID SDLCALL SDL_GetDisplayForWindow(SDL_Window*) { return desktop.monitors.empty() ? 0 : desktop.MonitorOf(desktop.place).id; }
const SDL_DisplayMode* SDLCALL SDL_GetCurrentDisplayMode(SDL_DisplayID id) {
    if (!MonitorNamed(id)) return nullptr;
    desktop.mode.refresh_rate = MonitorNamed(id)->refresh;
    return &desktop.mode;
}

SDL_PropertiesID SDLCALL SDL_CreateProperties(void) {
    desktop.numbers.clear();
    desktop.flags.clear();
    return kCreation;
}
void SDLCALL SDL_DestroyProperties(SDL_PropertiesID) {}
bool SDLCALL SDL_SetStringProperty(SDL_PropertiesID, const char*, const char* value) { desktop.title = value; return true; }
bool SDLCALL SDL_SetNumberProperty(SDL_PropertiesID, const char* name, Sint64 value) { desktop.numbers[name] = value; return true; }
bool SDLCALL SDL_SetBooleanProperty(SDL_PropertiesID, const char* name, bool value) { desktop.flags[name] = value; return true; }
SDL_PropertiesID SDLCALL SDL_GetWindowProperties(SDL_Window*) { return kWindowProperties; }
void* SDLCALL SDL_GetPointerProperty(SDL_PropertiesID, const char*, void*) { return kNative; }
Sint64 SDLCALL SDL_GetNumberProperty(SDL_PropertiesID, const char*, Sint64) { return 0x6000; }
bool SDLCALL SDL_GL_SetAttribute(SDL_GLAttr, int) { return true; }

SDL_Window* SDLCALL SDL_CreateWindowWithProperties(SDL_PropertiesID) {
    if (desktop.create_fails) return nullptr;
    desktop.open = true;
    desktop.shown = !desktop.flags[SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN];
    const auto width = int(desktop.numbers[SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER]), height = int(desktop.numbers[SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER]);
    const Monitor* const wanted = MonitorNamed(SDL_DisplayID(desktop.numbers[SDL_PROP_WINDOW_CREATE_X_NUMBER] & 0xffff));
    const Monitor& monitor = wanted ? *wanted : desktop.monitors.front();
    desktop.place = desktop.windowed = {monitor.bounds.x + (monitor.bounds.w - width) / 2, monitor.bounds.y + (monitor.bounds.h - height) / 2, width, height};
    return kWindow;
}
void SDLCALL SDL_DestroyWindow(SDL_Window*) { ++desktop.destroyed; }
const char* SDLCALL SDL_GetCurrentVideoDriver(void) { return kDriver; }
bool SDLCALL SDL_GetWindowBordersSize(SDL_Window*, int* top, int* left, int* bottom, int* right) {
    const float scale = desktop.MonitorOf(desktop.place).scale;
    *top = int(kFrameTop * scale), *left = *right = int(kFrameSide * scale), *bottom = int(kFrameBottom * scale);
    return true;
}
bool SDLCALL SDL_SetWindowSize(SDL_Window*, int width, int height) {
    desktop.windowed.w = width, desktop.windowed.h = height;
    if (!desktop.borderless) desktop.Move(desktop.windowed);
    return true;
}
bool SDLCALL SDL_SetWindowPosition(SDL_Window*, int x, int y) {
    desktop.windowed.x = x, desktop.windowed.y = y;
    if (!desktop.borderless) desktop.Move(desktop.windowed);
    return true;
}
bool SDLCALL SDL_ShowWindow(SDL_Window*) {
    desktop.shown = true;
    if (desktop.may_come && !desktop.minimized) desktop.focused = true;
    return true;
}
bool SDLCALL SDL_RaiseWindow(SDL_Window*) {
    ++desktop.raised;
    if (desktop.may_come) {
        desktop.focused = true;
        desktop.Send(SDL_EVENT_WINDOW_FOCUS_GAINED);
    }
    return true;
}
bool SDLCALL SDL_RestoreWindow(SDL_Window*) {
    ++desktop.restored;
    desktop.minimized = false;
    return true;
}
bool SDLCALL SDL_SyncWindow(SDL_Window*) { return true; }
bool SDLCALL SDL_SetWindowFullscreenMode(SDL_Window*, const SDL_DisplayMode* mode) { return mode == nullptr; }
bool SDLCALL SDL_SetWindowFullscreen(SDL_Window*, bool full) {
    if (desktop.full_screen_refused) return false;
    if (full == desktop.borderless) return true;
    if (full) desktop.windowed = desktop.place;
    desktop.borderless = full;
    desktop.Move(full ? desktop.MonitorOf(desktop.place).bounds : desktop.windowed);
    return true;
}
SDL_WindowFlags SDLCALL SDL_GetWindowFlags(SDL_Window*) {
    return (desktop.minimized ? SDL_WINDOW_MINIMIZED : 0) | (desktop.focused && !desktop.minimized ? SDL_WINDOW_INPUT_FOCUS : 0) |
           (desktop.borderless ? SDL_WINDOW_FULLSCREEN : 0) | (desktop.shown ? 0 : SDL_WINDOW_HIDDEN);
}
bool SDLCALL SDL_GetWindowPosition(SDL_Window*, int* x, int* y) { *x = desktop.place.x, *y = desktop.place.y; return true; }
bool SDLCALL SDL_GetWindowSizeInPixels(SDL_Window*, int* w, int* h) {
    const bool gone = desktop.minimized && std::string_view(kDriver) == "windows";
    *w = gone ? 0 : desktop.place.w, *h = gone ? 0 : desktop.place.h;
    return true;
}
float SDLCALL SDL_GetWindowDisplayScale(SDL_Window*) { return desktop.MonitorOf(desktop.place).scale; }
bool SDLCALL SDL_SetWindowTitle(SDL_Window*, const char* title) { desktop.title = title; ++desktop.titles; return true; }
bool SDLCALL SDL_ShowCursor(void) { desktop.cursor = true; return true; }
bool SDLCALL SDL_HideCursor(void) { desktop.cursor = false; return true; }
bool SDLCALL SDL_StartTextInput(SDL_Window*) { ++desktop.text_input; return true; }
bool SDLCALL SDL_StopTextInput(SDL_Window*) { --desktop.text_input; return true; }
bool SDLCALL SDL_PollEvent(SDL_Event* event) {
    if (desktop.events.empty()) return false;
    *event = desktop.events.front();
    desktop.events.pop_front();
    return true;
}
void runtime_log_flush(void) {}
}

namespace TsrOverlay {
bool HandleEvent(const SDL_Event&) { return overlay.takes_events; }
u64 PresentedFrames() { return overlay.frames; }
bool CapturesInput() { return overlay.captures; }
void SetDisplayScale(float scale) { overlay.scale = scale; }
void SetTextEntry(bool, const std::string&, const std::string&) {}
u32 PadBits(int) { return 0; }
} // namespace TsrOverlay
namespace Common::Log {
bool ShouldLog(Level) { return false; }
void Write(std::string_view, Level, const char*, int, const char*, std::string&&) {}
} // namespace Common::Log
#ifdef _WIN32
namespace OpenGL {
void RequestAngleDirect3D11() {}
[[noreturn]] void ExitAngleUnavailable(const char*) { std::_Exit(1); }
} // namespace OpenGL
#endif

namespace {

using Frontend::GraphicsApi;
using Frontend::WindowSDL;

const Monitor kWide{1, "Wide", {0, 0, 3440, 1440}, {0, 0, 3440, 1392}};
const Monitor kFlat{2, "Flat", {3440, 0, 1920, 1080}, {3440, 0, 1920, 1040}};
const Monitor kSharp{3, "Sharp", {-3840, 0, 3840, 2160}, {-3840, 0, 3840, 2088}, 1.5f, 144.0f};

struct Settings {
    int width = 0, height = 0, monitor = 1;
    int mode = TsrGraphics::Windowed;
};
// A run of the window from its creation, with a settings file of its own.
class Run {
public:
    Run(std::vector<Monitor> monitors, const Settings& wanted, GraphicsApi api = GraphicsApi::Vulkan) : file_(folder_.path() / "tsr.ini") {
        desktop = {};
        overlay = {};
        desktop.monitors = std::move(monitors);
        Write(file_, "# mine\nmonitor = " + std::to_string(wanted.monitor) + "\nwindow_width = " + std::to_string(wanted.width) + "\nwindow_height = " +
                         std::to_string(wanted.height) + "\ndisplay_mode = " + std::string(TsrGraphics::DisplayModeKeys[size_t(wanted.mode)]) + "\ntrue_ultrawide = 1\n");
        TsrSettings::Load(tsr::Utf8(file_));
        window = std::make_unique<WindowSDL>(1920, 1080, "13 Sentinels", api);
    }
    bool Poll() { return window->PollEvents(); }
    void Press(SDL_Scancode key) {
        desktop.Key(key);
        Poll();
        Poll(); // the mode is put to use with the next turn
        Poll();
    }
    std::string SavedMode() const {
        TsrSettings::Values values;
        CHECK(TsrSettings::Read(tsr::Utf8(file_), values));
        return std::string(TsrGraphics::DisplayModeKeys[size_t(values.display_mode.load())]);
    }
    std::string File() const { return Read(file_); }
    std::unique_ptr<WindowSDL> window;

private:
    TempFolder folder_;
    fs::path file_;
};

bool OnMonitor(const Monitor& monitor) {
    const float scale = monitor.scale;
    const int top = int(kFrameTop * scale), bottom = int(kFrameBottom * scale);
    const SDL_Rect& area = monitor.usable;
    return desktop.place.x >= area.x && desktop.place.x + desktop.place.w <= area.x + area.w && desktop.place.y - top >= area.y &&
           desktop.place.y + desktop.place.h + bottom <= area.y + area.h;
}

void OpensWindowed() {
    for (const Monitor& monitor : {kWide, kFlat, kSharp}) {
        for (const float scale : {1.0f, 1.5f, 2.25f}) {
            Monitor scaled = monitor;
            scaled.scale = scale;
            for (const auto& [width, height] : {std::pair{1280, 720}, {1920, 1080}, {3440, 1440}, {5120, 1440}, {3840, 2160}, {1024, 768}}) {
                const About about(std::string(monitor.name) + ", " + std::to_string(int(scale * 100)) + "%, " + std::to_string(width) + "x" + std::to_string(height));
                Run run({scaled}, {width, height});
                CHECK(OnMonitor(scaled) && desktop.shown && !desktop.borderless);
                CHECK(std::abs(double(desktop.place.w) / desktop.place.h / (double(width) / height) - 1) < 0.01); // never stretched to fit
                CHECK(run.window->GetWidth() == desktop.place.w && run.window->GetHeight() == desktop.place.h);
                CHECK(TsrSettings::Get().opened_width == desktop.place.w && TsrSettings::Get().display_width == scaled.bounds.w);
                run.Poll();
                CHECK(overlay.scale == scale);
            }
        }
    }
}
void ChoosesTheMonitor() {
    for (const auto& [setting, monitor] : {std::pair{1, kWide}, {2, kFlat}, {3, kSharp}, {9, kWide}, {0, kWide}}) {
        for (const int mode : {int(TsrGraphics::Windowed), int(TsrGraphics::Borderless)}) {
            const About about("monitor " + std::to_string(setting) + (mode == TsrGraphics::Windowed ? ", windowed" : ", borderless"));
            Run run({kWide, kFlat, kSharp}, {1600, 900, setting, mode});
            CHECK(desktop.MonitorOf(desktop.place).id == monitor.id);
            CHECK(mode == TsrGraphics::Windowed ? OnMonitor(monitor) : Same(desktop.place, monitor.bounds)); // all of it, the task bar's part too
            CHECK(TsrSettings::Get().display_refresh_hz == double(monitor.refresh));
            CHECK((TsrSettings::Get().opened_width > 0) == (mode == TsrGraphics::Windowed) || mode == TsrGraphics::Borderless);
        }
    }
}
void F11() {
    for (const Monitor& monitor : {kWide, kFlat, kSharp}) {
        const About about(monitor.name);
        Run run({monitor}, {1600, 900});
        const SDL_Rect before = desktop.place;
        CHECK(run.SavedMode() == "windowed");
        run.Press(SDL_SCANCODE_F11);
        CHECK(desktop.borderless && Same(desktop.place, monitor.bounds) && run.SavedMode() == "borderless");
        CHECK(run.window->GetWidth() == monitor.bounds.w && run.window->GetHeight() == monitor.bounds.h);
        for (int i = 0; i < 20; ++i) desktop.Key(SDL_SCANCODE_F11, true); // held down
        run.Poll(), run.Poll();
        CHECK(desktop.borderless);
        run.Press(SDL_SCANCODE_F11);
        const About back(Text(desktop.place) + " after " + Text(before));
        CHECK(!desktop.borderless && Same(desktop.place, before) && run.SavedMode() == "windowed");
        CHECK(run.window->GetWidth() == before.w && run.window->GetHeight() == before.h);
        CHECK(run.File().starts_with("# mine\n") && run.File().find("true_ultrawide = 1") != std::string::npos && run.File().find("window_width = 1600") != std::string::npos);
        overlay.captures = true; // a page that leaves the key to the window
        run.Press(SDL_SCANCODE_F11);
        CHECK(desktop.borderless);
    }
    // Begun borderless: the first windowed size is the one asked for, inside the monitor.
    Run run({kFlat}, {3440, 1440, 1, TsrGraphics::Borderless});
    CHECK(Same(desktop.place, kFlat.bounds));
    run.Press(SDL_SCANCODE_F11);
    const About about(Text(desktop.place));
    CHECK(!desktop.borderless && OnMonitor(kFlat) && std::abs(double(desktop.place.w) / desktop.place.h - 3440.0 / 1440) < 0.02);
}
// The system may refuse: the window goes on as it is, the menus tell what it is, and F11 tries again.
void FullScreenRefused() {
    for (const int mode : {int(TsrGraphics::Windowed), int(TsrGraphics::Borderless)}) {
        const About about(mode == TsrGraphics::Windowed ? "windowed" : "borderless");
        Run run({kWide}, {1600, 900, 1, mode});
        const SDL_Rect before = desktop.place;
        desktop.full_screen_refused = true;
        run.Press(SDL_SCANCODE_F11);
        CHECK(desktop.borderless == (mode == TsrGraphics::Borderless) && Same(desktop.place, before) && TsrSettings::Get().display_mode == mode);
        for (int i = 0; i < 20; ++i) CHECK(run.Poll());
        desktop.full_screen_refused = false;
        run.Press(SDL_SCANCODE_F11);
        CHECK(desktop.borderless != (mode == TsrGraphics::Borderless) && TsrSettings::Get().display_mode != mode);
        CHECK(run.SavedMode() == (mode == TsrGraphics::Windowed ? "borderless" : "windowed"));
    }
}
// Focus and the player's own minimizing change nothing about the window, and nothing brings it back.
void FocusAndMinimize() {
    for (const int mode : {int(TsrGraphics::Windowed), int(TsrGraphics::Borderless)}) {
        const About about(mode == TsrGraphics::Windowed ? "windowed" : "borderless");
        Run run({kWide}, {1600, 900, 1, mode});
        overlay.frames = 1;
        run.Poll();
        const SDL_Rect before = desktop.place;
        const int raised = desktop.raised;
        desktop.focused = false;
        desktop.Send(SDL_EVENT_WINDOW_FOCUS_LOST);
        for (int i = 0; i < 50; ++i) CHECK(run.Poll());
        CHECK(!desktop.focused && desktop.cursor && desktop.raised == raised && Same(desktop.place, before));
        desktop.minimized = true;
        desktop.Send(SDL_EVENT_WINDOW_MINIMIZED);
        desktop.Send(SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED);
        for (int i = 0; i < 50; ++i) CHECK(run.Poll());
        CHECK(desktop.minimized && desktop.restored == 0 && desktop.raised == raised);
        desktop.minimized = false;
        desktop.focused = true;
        desktop.Send(SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED);
        desktop.Send(SDL_EVENT_WINDOW_FOCUS_GAINED);
        CHECK(run.Poll());
        CHECK(run.window->GetWidth() == before.w && run.window->GetHeight() == before.h && desktop.borderless == (mode == TsrGraphics::Borderless));
    }
}
void ComesToTheFrontOnce() {
    desktop = {};
    Run run({kWide}, {1600, 900});
    CHECK(desktop.focused && desktop.raised == 0); // the system had put it there
    overlay.frames = 5;
    for (int i = 0; i < 20; ++i) run.Poll();
    CHECK(desktop.raised == 0);
}
void MonitorGone() {
    for (const int mode : {int(TsrGraphics::Windowed), int(TsrGraphics::Borderless)}) {
        const About about(mode == TsrGraphics::Windowed ? "windowed" : "borderless");
        Run run({kWide, kFlat}, {1600, 900, 2, mode});
        CHECK(desktop.MonitorOf(desktop.place).id == kFlat.id);
        desktop.Disconnect(kFlat.id);
        CHECK(run.Poll());
        CHECK(desktop.MonitorOf(desktop.place).id == kWide.id && run.window->GetWidth() == desktop.place.w && run.window->GetHeight() == desktop.place.h);
        CHECK(mode == TsrGraphics::Windowed || Same(desktop.place, kWide.bounds));
        run.Press(SDL_SCANCODE_F11);
        run.Press(SDL_SCANCODE_F11);
        CHECK(desktop.MonitorOf(desktop.place).id == kWide.id && desktop.borderless == (mode == TsrGraphics::Borderless));
        CHECK(run.File().find("monitor = 2") != std::string::npos); // the choice stays for when it is back
    }
    Run run({kWide}, {1600, 900, 2}); // started without it
    CHECK(OnMonitor(kWide));
}
void EveryRenderer() {
    for (const auto& [api, property] : {std::pair{GraphicsApi::Vulkan, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN}, {GraphicsApi::OpenGL, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN},
                                        {GraphicsApi::Angle, SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN}}) {
        const About about(property);
        Run run({kWide}, {1600, 900}, api);
        CHECK(desktop.flags[property] && desktop.flags[SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN] && desktop.flags[SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN]);
        CHECK(run.window->GetWindowInfo().render_surface == kNative);
    }
}

// ------------------------------------------------------------------------------ the end ---

struct Ended {
    std::vector<std::string> steps;
    int code = -1, turns = 0;
} ended;
constexpr int kMostTurns = 1000;
void (*each_turn)() = nullptr;
// The window's thread as tsrgpu.cpp starts it, up to the end of the process, which is only noted here.
void RunToTheEnd(WindowSDL& window, void (*turn)() = nullptr) {
    ended = {};
    each_turn = turn;
    TsrWindowLoop::Run(window, {
        .wait = [] {
            if (++ended.turns == kMostTurns) throw Unprepared("the window's thread ends");
            if (each_turn) each_turn();
        },
        .closed = [] { ended.steps.push_back("closed"); },
        .finish_log = [] { ended.steps.push_back("log"); },
        .exit = [](int code) { ended.steps.push_back("exit"), ended.code = code; },
    });
}
bool EndedOnce() { return ended.steps == std::vector<std::string>{"closed", "log", "exit"} && ended.code == 0; }

WindowSDL* closing = nullptr;
int CloseFromTheGame() { return closing->RequestClose(); }

void ExitFromTheTitle() {
    for (const bool loading : {false, true}) { // before the first frame as well
        const About about(loading ? "while it loads" : "from the title");
        Run run({kWide}, {1600, 900});
        overlay.frames = loading ? 0 : 100;
        CHECK(run.Poll());
        closing = run.window.get();
        CHECK(CloseFromTheGame() == 1);
        for (int i = 0; i < 10; ++i) CHECK(CloseFromTheGame() == 0); // the button held, or pressed again
        const std::string before = run.File();
        RunToTheEnd(*run.window);
        CHECK(EndedOnce() && ended.turns == 0);
        CHECK(run.File() == before); // the settings are as they were
        CHECK(!run.Poll() && !run.window->IsOpen()); // it stays closed
    }
}
void CancelledExit() {
    Run run({kWide}, {1600, 900});
    // Cancel on the title sends no request: the window goes on.
    for (int i = 0; i < 200; ++i) CHECK(run.Poll());
    for (const SDL_Scancode key : {SDL_SCANCODE_ESCAPE, SDL_SCANCODE_RETURN, SDL_SCANCODE_F1, SDL_SCANCODE_F2, SDL_SCANCODE_F10}) {
        desktop.Key(key);
        CHECK(run.Poll());
    }
    CHECK(run.window->IsOpen());
}
void ClosedByTheWindow() {
    for (const Uint32 event : {Uint32(SDL_EVENT_WINDOW_CLOSE_REQUESTED), Uint32(SDL_EVENT_QUIT)}) {
        for (const bool page : {false, true}) {
            Run run({kWide}, {1600, 900, 1, page ? TsrGraphics::Borderless : TsrGraphics::Windowed});
            overlay.captures = page;
            for (int i = 0; i < 3; ++i) desktop.Send(event);
            RunToTheEnd(*run.window);
            CHECK(EndedOnce() && run.window->RequestClose() && !run.Poll());
        }
    }
}
// Many threads ask at once, as the game's and the window's do: one request is taken and there is one end.
void ManyRequests() {
    Run run({kWide}, {1600, 900});
    closing = run.window.get();
    std::atomic<int> taken{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) threads.emplace_back([&] { taken += CloseFromTheGame(); });
    for (std::thread& thread : threads) thread.join();
    desktop.Send(SDL_EVENT_QUIT);
    RunToTheEnd(*run.window);
    CHECK(taken == 1 && EndedOnce());
}
void WhileItRuns() {
    Run run({kWide}, {1600, 900});
    closing = run.window.get();
    RunToTheEnd(*run.window, [] {
        overlay.frames = u64(ended.turns);
        if (ended.turns == 50) CHECK(CloseFromTheGame() == 1);
    });
    CHECK(EndedOnce() && ended.turns == 50);
    run.window.reset();
    CHECK(desktop.destroyed == 1 && desktop.cursor); // released, with the cursor back
}
// The port ends with the game: nothing in it starts the launcher or the game again.
void NoWayBack() {
    using tsr::GameProcessArguments;
    CHECK(!tsr::SeparateGameProcessWanted(false, true) && !tsr::SeparateGameProcessWanted(true, false) && tsr::SeparateGameProcessWanted(true, true));
    const std::vector<std::string> arguments = GameProcessArguments({"--launcher", "--log", "old.log", "--fullscreen", "--tsr-game"}, "run.log");
    CHECK((arguments == std::vector<std::string>{"--fullscreen", "--tsr-game", "--log", "run.log"})); // the game process never opens the launcher
    CHECK(GameProcessArguments(arguments, "run.log") == arguments); // and would not even through a second hand-over
    std::string error;
    if (!tsr::kSeparateGameProcessAvailable) CHECK(!tsr::CreateGameProcess("nothing", {}, error) && !error.empty());
    else CHECK(!tsr::CreateGameProcess(tsr::PathFromUtf8("Z:\\not\\here\\nothing.exe"), {}, error) && !error.empty());
    CHECK(!tsr_resume_game_process()); // nothing was created, so nothing is started
}

// ------------------------------------------------------------------------------ counterproofs ---

struct StaysOpen {
    WindowSDL& window;
    bool PollEvents() {
        window.PollEvents();
        return true;
    }
};
void Defects() {
    Run run({kWide}, {1600, 900});
    CHECK(run.window->RequestClose());
    StaysOpen deaf{*run.window}; // a loop that does not listen to the window never ends
    bool endless = false;
    ended = {};
    try {
        TsrWindowLoop::Run(deaf, {.wait = [] { if (++ended.turns == kMostTurns) throw Unprepared("endless"); }, .closed = [] {}, .finish_log = [] {}, .exit = [](int) {}});
    } catch (const Unprepared&) {
        endless = true;
    }
    CHECK(endless);
    ended = {};
    ended.steps = {"closed", "log", "exit", "exit"};
    ended.code = 0;
    CHECK(!EndedOnce());
    ended.steps = {"closed", "exit"}; // the log is not finished
    CHECK(!EndedOnce());

    Run other({kFlat}, {3440, 1440});
    desktop.place = {kFlat.bounds.x, kFlat.bounds.y, 3440, 1440}; // not fitted to a 16:9 monitor
    CHECK(!OnMonitor(kFlat));
    desktop.place = kFlat.bounds; // as large as the monitor: the title bar is above it
    CHECK(!OnMonitor(kFlat));
}

constexpr Scenario kScenarios[] = {
    {950, "windowed on every monitor at 100, 150 and 225%: its size, its shape, all of it in sight", OpensWindowed},
    {951, "the chosen monitor, windowed and borderless over all of it", ChoosesTheMonitor},
    {952, "F11: borderless, back to the size and place before, saved, held down", F11},
    {953, "focus lost, minimized by the player, restored", FocusAndMinimize},
    {954, "in front once", ComesToTheFrontOnce},
    {955, "the monitor is switched off", MonitorGone},
    {956, "the window of Vulkan, OpenGL and Direct3D 11", EveryRenderer},
    {957, "Exit Game: taken once, on the title and while it loads, one whole end, the settings untouched", ExitFromTheTitle},
    {958, "no request, no end: cancel and other keys", CancelledExit},
    {959, "the window's own close button, also with a page open", ClosedByTheWindow},
    {960, "requests from many threads at once", ManyRequests},
    {961, "closed in the middle of a run, the window released", WhileItRuns},
    {962, "no way back to the launcher and no second process", NoWayBack},
    {1104, "full screen refused by the system", FullScreenRefused},
    {963, "counterproofs: a loop that never ends, two ends, a log left open, a window larger than the monitor", Defects},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("window flow", argc, argv);
}
