// How the game's window comes up: its size and place on the monitor, and when it is brought to the front. The rules are the
// port's own; the desktop around them is a simulation, so what a real system answers is not shown here.
#include "install_fixture.h"

#include <cmath>
#include <set>

#include "announced.h"
#include "tsr_displays.h"
#include "tsr_startup_window.h"
#include "tsr_window_fit.h"

using namespace fixture;
using namespace tsr;

namespace {

using Problems = std::set<std::string>;
std::string Shown(const Problems& problems) {
    std::string text;
    for (const std::string& problem : problems) {
        text += (text.empty() ? "" : ", ") + problem;
    }
    return text.empty() ? "nothing" : text;
}
void Expect(const Problems& problems) {
    const About about("wrong: " + Shown(problems));
    CHECK(problems.empty());
}

// ------------------------------------------------------------------- the desktop ---

enum Window : std::uintptr_t { kNone, kLauncher, kGame, kBrowser };
enum class Event { kFrame, kBrowserInFront, kGameClicked, kMinimizedByPlayer, kLauncherCloses, kSystemMinimizes };

// A system that lets a program come to the front only when it may.
template <typename Policy> class Desktop {
public:
    struct Options {
        Window front = kLauncher;
        bool may_come = true;     // the program in front allowed it, or the player started it
        bool minimized = false;   // as the program that starts the port asked for
        bool tells_front = true;  // Wayland does not say whose window is in front
    };
    explicit Desktop(Options options) : options_(options), front_(options.front), minimized_(options.minimized) {
        if (!minimized_ && options_.may_come) {
            Focus();
        }
        Apply(policy_.Shown(Sight()));
    }
    void Run(const std::vector<Event>& events) {
        for (const Event event : events) {
            switch (event) {
            case Event::kFrame:
                if (policy_.waiting()) {
                    Apply(policy_.FirstFrame(Sight()));
                }
                break;
            case Event::kBrowserInFront: front_ = kBrowser; options_.may_come = false; break;
            case Event::kGameClicked: minimized_ = false; Focus(); break;
            case Event::kMinimizedByPlayer: minimized_ = true; front_ = kBrowser; break;
            case Event::kLauncherCloses: front_ = front_ == kLauncher ? kNone : front_; options_.may_come = true; break;
            case Event::kSystemMinimizes: minimized_ = true; break;
            }
        }
    }
    bool InFront() const { return front_ == kGame && !minimized_; }
    bool minimized() const { return minimized_; }
    Window front() const { return front_; }
    int asked = 0; // for the front, or to be restored

private:
    WindowSight Sight() const { return {minimized_, front_ == kGame && !minimized_, options_.tells_front ? front_ : kNone}; }
    void Focus() {
        front_ = kGame;
        policy_.FocusGained();
    }
    void Apply(WindowStep step) {
        asked += step != WindowStep::None;
        if (step == WindowStep::Restore) {
            minimized_ = false;
        }
        if (step != WindowStep::None && options_.may_come) {
            Focus();
        }
    }

    Options options_;
    Window front_;
    bool minimized_;
    Policy policy_;
};

constexpr Event kLoading = Event::kFrame;

template <typename Policy> Problems ComesUp() {
    Problems problems;
    const auto up = [&](const char* how, typename Desktop<Policy>::Options options, const std::vector<Event>& events) {
        Desktop<Policy> desktop(options);
        desktop.Run(events);
        if (desktop.minimized()) problems.insert(std::string(how) + ": minimized");
        if (!desktop.InFront()) problems.insert(std::string(how) + ": behind");
        if (desktop.asked > 2) problems.insert(std::string(how) + ": asks again and again");
    };
    up("the launcher closed", {.front = kNone}, {kLoading});
    up("allowed by the launcher", {}, {kLoading});
    up("the launcher closes while the game loads", {.may_come = false}, {Event::kLauncherCloses, kLoading});
    up("started minimized", {.minimized = true}, {kLoading});
    up("minimized by the system before the first frame", {.may_come = false}, {Event::kSystemMinimizes, Event::kLauncherCloses, kLoading});
    up("from a shortcut", {.front = kNone, .tells_front = false}, {kLoading, kLoading, kLoading});
    return problems;
}
template <typename Policy> Problems LeavesThePlayerAlone() {
    Problems problems;
    {
        Desktop<Policy> desktop({});
        desktop.Run({Event::kBrowserInFront, kLoading, kLoading});
        if (desktop.front() != kBrowser || desktop.asked) problems.insert("Alt+Tab while it loads is undone");
    }
    {
        Desktop<Policy> desktop({.may_come = false}); // it never came to the front, and the player went elsewhere
        desktop.Run({Event::kBrowserInFront, kLoading});
        if (desktop.asked > 1) problems.insert("takes the focus from another program");
    }
    {
        Desktop<Policy> desktop({});
        desktop.Run({Event::kMinimizedByPlayer, kLoading, kLoading});
        if (!desktop.minimized()) problems.insert("minimizing while it loads is undone");
    }
    {
        Desktop<Policy> desktop({});
        desktop.Run({kLoading, Event::kMinimizedByPlayer, kLoading, kLoading});
        if (!desktop.minimized()) problems.insert("minimizing is undone");
        desktop.Run({Event::kGameClicked, Event::kBrowserInFront, kLoading, kLoading});
        if (desktop.front() != kBrowser) problems.insert("Alt+Tab is undone");
    }
    return problems;
}

struct NeverRestores : StartupWindow {
    WindowStep Shown(const WindowSight& sight) { return Without(StartupWindow::Shown(sight)); }
    WindowStep FirstFrame(const WindowSight& sight) { return Without(StartupWindow::FirstFrame(sight)); }
    static WindowStep Without(WindowStep step) { return step == WindowStep::Restore ? WindowStep::Raise : step; }
};
struct AsksOnce : StartupWindow {
    WindowStep FirstFrame(const WindowSight&) { return WindowStep::None; }
};
struct ForgetsThePlayer : StartupWindow {
    void FocusGained() {}
    WindowStep FirstFrame(const WindowSight& sight) {
        const WindowStep step = StartupWindow::FirstFrame(sight);
        return step != WindowStep::None ? step : sight.minimized ? WindowStep::Restore : sight.focused ? WindowStep::None : WindowStep::Raise;
    }
};
struct EveryFrame : ForgetsThePlayer {
    bool waiting() const { return true; }
};

// ------------------------------------------------------------- size and place ---

struct Size {
    int width, height;
};
constexpr Size kRequested[] = {{1280, 720},  {1920, 1080}, {2560, 1440}, {3840, 2160}, {1280, 800},  {1920, 1200}, {2560, 1600},
                               {2560, 1080}, {3416, 1440}, {3440, 1440}, {3840, 1600}, {5120, 1440}, {7680, 2160}};
struct Monitor {
    const char* name;
    SDL_Rect bounds, usable;
    float scale;
};
// In pixels, as the game's window is placed; the borders a system reports are in pixels too.
constexpr Monitor kMonitors[] = {
    {"1920x1080 at 100%", {0, 0, 1920, 1080}, {0, 0, 1920, 1032}, 1.0f},
    {"1920x1080 at 150%", {0, 0, 1920, 1080}, {0, 0, 1920, 1008}, 1.5f},
    {"3840x2160 at 225%", {0, 0, 3840, 2160}, {0, 0, 3840, 2052}, 2.25f},
    {"second, to the left and above", {-2560, -300, 2560, 1440}, {-2560, -300, 2560, 1392}, 1.0f},
    {"second, to the right, taskbar at its left", {1920, 0, 3440, 1440}, {1982, 0, 3378, 1440}, 1.0f},
    {"Steam Deck", {0, 0, 1280, 800}, {0, 0, 1280, 800}, 1.0f},
};
WindowBorders BordersAt(float scale) {
    const int frame = int(std::lround(8 * scale));
    return {int(std::lround(31 * scale)), frame, frame, frame};
}
using Fit = WindowFit (*)(int width, int height, WindowBorders borders, int x, int y, int w, int h);

Problems SizeAndPlace(Fit fit) {
    Problems problems;
    for (const Monitor& monitor : kMonitors) {
        for (const bool reported : {true, false}) { // Wayland tells no borders
            const WindowBorders borders = reported ? BordersAt(monitor.scale) : EstimatedBorders(monitor.scale);
            const SDL_Rect& area = monitor.usable;
            for (const Size& size : kRequested) {
                const WindowFit window = fit(size.width, size.height, borders, area.x, area.y, area.w, area.h);
                const int room = area.h - borders.top - borders.bottom;
                const std::string where = std::string(" on ") + monitor.name;
                const bool fits = size.width <= area.w && size.height <= room;
                if (fits && (window.width != size.width || window.height != size.height)) problems.insert("a size that fits is changed" + where);
                if (window.width > area.w || window.height > room) problems.insert("larger than the room" + where);
                if (!fits && window.width < area.w - 2 && window.height < room - 2) problems.insert("smaller than it could be" + where);
                if (std::abs(double(window.width) / window.height / (double(size.width) / size.height) - 1) > 0.003) problems.insert("another shape" + where);
                const int left = window.x - borders.left, top = window.y - borders.top;
                const int right = window.x + window.width + borders.right, bottom = window.y + window.height + borders.bottom;
                if (std::abs(left + right - (2 * area.x + area.w)) > 1 || std::abs(top + bottom - (2 * area.y + area.h)) > 1) problems.insert("off the centre" + where);
                if (top < area.y || bottom > area.y + area.h) problems.insert("title bar or bottom outside" + where);
            }
        }
    }
    return problems;
}

WindowFit FourFifths(int width, int height, WindowBorders borders, int x, int y, int w, int h) {
    const WindowFit fit = FitWindowToArea(width, height, borders, x, y, w * 4 / 5, h * 4 / 5);
    return {fit.width, fit.height, fit.x + w / 10, fit.y + h / 10};
}
WindowFit PrimaryCentre(int width, int height, WindowBorders borders, int, int, int w, int h) { return FitWindowToArea(width, height, borders, 0, 0, w, h); }
WindowFit ScaledTwice(int width, int height, WindowBorders borders, int x, int y, int w, int h) {
    const double scale = borders.top / 31.0;
    return FitWindowToArea(int(width / scale), int(height / scale), borders, x, y, w, h);
}

void Reported() {
    // 21:9 at 2560 x 1080, shown on a monitor of 1920 x 1080 as 1518 x 640 until then.
    const WindowFit now = FitWindowToArea(2560, 1080, {31, 8, 8, 8}, 0, 0, 1920, 1032);
    CHECK(now.width == 1920 && now.height == 810);
    CHECK(now.y >= 31 && now.y + now.height + 8 <= 1032);
    const WindowFit small = FitWindowToArea(1280, 540, {31, 8, 8, 8}, 0, 0, 1920, 1032);
    CHECK(small.width == 1280 && small.height == 540); // chosen by the player
}
void MonitorOfTheSetting() {
    std::vector<Display> displays;
    for (const Monitor& monitor : kMonitors) {
        Display display;
        display.id = SDL_DisplayID(displays.size() + 1);
        display.bounds = monitor.bounds;
        display.usable = monitor.usable;
        display.scale = monitor.scale;
        displays.push_back(display);
    }
    CHECK(DisplayForSetting(displays, 4)->bounds.x == -2560);
    CHECK(DisplayForSetting(displays, 7) == &displays[0] && DisplayForSetting(displays, 0) == &displays[0]); // one that is gone
    displays.resize(1);
    CHECK(DisplayForSetting(displays, 4) == &displays[0]);
    CHECK(DisplayForSetting({}, 1) == nullptr);
}
void Impossible() {
    for (const SDL_Rect& area : {SDL_Rect{0, 0, 0, 0}, SDL_Rect{0, 0, 1920, 0}, SDL_Rect{0, 0, 200, 30}}) {
        const WindowFit fit = FitWindowToArea(1920, 1080, {31, 8, 8, 8}, area.x, area.y, area.w, area.h);
        CHECK(fit.width >= 1 && fit.height >= 1);
    }
    CHECK(EstimatedBorders(0).top == EstimatedBorders(1).top && EstimatedBorders(2.25f).top == 90);
}
void StepNames() {
    std::set<std::string> names;
    for (const WindowStep step : {WindowStep::None, WindowStep::Raise, WindowStep::Restore}) {
        names.insert(WindowStepName(step));
    }
    CHECK(names.size() == 3 && !names.contains(""));
}

bool Any(const Problems& problems, std::string_view part) {
    return std::ranges::any_of(problems, [&](const std::string& problem) { return problem.find(part) != std::string::npos; });
}
void Detects(const Problems& sound, const Problems& defective, std::string_view part) {
    const About about("without the defect: " + Shown(sound) + "; with it: " + Shown(defective));
    CHECK(sound.empty() && Any(defective, part));
}

constexpr Scenario kScenarios[] = {
    {831, "the window comes to the front, from the launcher, a shortcut or minimized", [] { Expect(ComesUp<StartupWindow>()); }},
    {832, "Alt+Tab, another program and minimizing are the player's", [] { Expect(LeavesThePlayerAlone<StartupWindow>()); }},
    {833, "the largest size of the shape, centred, on every monitor and scale", [] { Expect(SizeAndPlace(FitWindowToArea)); }},
    {834, "the reported window, and a small one that was chosen", Reported},
    {835, "the monitor of the setting, also when it is gone", MonitorOfTheSetting},
    {836, "areas without room", Impossible},
    {837, "each step has its name in the log", StepNames},
    {838, "counterproof: it stays minimized", [] { Detects(ComesUp<StartupWindow>(), ComesUp<NeverRestores>(), "minimized"); }},
    {839, "counterproof: it stays behind", [] { Detects(ComesUp<StartupWindow>(), ComesUp<AsksOnce>(), "behind"); }},
    {840, "counterproof: Alt+Tab and minimizing undone", [] {
        Detects(LeavesThePlayerAlone<StartupWindow>(), LeavesThePlayerAlone<ForgetsThePlayer>(), "Alt+Tab while it loads is undone");
        Detects(LeavesThePlayerAlone<StartupWindow>(), LeavesThePlayerAlone<EveryFrame>(), "minimizing is undone");
    }},
    {881, "counterproof: four fifths of the monitor", [] { Detects(SizeAndPlace(FitWindowToArea), SizeAndPlace(FourFifths), "smaller than it could be"); }},
    {882, "counterproof: centred on the wrong monitor", [] { Detects(SizeAndPlace(FitWindowToArea), SizeAndPlace(PrimaryCentre), "off the centre on second"); }},
    {883, "counterproof: the scale applied twice", [] { Detects(SizeAndPlace(FitWindowToArea), SizeAndPlace(ScaledTwice), "a size that fits is changed on 1920x1080 at 150%"); }},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("window at the start", argc, argv);
}
