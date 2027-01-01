// Issue 1: Aspect Ratio, True Ultrawide and True Aspect Ratio, from tsr.ini to where a point of the scene lands on
// the screen. [mathematics] scenarios compare the port's numbers with ones worked out here; [game code] scenarios run the
// game's own camera, projection and conversion functions of the real boot images with the port's hooks in them, and the same
// hooks in a made-up image without them. No window opens and nothing is drawn: how a scene looks needs the running game.
#include "wide_lab.h"
#include "announced.h"

#include <climits>
#include <numbers>

#include "cheats.h"
#include "settings.h"
#include "tsr_launcher.h"

using namespace lab;

namespace {

bool Contains(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }
bool operator==(TsrSize a, TsrSize b) { return a.width == b.width && a.height == b.height; }

// ------------------------------------------------------------------ settings ---

struct Ini {
    TempFolder temp;
    fs::path file = temp.path() / "user" / "tsr.ini";
    Ini() = default;
    explicit Ini(std::string_view text) { Write(file, text); }
    std::string path() const { return Utf8(file); }
};
constexpr char kBothOn[] = "true_ultrawide = 1\ntrue_aspect_ratio = 1\n";
std::string On(std::string_view aspect, std::string_view more = "") {
    return "display_aspect = " + std::string(aspect) + "\n" + kBothOn + std::string(more);
}

TsrViewChoice ChoiceIn(const char* path) {
    TsrViewChoice choice{-1, -1, -1};
    tsr_view_choice(path, &choice);
    return choice;
}
TsrViewChoice ChoiceIn(const Ini& ini) { return ChoiceIn(ini.path().c_str()); }
bool IsOriginal(const TsrViewChoice& choice) {
    return choice.aspect == TSR_ASPECT_ORIGINAL && choice.true_ultrawide == 0 && choice.true_aspect_ratio == 0;
}
bool IsOriginal(const TsrView& view, TsrSize target = kFullHd) { return view.kind == TSR_ASPECT_NONE && view.target == target && *view.reason; }

// What the loader makes of a settings file at the start of the game.
TsrView ViewIn(const Ini& ini, TsrSize display, TsrSize window = {}) {
    const TsrViewChoice choice = ChoiceIn(ini);
    return tsr_view_select(&choice, &tsr_resolutions[tsr_render_resolution(ini.path().c_str(), "")], display, window);
}
TsrView ViewIn(const std::string& text, TsrSize display, TsrSize window = {}) { return ViewIn(Ini(text), display, window); }
// The Aspect Ratio the owner of this screen picks: the one of its shape, else 16:9.
std::string_view AspectOf(TsrSize screen) {
    for (const TsrAspect& aspect : tsr_aspects) {
        if (screen.width > 0 && screen.height > 0 && Near(Shape(screen) * aspect.height / aspect.width, 1, 0.03)) {
            return aspect.key;
        }
    }
    return "16:9";
}

constexpr TsrSize kScreens[] = {{1280, 720},  {1920, 1080}, {2560, 1440}, {3840, 2160}, {1280, 800},  {1920, 1200},
                                {2560, 1600}, {2560, 1080}, {3440, 1440}, {3840, 1600}, {5120, 2160}, {3840, 1080},
                                {5120, 1440}, {7680, 2160}, {1024, 768},  {1280, 960},  {1280, 1024}};

void EveryScreenOriginal(const Ini& ini) {
    CHECK(IsOriginal(ChoiceIn(ini)));
    for (const TsrSize screen : kScreens) {
        const About about(Named(screen));
        CHECK(IsOriginal(ViewIn(ini, screen)) && IsOriginal(ViewIn(ini, screen, screen)));
    }
}

void NoSettings() {
    EveryScreenOriginal(Ini());
    CHECK(IsOriginal(ChoiceIn(nullptr)) && IsOriginal(ChoiceIn("")));
}
void OldSettings() {
    for (const char* line : {"aspect_ratio = 21:9\n", "aspect_ratio = 32:9\n", "aspect_ratio = stretch\n", "aspect = 21:9\n", "ultrawide = 1\n"}) {
        const About about(line);
        const Ini ini(std::string(line) + "window_width = 3440\nwindow_height = 1440\nskip_intro = 1\n");
        EveryScreenOriginal(ini);
        LauncherSettings settings(ini.file);
        settings.Set(kDisplayAspectKey, "21:9");
        CHECK(settings.Save());
        CHECK(Contains(Read(ini.file), line) && Contains(Read(ini.file), "skip_intro = 1"));
        CHECK(ChoiceIn(ini).aspect == tsr_aspect_index("21:9") && !ChoiceIn(ini).true_ultrawide);
    }
}
void InvalidSettings() {
    for (const char* aspect : {"", "21:10", "ultrawide", "3440x1440", "AUTO", "-1", "64:27", "16:9:9"}) {
        for (const char* toggle : {"", "2", "yes", "-1", "01"}) {
            const Ini ini("display_aspect = " + std::string(aspect) + "\ntrue_ultrawide = " + toggle + "\ntrue_aspect_ratio = " + toggle + "\n");
            const About about(std::string(aspect) + ", " + toggle);
            EveryScreenOriginal(ini);
        }
    }
    CHECK(tsr_aspect_index("no such") == TSR_ASPECT_ORIGINAL && tsr_aspect_index(nullptr) == TSR_ASPECT_ORIGINAL);
    TsrViewChoice outside{TSR_ASPECT_COUNT + 3, 1, 1};
    CHECK(IsOriginal(tsr_view_select(&outside, &tsr_resolutions[0], {3440, 1440}, {})));
}
void OriginalByDefault() {
    std::map<std::string, std::string> defaults;
    for (const ManagedSetting& setting : ManagedSettings()) {
        defaults[std::string(setting.key)] = setting.default_value;
    }
    CHECK(defaults.at("display_aspect") == "16:9" && defaults.at("true_ultrawide") == "0" && defaults.at("true_aspect_ratio") == "0");
    CHECK(std::string_view(tsr_aspects[TSR_ASPECT_ORIGINAL].name) == "16:9 Original");
    EveryScreenOriginal(Ini("display_aspect = 16:9\n"));
    for (const TsrSize screen : kScreens) { // the toggles do nothing in the original shape
        CHECK(IsOriginal(ViewIn(On("16:9"), screen)) && IsOriginal(ViewIn(On("16:9"), screen, screen)));
    }
}
void RealShapes() {
    const struct {
        const char* aspect;
        TsrSize display;
        TsrAspectKind kind;
        TsrSize target;
    } cases[] = {{"21:9", {3440, 1440}, TSR_ASPECT_WIDER, {2580, 1080}},   {"21:9", {3840, 1600}, TSR_ASPECT_WIDER, {2592, 1080}},
                 {"21:9", {5120, 2160}, TSR_ASPECT_WIDER, {2560, 1080}},   {"32:9", {5120, 1440}, TSR_ASPECT_WIDER, {3840, 1080}},
                 {"16:10", {1920, 1200}, TSR_ASPECT_TALLER, {1920, 1200}}, {"4:3", {1600, 1200}, TSR_ASPECT_TALLER, {1920, 1440}}};
    for (const auto& [aspect, display, kind, target] : cases) {
        const About about(Named(display));
        for (const TsrSize window : {TsrSize{}, TsrSize{1280, 720}}) { // a window of another shape leaves the display's
            const TsrView view = ViewIn(On(aspect), display, window);
            CHECK(view.kind == kind && view.target == target && std::string_view(view.source) == "display");
            CHECK(!view.reduced && !*view.reason);
        }
    }
    // Another screen never changes the chosen shape.
    for (const TsrSize display : {TsrSize{3440, 1440}, TsrSize{1920, 1200}, TsrSize{3840, 2160}, TsrSize{0, 0}}) {
        const About about(Named(display));
        CHECK(IsOriginal(ViewIn(On("16:9"), display)));
    }
    const TsrView elsewhere = ViewIn(On("21:9"), {1920, 1200});
    CHECK(elsewhere.target == (TsrSize{2560, 1080}) && std::string_view(elsewhere.source) == "nominal");
    // Each half of the pictures has its own switch.
    CHECK(IsOriginal(ViewIn("display_aspect = 21:9\ntrue_aspect_ratio = 1\n", {3440, 1440})));
    CHECK(IsOriginal(ViewIn("display_aspect = 16:10\ntrue_ultrawide = 1\n", {1920, 1200})));
    CHECK(ViewIn("display_aspect = 21:9\ntrue_ultrawide = 1\n", {3440, 1440}).kind == TSR_ASPECT_WIDER);
    CHECK(ViewIn("display_aspect = 16:10\ntrue_aspect_ratio = 1\n", {1920, 1200}).kind == TSR_ASPECT_TALLER);
    // Automatic (Match Display) is gone: a file that still names it gets the original picture.
    CHECK(tsr_aspect_index("auto") == TSR_ASPECT_ORIGINAL);
    for (const TsrAspect& aspect : tsr_aspects) {
        CHECK(!Contains(aspect.key, "auto") && !Contains(aspect.name, "Automatic"));
    }
    const Ini legacy(On("auto"));
    for (const TsrSize screen : kScreens) {
        const About about(Named(screen));
        CHECK(ChoiceIn(legacy).aspect == TSR_ASPECT_ORIGINAL && IsOriginal(ViewIn(legacy, screen)));
    }
}
void Persistence() {
    const Ini ini("# mine\nkey_cross = x\n");
    for (const TsrAspect& aspect : tsr_aspects) {
        for (const char* toggle : {"1", "0"}) {
            LauncherSettings settings(ini.file);
            settings.Set(kDisplayAspectKey, aspect.key);
            settings.Set(kTrueUltrawideKey, toggle);
            settings.Set(kTrueAspectRatioKey, toggle);
            CHECK(settings.Save());
            const LauncherSettings again(ini.file);
            CHECK(again.Get(kDisplayAspectKey) == aspect.key && again.Get(kTrueUltrawideKey) == toggle && again.Get(kTrueAspectRatioKey) == toggle);
            const TsrViewChoice choice = ChoiceIn(ini);
            CHECK(&tsr_aspects[choice.aspect] == &aspect && choice.true_ultrawide == (*toggle == '1') && choice.true_aspect_ratio == (*toggle == '1'));
        }
    }
    CHECK(Contains(Read(ini.file), "# mine") && Contains(Read(ini.file), "key_cross = x"));
}
void ResetToDefaults() {
    const Ini ini(On("21:9", "enabled_mods = russian\n"));
    REQUIRE(ViewIn(ini, {3440, 1440}).kind == TSR_ASPECT_WIDER);
    LauncherSettings settings(ini.file);
    settings.ResetToDefaults();
    CHECK(ViewIn(ini, {3440, 1440}).kind == TSR_ASPECT_WIDER); // not before it is saved
    CHECK(settings.Save());
    EveryScreenOriginal(ini);
    CHECK(Contains(Read(ini.file), "enabled_mods = russian"));
}
void WithoutLauncher() {
    const Ini ini(On("21:9", "show_launcher = 0\n"));
    CHECK(!LauncherWanted(true, LauncherSettings(ini.file).GetBool(kShowLauncherKey, true), false, false));
    const TsrView view = ViewIn(ini, {3440, 1440});
    CHECK(view.kind == TSR_ASPECT_WIDER && view.target == (TsrSize{2580, 1080}));
}
void ChangedSettings() {
    const Ini ini;
    LauncherSettings settings(ini.file);
    const struct {
        const char *aspect, *ultrawide, *taller;
        TsrSize display, target;
    } steps[] = {{"21:9", "0", "0", {3440, 1440}, {1920, 1080}}, {"21:9", "1", "0", {3440, 1440}, {2580, 1080}},
                 {"32:9", "1", "0", {5120, 1440}, {3840, 1080}}, {"16:10", "1", "0", {1920, 1200}, {1920, 1080}},
                 {"16:10", "0", "1", {1920, 1200}, {1920, 1200}}, {"16:9", "1", "1", {1920, 1200}, {1920, 1080}}};
    TsrSize before = kFullHd;
    for (const auto& step : steps) {
        const About about(std::string(step.aspect) + " " + step.ultrawide + step.taller);
        settings.Set(kDisplayAspectKey, step.aspect);
        settings.Set(kTrueUltrawideKey, step.ultrawide);
        settings.Set(kTrueAspectRatioKey, step.taller);
        CHECK(settings.Save());
        const TsrView view = ViewIn(ini, step.display);
        CHECK(view.target == step.target);
        before = view.target;
    }
    settings.Set(kDisplayAspectKey, "32:9");
    CHECK(ViewIn(ini, {5120, 1440}).target == before); // chosen, not saved
}
void SafeFallback() {
    const struct {
        std::string text;
        TsrSize display;
        const char* reason;
    } cases[] = {{"display_aspect = 21:9\n", {3440, 1440}, "True Ultrawide is off"},
                 {"display_aspect = 4:3\n", {1024, 768}, "True Aspect Ratio is off"},
                 {On("5:4"), {1230, 1000}, "narrower than 5:4"},
                 {On("16:9"), {3440, 1440}, "the picture is 16:9"}};
    for (const auto& test : cases) {
        for (const TsrResolution& resolution : tsr_resolutions) {
            const About about(test.reason + std::string(" at ") + resolution.key);
            const TsrView view = ViewIn(test.text + "render_resolution = " + resolution.key + "\n", test.display);
            CHECK(IsOriginal(view, {resolution.width, resolution.height}) && Contains(view.reason, test.reason));
            CHECK(view.pro_memory == resolution.pro_memory && !view.reduced);
        }
    }
}

// -------------------------------------------------------- pictures of the main build ---

// USA 1.02 as a made-up image, and as the real one where it is.
template <typename Run> void InMainGame(Run&& run) {
    for (const bool real : {false, true}) {
        const About opening(real ? "real image of CUSA19610 1.02" : "made-up image of CUSA19610 1.02");
        if (WideGame* const game = GameOf(WideFormOf("CUSA19610-1.02"), real)) {
            const About about("this game", [game] { return game->State(); });
            run(*game);
            game->Remove();
        }
    }
}

constexpr TsrSize kWider[] = {{2560, 1080}, {2580, 1080}, {2592, 1080}, {3840, 1080}}, kTaller[] = {{1920, 1200}, {1920, 1440}, {1920, 1536}};
using Targets = std::vector<TsrSize>;
Targets Every() {
    Targets all(std::begin(kWider), std::end(kWider));
    all.insert(all.end(), std::begin(kTaller), std::end(kTaller));
    return all;
}
const Targets kSome{{2580, 1080}, {3840, 1080}, {1920, 1440}};
bool IsWider(const Shot& shot) { return Shape(shot.target) > kOriginal * 1.01; }

using OnShot = std::function<void(WideGame& game, const Shot& original, const Shot& shot)>;
void ForEach(const Targets& targets, const OnShot& run, double degrees = 40) {
    InMainGame([&](WideGame& game) {
        const Shot original = OriginalShot(game, degrees);
        for (const TsrSize target : targets) {
            const About about(Named(target));
            REQUIRE(game.Install(target));
            run(game, original, game.Take(target, degrees));
        }
    });
}

void CheckNothingWrong(const Shot& original, const Shot& shot) {
    const Problems problems = Compare(original, shot);
    const About about("wrong: " + Shown(problems));
    CHECK(problems.empty());
}

double Tangent(double degrees) { return std::tan(degrees * std::numbers::pi / 360); }
// Half the scene's width and height the player sees at a distance.
Point Half(const Matrix& world, double distance) { return {distance / world[0], distance / world[5], 0}; }

// ------------------------------------------------------------- screens and targets ---

// One screen: full screen and in a window, then drawn by the game's code.
void Screen(TsrSize screen, const char* aspect, TsrAspectKind kind, TsrSize target) {
    const struct {
        const char* key;
        TsrSize display, window;
    } ways[] = {{aspect, screen, {}}, {aspect, {3840, 2160}, screen}, {aspect, {8192, 8192}, screen}};
    for (const auto& way : ways) {
        const About about(std::string(way.key) + " on " + Named(way.display));
        const TsrView view = ViewIn(On(way.key), way.display, way.window);
        CHECK(view.kind == kind && view.target == target && !view.reduced && (kind != TSR_ASPECT_NONE) == !*view.reason);
        CHECK(IsOriginal(ViewIn("display_aspect = " + std::string(way.key) + "\n", way.display, way.window)));
    }
    const About about("drawn at " + Named(target));
    InMainGame([&](WideGame& game) {
        const Shot original = OriginalShot(game);
        if (kind == TSR_ASPECT_NONE) {
            CHECK(game.Untouched());
            CheckNothingWrong(original, game.Take(screen));
            return;
        }
        REQUIRE(game.Install(target));
        const Shot shot = game.Take(target);
        CheckNothingWrong(original, shot);
        // What the edge of the original picture is away from the screen's, on the screen.
        const Point edge = Half(original.world, 2500);
        const Pixel corner = PixelOf(shot.world, {edge.x, edge.y, -2500}, screen);
        const double beside = (screen.width - screen.height * kOriginal) / 2, above = (screen.height - screen.width / kOriginal) / 2;
        CHECK(Near(screen.width - corner.x, std::max(beside, 0.0), 3) && Near(corner.y, std::max(above, 0.0), 3));
    });
}

// The numbers of the issue: how much more scene there is at each side, in the screen's pixels.
void MoreAtEachSide(TsrSize screen, TsrSize original_screen, double wanted) {
    const TsrView view = ViewIn(On(AspectOf(screen)), screen);
    REQUIRE(view.kind == TSR_ASPECT_WIDER);
    const double shown = CameraOf(kOriginal)[0] / CameraOf(Shape(view.target))[0] * original_screen.width;
    CHECK(Near((shown - original_screen.width) / 2, wanted, 1.5));
    const TsrFrame frame = tsr_original_frame(screen.width, screen.height);
    CHECK(frame.width == original_screen.width && frame.height == original_screen.height && frame.y == 0 && Near(frame.x, wanted, 0.5));
}

void OddSizes() {
    for (const TsrSize screen : {TsrSize{2559, 1079}, {3441, 1439}, {3439, 1441}, {1919, 1199}, {1281, 959}, {1279, 1023}, {5119, 1439}}) {
        const About about(Named(screen));
        const TsrView view = ViewIn(On(AspectOf(screen)), screen);
        CHECK(view.kind == (Shape(screen) > kOriginal ? TSR_ASPECT_WIDER : TSR_ASPECT_TALLER));
        CHECK(view.target.width % 2 == 0 && view.target.height % 2 == 0);
        CHECK(Near(Shape(view.target) / Shape(screen), 1, 0.001));
    }
    for (const TsrSize screen : {TsrSize{1366, 768}, {854, 480}, {853, 480}, {1919, 1079}, {2559, 1439}}) {
        const About about(Named(screen));
        CHECK(tsr_aspect_kind(screen.width, screen.height) == TSR_ASPECT_NONE && IsOriginal(ViewIn(On("16:9"), screen)));
    }
}
void InvalidSizes() {
    for (const TsrSize screen : {TsrSize{0, 0}, {-3440, 1440}, {3440, 0}, {0, 1440}, {-1, -1}, {INT_MIN, INT_MIN}, {INT_MAX, INT_MAX}}) {
        const About about(Named(screen));
        CHECK(IsOriginal(ViewIn(On("16:9"), screen)));
        CHECK(tsr_aspect_kind(screen.width, screen.height) == (screen.width == INT_MAX ? TSR_ASPECT_TALLER : TSR_ASPECT_NONE));
        CHECK(!tsr_render_target_fits(screen.width, screen.height));
        const TsrView named = ViewIn(On("21:9"), screen, screen); // the shape's own proportions then
        CHECK(named.kind == TSR_ASPECT_WIDER && named.target == (TsrSize{2560, 1080}));
    }
    InMainGame([](WideGame& game) {
        CHECK(!game.Install({0, 1080}) && !game.Install({2580, 0}) && !game.Install({-2580, 1080}));
        CHECK(game.Untouched() && *game.why);
    });
}
void UnlistedShape() {
    // A screen of no listed shape keeps the chosen one.
    const struct {
        const char* aspect;
        TsrSize display, target;
    } cases[] = {{"16:10", {3000, 2000}, {1920, 1200}}, {"4:3", {2160, 1440}, {1920, 1440}},  {"21:9", {2000, 1000}, {2560, 1080}},
                 {"21:9", {3840, 1100}, {2560, 1080}},  {"32:9", {3200, 1000}, {3840, 1080}}, {"32:9", {8000, 1000}, {3840, 1080}}};
    for (const auto& [aspect, display, target] : cases) {
        const About about(Named(display));
        CHECK(ViewIn(On(aspect), display).target == target);
        CHECK(IsOriginal(ViewIn(On("16:9"), display)));
    }
    // The game's code takes any size, listed or not.
    for (const TsrSize wanted : {TsrSize{1920, 1280}, {2160, 1080}, {3770, 1080}, {3456, 1080}, {3840, 1080}}) {
        const About about(Named(wanted));
        InMainGame([&](WideGame& game) {
            const Shot original = OriginalShot(game);
            REQUIRE(game.Install(wanted));
            CheckNothingWrong(original, game.Take(wanted));
        });
    }
}

// ------------------------------------------------------------------ geometry ---

struct Box {
    double left = 1e9, right = -1e9, top = 1e9, bottom = -1e9;
    double width() const { return right - left; }
    double height() const { return bottom - top; }
};
Box BoxOf(const Matrix& matrix, const std::vector<Point>& points, TsrSize target) {
    Box box;
    for (const Point& point : points) {
        const Pixel pixel = PixelOf(matrix, point, target);
        box = {std::min(box.left, pixel.x), std::max(box.right, pixel.x), std::min(box.top, pixel.y), std::max(box.bottom, pixel.y)};
    }
    return box;
}
std::vector<Point> Circle(Point centre, double radius) {
    std::vector<Point> points;
    for (int i = 0; i < 360; ++i) {
        const double angle = i * std::numbers::pi / 180;
        points.push_back({centre.x + radius * std::cos(angle), centre.y + radius * std::sin(angle), centre.z});
    }
    return points;
}
// A pilot: head, shoulders, feet.
std::vector<Point> Pilot(double x, double depth, double y = -100) {
    std::vector<Point> outline = Circle({x, y + 150, -depth}, 14);
    for (const auto& [dx, dy] : {std::pair{-24.0, 120.0}, {24.0, 120.0}, {-20.0, 0.0}, {20.0, 0.0}, {0.0, 60.0}}) {
        outline.push_back({x + dx, y + dy, -depth});
    }
    return outline;
}
// The same place, counted from the centre, and the same size as in the original picture.
bool Keeps(const Shot& original, const Shot& shot, const std::vector<Point>& points) {
    const double size = SizeOf(shot.target, original.target);
    return std::ranges::all_of(points, [&](const Point& point) {
        const Pixel before = PixelOf(original.world, point, original.target), after = PixelOf(shot.world, point, shot.target);
        const double x = (before.x - original.target.width / 2.0) * size, y = (before.y - original.target.height / 2.0) * size;
        return Near(after.x - shot.target.width / 2.0, x, 0.5 + std::abs(x) * 0.002) && Near(after.y - shot.target.height / 2.0, y, 0.5 + std::abs(y) * 0.002);
    });
}
bool InView(const Shot& shot, const std::vector<Point>& points) {
    return std::ranges::all_of(points, [&](const Point& point) { return PixelOf(shot.world, point, shot.target).visible; });
}
bool OutOfView(const Shot& shot, const std::vector<Point>& points) {
    return std::ranges::none_of(points, [&](const Point& point) { return PixelOf(shot.world, point, shot.target).visible; });
}
// Outside the original picture, whole in the new one.
bool Appears(const Shot& original, const Shot& shot, const std::vector<Point>& points) { return OutOfView(original, points) && InView(shot, points); }
// A place just beyond the original picture where the new one has more: at a side, or above or below.
Point Beyond(const Shot& original, const Shot& shot, double depth, int side, double share = 0.5) {
    const Point before = Half(original.world, depth), after = Half(shot.world, depth);
    return IsWider(shot) ? Point{side * (before.x + share * (after.x - before.x)), 0, -depth} : Point{0, side * (before.y + share * (after.y - before.y)), -depth};
}

void CentreKept() {
    ForEach(Every(), [](WideGame&, const Shot&, const Shot& shot) {
        for (const double depth : {150.0, 900.0, 2500.0, 15000.0}) {
            const Pixel centre = PixelOf(shot.world, {0, 0, -depth}, shot.target);
            CHECK(Near(centre.x, shot.target.width / 2.0, 0.01) && Near(centre.y, shot.target.height / 2.0, 0.01) && centre.visible);
        }
        const Pixel zero = PixelOf(shot.hud, {0, 0, 0}, shot.target);
        CHECK(Near(zero.x, shot.target.width / 2.0, 0.01) && Near(zero.y, shot.target.height / 2.0, 0.01));
    });
}
// The pixels a length of 100 takes, along x or along y, all over the original picture.
void Scale(bool across) {
    ForEach(Every(), [&](WideGame&, const Shot& original, const Shot& shot) {
        const double size = SizeOf(shot.target, original.target);
        for (const double depth : {600.0, 2500.0, 12000.0}) {
            for (const double place : {-0.55, 0.0, 0.5}) {
                const Point from{across ? place * depth : 0, across ? 0 : place * 0.6 * depth, -depth};
                const Point to{from.x + (across ? 100 : 0), from.y + (across ? 0 : 100), -depth};
                const auto length = [&](const Shot& in) {
                    const Pixel a = PixelOf(in.world, from, in.target), b = PixelOf(in.world, to, in.target);
                    return across ? b.x - a.x : a.y - b.y;
                };
                CHECK(Near(length(shot) / length(original), size, 0.002));
                CHECK(Near(length(original), 100 / depth / Tangent(40) * 540, 0.002 * length(original))); // independent of both
            }
        }
    });
}
double Roundness(const Matrix& matrix, Point centre, double radius, TsrSize target) {
    const Box box = BoxOf(matrix, Circle(centre, radius), target);
    return box.width() / box.height();
}
void RoundCircle() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        for (const double depth : {700.0, 2500.0}) {
            for (const Point centre : {Point{0, 0, -depth}, Beyond(original, shot, depth, 1), Beyond(original, shot, depth, -1)}) {
                CHECK(Near(Roundness(shot.world, centre, 60, shot.target), 1, 0.002));
            }
        }
        for (const Point centre : {Point{0, 0, 0}, Point{-900, 480, 0}, Point{700, -400, 0}}) {
            CHECK(Near(Roundness(shot.hud, centre, 50, shot.target), 1, 0.002));
        }
    });
}
void SquareSquare() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        for (const double x : {-1500.0, 0.0, 1300.0}) {
            const std::vector<Point> square{{x, 0, -2500}, {x + 200, 0, -2500}, {x + 200, 200, -2500}, {x, 200, -2500}};
            const Box after = BoxOf(shot.world, square, shot.target), before = BoxOf(original.world, square, original.target);
            CHECK(Near(after.width() / after.height(), 1, 0.002));
            CHECK(Near(after.width(), before.width() * SizeOf(shot.target, original.target), 0.3));
        }
        const std::vector<Point> icon{{-40, -40, 0}, {40, -40, 0}, {40, 40, 0}, {-40, 40, 0}};
        const Box box = BoxOf(shot.hud, icon, shot.target);
        CHECK(Near(box.width(), 80 * SizeOf(shot.target, kFullHd), 0.2) && Near(box.height(), box.width(), 0.2));
    });
}
void CharacterProportions() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        const Box true_size = BoxOf(CameraOf(kOriginal), Pilot(0, 2500), kFullHd);
        for (const double x : {-1400.0, 0.0, 900.0}) {
            const Box before = BoxOf(original.world, Pilot(x, 2500), original.target), after = BoxOf(shot.world, Pilot(x, 2500), shot.target);
            const double size = SizeOf(shot.target, original.target);
            CHECK(Near(after.height() / after.width(), true_size.height() / true_size.width(), 0.02));
            CHECK(Near(after.height(), before.height() * size, 0.3) && Near(after.width(), before.width() * size, 0.3));
        }
    });
}
void MoreAcross() {
    ForEach(Targets(std::begin(kWider), std::end(kWider)), [](WideGame&, const Shot& original, const Shot& shot) {
        for (const double depth : {900.0, 2500.0, 9000.0}) {
            const Point before = Half(original.world, depth), after = Half(shot.world, depth);
            CHECK(Near(after.x, depth * Tangent(40) * Shape(shot.target), after.x * 0.002) && after.x > before.x * 1.3);
            CHECK(Near(after.y, before.y, before.y * 0.001));
            for (const int side : {-1, 1}) {
                for (const double share : {0.02, 0.5, 0.98}) {
                    CHECK(Appears(original, shot, {Beyond(original, shot, depth, side, share)}));
                }
            }
        }
    });
    MoreAtEachSide({2560, 1080}, {1920, 1080}, 320);
    MoreAtEachSide({3440, 1440}, {2560, 1440}, 440);
    MoreAtEachSide({5120, 2160}, {3840, 2160}, 640);
}
void MoreDown() {
    ForEach(Targets(std::begin(kTaller), std::end(kTaller)), [](WideGame&, const Shot& original, const Shot& shot) {
        for (const double depth : {900.0, 2500.0, 9000.0}) {
            const Point before = Half(original.world, depth), after = Half(shot.world, depth);
            CHECK(Near(after.y, depth * Tangent(40) * kOriginal / Shape(shot.target), after.y * 0.002) && after.y > before.y * 1.1);
            CHECK(Near(after.x, before.x, before.x * 0.002));
            for (const int side : {-1, 1}) {
                for (const double share : {0.02, 0.5, 0.98}) {
                    CHECK(Appears(original, shot, {Beyond(original, shot, depth, side, share)}));
                }
            }
        }
    });
}
void NothingCutOff() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        for (const double depth : {900.0, 2500.0, 9000.0}) {
            const Point edge = Half(original.world, depth);
            for (const double x : {-0.998, 0.0, 0.998}) {
                for (const double y : {-0.998, 0.0, 0.998}) {
                    CHECK(InView(shot, {{edge.x * x, edge.y * y, -depth}}));
                }
            }
        }
        for (const double x : {-959.0, 959.0}) {
            CHECK(PixelOf(shot.hud, {x, 539, 0}, shot.target).visible && PixelOf(shot.hud, {x, -539, 0}, shot.target).visible);
        }
    });
}
void NoZoom() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        // Nothing is nearer: the same length has the same share of the side that stays.
        const Point before = Half(original.world, 2500), after = Half(shot.world, 2500);
        IsWider(shot) ? CHECK(Near(after.y / before.y, 1, 0.001)) : CHECK(Near(after.x / before.x, 1, 0.002));
        CHECK(!Compare(original, shot).contains("cut off"));
        const double perspective = original.world[11] * original.world[14];
        CHECK(Near(shot.world[11] * shot.world[14], perspective, std::abs(perspective) * 0.001) && Near(shot.world[10], original.world[10], 0.001));
    });
}
void InterfaceProjection() {
    const struct {
        TsrSize target;
        double left, top, width, height;
    } cases[] = {{{1920, 1080}, 0, 0, 1920, 1080},   {{2560, 1080}, 320, 0, 1920, 1080}, {{2580, 1080}, 330, 0, 1920, 1080},
                 {{2592, 1080}, 336, 0, 1920, 1080}, {{3840, 1080}, 960, 0, 1920, 1080}, {{1920, 1200}, 0, 60, 1920, 1080},
                 {{1920, 1440}, 0, 180, 1920, 1080}, {{1920, 1536}, 0, 228, 1920, 1080}, {{3440, 1440}, 440, 0, 2560, 1440}};
    InMainGame([&](WideGame& game) {
        for (const auto& test : cases) {
            const About about(Named(test.target));
            REQUIRE(game.Install(test.target));
            const Matrix hud = game.Set(WideGame::kInterfacePass, InterfaceOf(), test.target);
            const Pixel left_top = PixelOf(hud, {-960, 540, 0}, test.target), right_bottom = PixelOf(hud, {960, -540, 0}, test.target);
            CHECK(Near(left_top.x, test.left, 0.5) && Near(left_top.y, test.top, 0.5));
            CHECK(Near(right_bottom.x, test.left + test.width, 0.5) && Near(right_bottom.y, test.top + test.height, 0.5));
            const TsrFrame frame = tsr_original_frame(test.target.width, test.target.height);
            CHECK(frame.x == test.left && frame.y == test.top && frame.width == test.width && frame.height == test.height);
        }
    });
}
void Perspective() {
    for (const double degrees : {20.0, 35.0, 50.0, 75.0}) {
        const About about(std::to_string(int(degrees)) + " degrees");
        ForEach(kSome, [&](WideGame&, const Shot& original, const Shot& shot) {
            CHECK(Near(double(shot.world[5]) / shot.world[0], Shape(shot.target), 0.01));
            const double vertical = 1 / Tangent(degrees) * (IsWider(shot) ? 1 : Shape(shot.target) / kOriginal);
            CHECK(Near(shot.world[5], vertical, vertical * 0.002));
            CheckNothingWrong(original, shot);
        }, degrees);
    }
}

// Interface units of a place in the scene: the original picture's half width is 960 of them.
Point InterfacePlace(Point point, double degrees = 40) {
    const double unit = 540 / (-point.z * Tangent(degrees));
    return {point.x * unit, point.y * unit, 0};
}
const std::vector<Point> kPlaces{{0, 0, -2500}, {-1500, 700, -2500}, {1600, -880, -2500}, {2100, 40, -2500}, {-300, 150, -700}, {-4000, 2200, -9000}};

// The game's own function that puts a name, a marker or a balloon at a place of the scene, in every executable.
void WorldToScreen() {
    InEveryGame([](WideGame& game) {
        for (const TsrSize target : {TsrSize{1920, 1080}, {2580, 1080}, {3840, 1080}, {1920, 1440}}) {
            const About about(Named(target));
            if (!(target == kFullHd)) {
                REQUIRE(game.Install(target));
            }
            const Shot shot = game.Take(target);
            for (int which = 0; which < kConversions; ++which) {
                for (const Point& place : kPlaces) {
                    const Point at = game.ToInterface(place, which), wanted = InterfacePlace(place);
                    CHECK(Near(at.x, wanted.x, 1.5) && Near(at.y, wanted.y, 1.5));
                    const Pixel marker = PixelOf(shot.hud, {at.x, at.y, 0}, target), object = PixelOf(shot.world, place, target);
                    CHECK(Near(marker.x, object.x, 0.05) && Near(marker.y, object.y, 0.05));
                }
            }
        }
    }, Only::kReal);
}
void ScreenToWorld() {
    InEveryGame([](WideGame& game) {
        for (const TsrSize target : {TsrSize{2580, 1080}, {3840, 1080}, {1920, 1440}}) {
            const About about(Named(target));
            REQUIRE(game.Install(target));
            game.Take(target);
            const double across = 2500 * Tangent(40) * std::max(Shape(target), kOriginal), down = across / Shape(target);
            const struct {
                Pixel pixel;
                Point place;
            } corners[] = {{{0, 0}, {-across, down}},
                           {{double(target.width), 0}, {across, down}},
                           {{0, double(target.height)}, {-across, -down}},
                           {{target.width / 2.0, target.height / 2.0}, {0, 0}}};
            for (const auto& corner : corners) {
                const Point place = game.ToWorld(corner.pixel, 2500);
                CHECK(Near(place.x, corner.place.x, across * 0.002) && Near(place.y, corner.place.y, down * 0.002));
            }
        }
    }, Only::kReal);
}
void RoundTrip() {
    InEveryGame([](WideGame& game) {
        for (const TsrSize target : {TsrSize{2592, 1080}, {1920, 1536}}) {
            const About about(Named(target));
            REQUIRE(game.Install(target));
            const Shot shot = game.Take(target);
            for (int which = 0; which < kConversions; ++which) {
                for (const Point& place : kPlaces) {
                    const Point there = game.ToInterface(place, which);
                    const Point back = game.ToWorld(PixelOf(shot.hud, {there.x, there.y, 0}, target), -place.z);
                    CHECK(Near(back.x, place.x, 1) && Near(back.y, place.y, 1));
                }
            }
        }
    }, Only::kReal);
}

// Where the interface puts what belongs to a place of the scene: the game's own answer in a real image.
Point MarkedAt(WideGame& game, Point place) { return game.real ? game.ToInterface(place) : InterfacePlace(place); }

// The code that says how large the game's picture is; its viewports and scissors come from there.
void PictureSizeInTheCode() {
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(BuildKey(build));
        const auto& sites = build.resolution_sites;
        for (const bool real : {false, true}) {
            std::optional<Guest> guest = real ? OpenGuest(BootOf(BuildKey(build))) : std::optional(BlankGuest());
            if (!guest) {
                ++missing;
                continue;
            }
            for (const TsrResolutionSite& site : sites) {
                if (!real) {
                    std::memcpy(guest->image() + site.offset, site.opcode, site.opcode_length);
                    std::memcpy(guest->image() + site.offset + site.opcode_length, &site.value, 4);
                }
            }
            for (const TsrSize target : {TsrSize{2580, 1080}, {3840, 1080}, {1920, 1536}}) {
                Guest copy = *guest;
                const TsrResolution wanted{"", "", target.width, target.height, 0};
                char error[200] = "";
                REQUIRE(tsr_apply_resolution(copy.image(), copy.size, sites.data(), sites.size(), &wanted, error, sizeof(error)));
                std::map<uint32_t, int> values;
                for (const TsrResolutionSite& site : sites) {
                    uint32_t now;
                    std::memcpy(&now, copy.image() + site.offset + site.opcode_length, 4);
                    CHECK(now == uint32_t(site.value == 1920 || site.value == 3840 ? target.width : target.height));
                    ++values[now];
                }
                CHECK(sites.size() == 12 && values[uint32_t(target.width)] == 6 && values[uint32_t(target.height)] == 6);
            }
        }
    }
    MissingImages(missing, SupportedBuilds().size());
}
void Viewports() {
    ForEach(kSome, [](WideGame& game, const Shot&, const Shot& shot) {
        Matrix corner = InterfaceOf(); // copies a texture: its origin is a corner
        corner[12] = -1;
        corner[13] = 1;
        CHECK(game.Set(WideGame::kInterfacePass, corner, shot.target) == corner);
        for (const TsrSize other : {TsrSize{1024, 1024}, {512, 288}, {2048, 1024}}) { // shadows and pictures of their own
            CHECK(game.Set(WideGame::kInterfacePass, InterfaceOf(), other) == InterfaceOf());
        }
        const TsrSize half{shot.target.width / 2, shot.target.height / 2}; // a smaller copy of the same picture
        CHECK(game.Set(WideGame::kInterfacePass, InterfaceOf(), half) == shot.hud);
    });
}
// Objects between the original edge and the new one: the game takes them for visible, and so are they.
void Culling(int side) {
    ForEach(Every(), [&](WideGame& game, const Shot& original, const Shot& shot) {
        for (const double share : {0.05, 0.5, 0.95}) {
            const Point object = Beyond(original, shot, 2500, side, share);
            CHECK(Appears(original, shot, {object}));
            if (game.real) {
                const Point low = game.ToWorld({0, double(shot.target.height)}, 2500), high = game.ToWorld({double(shot.target.width), 0}, 2500);
                CHECK(object.x >= low.x && object.x <= high.x && object.y >= low.y && object.y <= high.y);
            }
            const Point place = InterfacePlace(object); // markers: the interface's own test
            const std::array<float, 2> room = game.MarkerRoom(0, 0);
            CHECK(std::abs(place.x) <= 960 + room[0] && std::abs(place.y) <= 540 + room[1]);
        }
        const std::array<float, 2> room = game.MarkerRoom(40, 25);
        const double shape = Shape(shot.target);
        CHECK(Near(room[0], 40 + std::max(540 * shape - 960, 0.0), 0.1) && Near(room[1], 25 + std::max(960 / shape - 540, 0.0), 0.1));
    });
}
void CameraLimits() {
    for (const double degrees : {25.0, 40.0, 60.0}) {
        const About about(std::to_string(int(degrees)) + " degrees");
        ForEach(Every(), [&](WideGame& game, const Shot&, const Shot& shot) {
            for (const double distance : {800.0, 2500.0, 6000.0}) {
                const Point half = Half(shot.world, distance);
                CHECK(Near(game.LimitAcross(degrees, distance), half.x, half.x * 0.003));
                CHECK(Near(game.LimitUp(degrees, distance), half.y, half.y * 0.003));
            }
        }, degrees);
    }
    InMainGame([](WideGame& game) { CHECK(Near(game.LimitAcross(40, 2500), 2500 * Tangent(40) * kOriginal, 1)); });
}

// ---------------------------------------------------------------- Remembrance ---

void Characters() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        for (const double x : {-1100.0, -250.0, 0.0, 640.0, 1200.0}) {
            CHECK(Keeps(original, shot, Pilot(x, 2500)) && InView(shot, Pilot(x, 2500)));
        }
    });
}
// A row of things across the whole new picture at a distance: those of the original keep their place, and there are more.
void Layer(double depth) {
    const About about("a layer " + std::to_string(int(depth)) + " away");
    ForEach(Every(), [&](WideGame&, const Shot& original, const Shot& shot) {
        const Point half = Half(shot.world, depth);
        std::vector<Point> things;
        int before = 0, after = 0;
        for (int i = -30; i <= 30; ++i) {
            things.push_back(IsWider(shot) ? Point{half.x * i / 30.5, 0, -depth} : Point{0, half.y * i / 30.5, -depth});
            before += PixelOf(original.world, things.back(), original.target).visible;
            after += PixelOf(shot.world, things.back(), shot.target).visible;
        }
        CHECK(Keeps(original, shot, things) && after == 61);
        const double wider = std::max(Shape(shot.target) / kOriginal, kOriginal / Shape(shot.target));
        CHECK(Near(before, 61 / wider, 2));
    });
}
void Background() {
    for (const double depth : {4000.0, 9000.0, 18000.0}) {
        Layer(depth);
    }
}
void Foreground() {
    for (const double depth : {150.0, 400.0, 1200.0}) {
        Layer(depth);
    }
}
void Parallax() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        const double size = SizeOf(shot.target, original.target);
        for (const double step : {-300.0, 45.0, 700.0}) {
            double nearer = 0;
            for (const double depth : {600.0, 2500.0, 9000.0}) {
                const double moved = PixelOf(shot.world, {-step, 0, -depth}, shot.target).x - PixelOf(shot.world, {0, 0, -depth}, shot.target).x;
                CHECK(Near(moved, -step / depth / Tangent(40) * 540 * size, std::abs(moved) * 0.002 + 0.01));
                CHECK(!nearer || std::abs(moved) < std::abs(nearer)); // what is farther moves less
                nearer = moved;
            }
        }
    });
}
// The camera follows someone from one end of a stage to the other, inside the limits the game works with.
void Exploration() {
    ForEach(Every(), [](WideGame& game, const Shot&, const Shot& shot) {
        constexpr double kStage = 6000, kTop = 1600;
        const double across = game.LimitAcross(40, 2500), up = game.LimitUp(40, 2500);
        const Point half = Half(shot.world, 2500);
        double least = 1e9, most = -1e9;
        for (double person = -kStage; person <= kStage; person += 250) {
            const double camera = std::clamp(person, -(kStage - across), kStage - across);
            least = std::min(least, camera - half.x);
            most = std::max(most, camera + half.x);
            CHECK(PixelOf(shot.world, {std::clamp(person - camera, -half.x * 0.999, half.x * 0.999), 0, -2500}, shot.target).visible);
        }
        CHECK(Near(least, -kStage, 10) && Near(most, kStage, 10)); // to the stage's ends, and nothing behind them
        CHECK(Near(kTop - up + half.y, kTop, 5));
    });
}
void CharactersAtTheEdges() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        const Point edge = Half(original.world, 2500);
        for (const int side : {-1, 1}) {
            const std::vector<Point> person = IsWider(shot) ? Pilot(side * edge.x, 2500) : Pilot(0, 2500, side * edge.y - 75);
            CHECK(!InView(original, person) && !OutOfView(original, person)); // the original cuts them
            CHECK(InView(shot, person) && Keeps(original, shot, person));
        }
    });
}
void ObjectsBeyond() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        for (const double depth : {800.0, 2500.0, 7000.0}) {
            for (const int side : {-1, 1}) {
                const Point centre = Beyond(original, shot, depth, side);
                const std::vector<Point> sign = Circle(centre, depth * 0.012);
                CHECK(Appears(original, shot, sign) && Near(Roundness(shot.world, centre, depth * 0.012, shot.target), 1, 0.004));
            }
            const Point past = Beyond(original, shot, depth, 1, 1.05);
            CHECK(OutOfView(shot, {past}));
        }
    });
}

struct Rect {
    double x, y, width, height; // of the left bottom corner, from the centre
};
// Parts of the interface: where and as large as in the original, whatever the scene does around them.
void Interface(const std::vector<Rect>& parts) {
    ForEach(Every(), [&](WideGame&, const Shot&, const Shot& shot) {
        const double unit = SizeOf(shot.target, kFullHd);
        for (const Rect& part : parts) {
            const Box box = BoxOf(shot.hud, {{part.x, part.y, 0}, {part.x + part.width, part.y + part.height, 0}}, shot.target);
            CHECK(Near(box.width(), part.width * unit, 0.3) && Near(box.height(), part.height * unit, 0.3));
            CHECK(Near(box.left, shot.target.width / 2.0 + part.x * unit, 0.3) && Near(box.bottom, shot.target.height / 2.0 - part.y * unit, 0.3));
            const TsrFrame frame = tsr_original_frame(shot.target.width, shot.target.height);
            CHECK(box.left >= frame.x - 0.5 && box.right <= frame.x + frame.width + 0.5 && box.top >= frame.y - 0.5 &&
                  box.bottom <= frame.y + frame.height + 0.5);
        }
    });
}
// A page without a scene: the interface in the middle, and what lies beside it covered.
void Page(const std::vector<Rect>& parts) {
    Interface(parts);
    ForEach(kSome, [](WideGame& game, const Shot&, const Shot&) {
        CHECK(game.Covers({WideGame::kInterfacePass}));
        CHECK(game.Covers({WideGame::kInterfacePass, 0x20, 0x61}, 1));
    });
}
// A part of the interface over a scene, which stays visible to the edges.
void OverTheScene(const std::vector<Rect>& parts) {
    Interface(parts);
    ForEach(kSome, [](WideGame& game, const Shot&, const Shot&) {
        for (const uint32_t pass : {0x0bu, 0x0cu, 0x12u, 0x1au, 0x1cu, 0x1du}) {
            CHECK(!game.Covers({pass, WideGame::kInterfacePass}) && !game.Covers({pass, WideGame::kInterfacePass}, 1));
        }
    });
}

// Something of the interface beside someone in the scene stays beside them.
void Balloons() {
    ForEach(Every(), [](WideGame& game, const Shot& original, const Shot& shot) {
        for (const double x : {-1500.0, -200.0, 1100.0}) {
            const Point head{x, 80, -2500}, there = MarkedAt(game, head), place{there.x, there.y, 0};
            const Pixel person = PixelOf(shot.world, head, shot.target), balloon = PixelOf(shot.hud, place, shot.target);
            CHECK(Near(balloon.x, person.x, 1.5) && Near(balloon.y, person.y, 1.5));
            const Pixel before = PixelOf(original.hud, place, original.target);
            CHECK(Near(balloon.x - shot.target.width / 2.0, (before.x - 960) * SizeOf(shot.target, kFullHd), 0.5));
        }
    });
}
// What a rectangle of the interface leaves uncovered of the target.
double Uncovered(const Corners& corners, int count, const Shot& shot) {
    std::vector<Point> points;
    for (int i = 0; i < count; ++i) {
        points.push_back({corners.at[size_t(i)][0], corners.at[size_t(i)][1], 0});
    }
    const Box box = BoxOf(shot.hud, points, shot.target);
    return std::max({box.left, box.top, shot.target.width - box.right, shot.target.height - box.bottom, 0.0});
}
constexpr Corners kWholeFill{{{{-960, 540}, {960, -540}}}};
constexpr Corners kWholeGradient{{{{-960, 540}, {960, 540}, {960, -540}, {-960, -540}}}};
void ScriptedEvents() {
    ForEach(Every(), [](WideGame& game, const Shot&, const Shot& shot) {
        const double across = std::max(540 * Shape(shot.target), 960.0), up = std::max(960 / Shape(shot.target), 540.0);
        const Corners bar = game.Fill(WIDE_SITE_FILL, {{{{-960, 540}, {960, 430}}}}, 2); // a film's bar: as wide as the picture
        CHECK(Near(bar.at[0][0], -across, 0.1) && Near(bar.at[1][0], across, 0.1) && Near(bar.at[0][1], up, 0.1) && bar.at[1][1] == 430);
        const Corners below = game.Fill(WIDE_SITE_GRADIENT, {{{{-960, -430}, {960, -430}, {960, -540}, {-960, -540}}}}, 4);
        CHECK(Near(below.at[0][0], -across, 0.1) && Near(below.at[2][0], across, 0.1) && Near(below.at[2][1], -up, 0.1) && below.at[0][1] == -430);
        for (const Corners& part : {Corners{{{{-100, 50}, {100, -50}}}}, Corners{{{{-960, 200}, {-400, -200}}}}, Corners{{{{-300, 540}, {960, -540}}}}}) {
            CHECK(game.Fill(WIDE_SITE_FILL, part, 2).at == part.at); // a panel or a flash in the picture stays
        }
    });
}
void Illustrations() {
    ForEach(kSome, [](WideGame& game, const Shot&, const Shot&) {
        for (const WideSite site : {WIDE_SITE_ART_0, WIDE_SITE_ART_1, WIDE_SITE_ART_2}) {
            if (!game.At(site)) {
                continue;
            }
            CHECK(!game.Covers({0x0b}));
            game.ShowIllustration(site);
            CHECK(game.Covers({0x0b}) && game.Covers({0x0b}, 1)); // the frame it is drawn into and the one before
            CHECK(!game.Covers({0x0b}));
        }
    });
}
void EndOfTheStage() {
    ForEach(Every(), [](WideGame& game, const Shot& original, const Shot& shot) {
        const double across = game.LimitAcross(40, 2500);
        for (const double stage : {2500.0, 4000.0, 9000.0}) {
            const double reach = std::max(stage - across, 0.0), before = std::max(stage - Half(original.world, 2500).x, 0.0);
            CHECK(IsWider(shot) ? reach < before : Near(reach, before, 5)); // a wider picture reaches the end sooner
            CHECK(stage < across || reach + Half(shot.world, 2500).x <= stage * 1.003);
        }
    });
}
void Transitions() {
    ForEach(Every(), [](WideGame& game, const Shot&, const Shot& shot) {
        // Tiles from the left top corner on, each a share of the picture.
        const double left = game.Constant(WIDE_SITE_TILE_LEFT)[0], top = game.Constant(WIDE_SITE_TILE_TOP)[0];
        const double width = game.Constant(WIDE_SITE_TILE_COLUMNS)[0], height = game.Constant(WIDE_SITE_TILE_ROWS)[0];
        const Box tiles = BoxOf(shot.hud, {{left, top, 0}, {left + width, top + height, 0}}, shot.target);
        CHECK(Near(tiles.left, 0, 0.5) && Near(tiles.right, shot.target.width, 0.5) && Near(tiles.top, 0, 0.5) && Near(tiles.bottom, shot.target.height, 0.5));
        const auto low = game.Constant(WIDE_SITE_TILE_LOW), high = game.Constant(WIDE_SITE_TILE_HIGH), texture = game.Constant(WIDE_SITE_TILE_TEXTURE);
        CHECK(low[0] == float(left) && low[1] == float(top) && Near(high[0], left + width, 0.1) && Near(high[1], top + height, 0.1));
        CHECK(Near(texture[0], width, 0.1) && Near(texture[1], height, 0.1));
        for (int cloud = WIDE_SITE_CLOUD_0; cloud <= WIDE_SITE_CLOUD_7; cloud += 4) {
            CHECK(game.Constant(WideSite(cloud))[0] == float(left) && Near(game.Constant(WideSite(cloud + 1))[0], left + width, 0.1));
            CHECK(game.Constant(WideSite(cloud + 2))[0] == float(top) && Near(game.Constant(WideSite(cloud + 3))[0], top + height, 0.1));
        }
        for (int copy = WIDE_SITE_COPY_0; copy <= WIDE_SITE_COPY_4; ++copy) { // the scene before the change
            const About about(wide_site_name(WideSite(copy)));
            CHECK(Uncovered(game.Draw(WideSite(copy), kWholeFill), 2, shot) < 0.5);
            const Corners part = game.Draw(WideSite(copy), {{{{-480, 270}, {480, -270}}}}); // a part of it stays the same part
            const Pixel corner = PixelOf(shot.hud, {part.at[0][0], part.at[0][1], 0}, shot.target);
            CHECK(Near(corner.x, shot.target.width / 4.0, 0.5) && Near(corner.y, shot.target.height / 4.0, 0.5));
        }
    });
}

// ---------------------------------------------------------------- Destruction ---

// The ground of a battlefield, seen from 50 degrees above.
Point Ground(double x, double along) {
    constexpr double kDistance = 4000, kPitch = 50 * std::numbers::pi / 180;
    return {x, along * std::sin(kPitch), -(kDistance + along * std::cos(kPitch))};
}
std::vector<Point> OnGround(double x, double along, double radius) {
    std::vector<Point> points;
    for (int i = 0; i < 90; ++i) {
        const double angle = i * std::numbers::pi / 45;
        points.push_back(Ground(x + radius * std::cos(angle), along + radius * std::sin(angle)));
    }
    return points;
}
// How far to the side the ground is visible at a line of the field.
double GroundEdge(const Shot& shot, double along) { return -Ground(0, along).z / shot.world[0]; }

void Battlefield() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        for (const double along : {-1200.0, 0.0, 1500.0}) {
            std::vector<Point> line;
            for (double x = -2000; x <= 2000; x += 250) {
                line.push_back(Ground(x, along));
            }
            CHECK(Keeps(original, shot, line));
            if (IsWider(shot)) {
                const double before = GroundEdge(original, along), after = GroundEdge(shot, along);
                CHECK(Near(after / before, Shape(shot.target) / kOriginal, 0.005));
                CHECK(Appears(original, shot, {Ground((before + after) / 2, along), Ground(-(before + after) / 2, along)}));
            }
        }
    });
}
void Grid() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        const double size = SizeOf(shot.target, original.target);
        int before = 0, after = 0;
        for (int column = -40; column <= 40; ++column) {
            for (int row = -10; row <= 10; ++row) {
                const Point cross = Ground(column * 150, row * 150), next = Ground((column + 1) * 150, row * 150), above = Ground(column * 150, (row + 1) * 150);
                before += PixelOf(original.world, cross, original.target).visible;
                after += PixelOf(shot.world, cross, shot.target).visible;
                const auto cell = [&](const Shot& in) {
                    const Pixel a = PixelOf(in.world, cross, in.target), b = PixelOf(in.world, next, in.target), c = PixelOf(in.world, above, in.target);
                    return std::pair(std::hypot(b.x - a.x, b.y - a.y), std::hypot(c.x - a.x, c.y - a.y));
                };
                const auto old_cell = cell(original), new_cell = cell(shot);
                if (!Near(new_cell.first, old_cell.first * size, 0.3) || !Near(new_cell.second, old_cell.second * size, 1)) {
                    CHECK(!"a cell of the grid has another size");
                    return;
                }
            }
        }
        CHECK(after > before);
    });
}
void Units(double radius, const std::vector<double>& places) {
    ForEach(Every(), [&](WideGame&, const Shot& original, const Shot& shot) {
        for (const double x : places) {
            const std::vector<Point> unit = OnGround(x, 100, radius);
            CHECK(Keeps(original, shot, unit));
        }
        if (IsWider(shot)) {
            for (const int side : {-1, 1}) {
                const double x = side * (GroundEdge(original, 0) + GroundEdge(shot, 0)) / 2;
                CHECK(Appears(original, shot, OnGround(x, 0, radius)) && Keeps(original, shot, OnGround(x, 0, radius)));
            }
        }
    });
}
void Indicators() {
    InMainGame([](WideGame& game) {
        for (const TsrSize target : kSome) {
            const About about(Named(target));
            REQUIRE(game.Install(target));
            const Shot shot = game.Take(target);
            for (const double x : {-2600.0, -900.0, 0.0, 1300.0, 2700.0}) {
                const Point unit = Ground(x, 300), place = MarkedAt(game, unit);
                const Pixel bar = PixelOf(shot.hud, {place.x, place.y, 0}, target), body = PixelOf(shot.world, unit, target);
                CHECK(Near(bar.x, body.x, 1.5) && Near(bar.y, body.y, 1.5));
                if (body.visible) { // its marker is drawn
                    CHECK(std::abs(place.x) <= 960 + game.MarkerRoom(0, 0)[0] + 1);
                }
            }
        }
    });
}
void Projectiles() {
    ForEach(Targets(std::begin(kWider), std::end(kWider)), [](WideGame&, const Shot& original, const Shot& shot) {
        const double from = GroundEdge(shot, 400) * 0.98;
        double last = 1e9;
        int unseen_before = 0;
        for (int step = 0; step <= 60; ++step) { // a missile that comes in from the side
            const Point at = Ground(from * (1 - step / 60.0), 400);
            const Pixel pixel = PixelOf(shot.world, at, shot.target);
            CHECK(pixel.visible && pixel.x < last);
            unseen_before += !PixelOf(original.world, at, original.target).visible;
            last = pixel.x;
        }
        CHECK(unseen_before >= 10 && Near(last, shot.target.width / 2.0, 0.5));
    });
}
void AttackArea() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        for (const double x : {-1500.0, 0.0, 1200.0}) {
            const Box before = BoxOf(original.world, OnGround(x, 0, 400), original.target), after = BoxOf(shot.world, OnGround(x, 0, 400), shot.target);
            CHECK(Near(after.width() / after.height(), before.width() / before.height(), 0.01));
            CHECK(Near(after.width(), before.width() * SizeOf(shot.target, original.target), 0.5));
        }
        CHECK(Near(Roundness(shot.world, {0, 0, -4000}, 400, shot.target), 1, 0.002) && Near(Roundness(shot.hud, {200, 100, 0}, 150, shot.target), 1, 0.002));
    });
}
void AttackRange() {
    InMainGame([](WideGame& game) {
        const Shot original = OriginalShot(game);
        for (const TsrSize target : kSome) {
            const About about(Named(target));
            REQUIRE(game.Install(target));
            // Of the game's code only the places for the picture change, so distances in the battle stay the game's.
            std::vector<bool> picture(size_t(game.size()));
            for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
                for (uint32_t i = 0; game.At(WideSite(site)) && i < game.Site(WideSite(site)).length; ++i) {
                    picture[game.At(WideSite(site)) + i] = true;
                }
            }
            size_t other = 0;
            for (size_t at = 0; at < game.size(); ++at) {
                other += !picture[at] && game.image()[at] != game.original()[at];
            }
            CHECK(other == 0);
            const Shot shot = game.Take(target);
            const double range = 900, size = SizeOf(target, original.target);
            for (const double x : {-1400.0, 0.0, 500.0}) {
                const auto reach = [&](const Shot& in) {
                    return PixelOf(in.world, Ground(x + range, 0), in.target).x - PixelOf(in.world, Ground(x, 0), in.target).x;
                };
                CHECK(Near(reach(shot), reach(original) * size, 0.5));
            }
        }
    });
}
void Cursor() {
    ForEach(Every(), [](WideGame& game, const Shot&, const Shot& shot) {
        for (const auto& [x, along] : {std::pair{-1800.0, -600.0}, {0.0, 0.0}, {350.0, 900.0}, {1700.0, -200.0}}) {
            const Point aimed = Ground(x, along), at = MarkedAt(game, aimed);
            const Pixel cursor = PixelOf(shot.hud, {at.x, at.y, 0}, shot.target), ground = PixelOf(shot.world, aimed, shot.target);
            CHECK(Near(cursor.x, ground.x, 1.5) && Near(cursor.y, ground.y, 1.5));
        }
    });
}
std::vector<Point> EnemyPlaces() {
    std::vector<Point> places;
    for (int i = 0; i < 24; ++i) {
        places.push_back(Ground(-2300 + i * 733 % 4600, -900 + i * 389 % 1900));
    }
    return places;
}
int NearestTo(Pixel cursor, const Shot& shot, const std::vector<Point>& enemies) {
    int nearest = -1;
    double least = 1e18;
    for (size_t i = 0; i < enemies.size(); ++i) {
        const Pixel at = PixelOf(shot.world, enemies[i], shot.target);
        const double distance = std::hypot(at.x - cursor.x, at.y - cursor.y);
        if (distance < least) {
            least = distance;
            nearest = int(i);
        }
    }
    return nearest;
}
void TargetSelection() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        const std::vector<Point> enemies = EnemyPlaces();
        int same = 0, asked = 0;
        for (double x = -930; x <= 930; x += 62) {
            for (double y = -500; y <= 500; y += 71) {
                ++asked;
                same += NearestTo(PixelOf(original.hud, {x, y, 0}, original.target), original, enemies) ==
                        NearestTo(PixelOf(shot.hud, {x, y, 0}, shot.target), shot, enemies);
            }
        }
        CHECK(asked - same <= asked / 100); // but for places as near to two enemies
    });
}
void CameraMovement() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        for (double camera = -1500; camera <= 1500; camera += 300) {
            std::vector<Point> units;
            for (const double x : {-700.0, 0.0, 650.0}) {
                units.push_back(Ground(x - camera, camera / 5));
            }
            CHECK(Keeps(original, shot, units));
        }
    });
}
void Zoom() {
    for (const double degrees : {18.0, 30.0, 45.0, 60.0}) {
        const About about(std::to_string(int(degrees)) + " degrees");
        ForEach(kSome, [](WideGame&, const Shot& original, const Shot& shot) { CheckNothingWrong(original, shot); }, degrees);
    }
}

// -------------------------------------------------------------------- memory ---

// The game's 4K target is 3840 x 2176 texels with its padding, and OpenGL ES 3 promises textures of 4096.
constexpr double kMemory = 3840.0 * 2176 * 4;
double Padded(int value, int block) { return double((value + block - 1) / block) * block; }
double Bytes(TsrSize target, int per_texel) { return Padded(target.width, 128) * Padded(target.height, 128) * per_texel; }

void TargetSizes() {
    const struct {
        const char* resolution;
        TsrSize display, target;
        bool reduced;
    } cases[] = {{"480p", {2560, 1080}, {1138, 480}, false},  {"480p", {1920, 1200}, {854, 534}, false},   {"720p", {3440, 1440}, {1720, 720}, false},
                 {"native", {3440, 1440}, {2580, 1080}, false}, {"1440p", {3440, 1440}, {3440, 1440}, false}, {"1440p", {3840, 1600}, {3456, 1440}, false},
                 {"1440p", {5120, 1440}, {4096, 1152}, true}, {"1440p", {1280, 1024}, {2560, 2048}, false}, {"1800p", {3440, 1440}, {4090, 1712}, true},
                 {"1800p", {1024, 768}, {3200, 2400}, false}, {"4K", {3440, 1440}, {4090, 1712}, true},     {"4K", {5120, 2160}, {4096, 1728}, true},
                 {"4K", {2560, 1600}, {3584, 2240}, true},    {"4K", {1024, 768}, {3242, 2432}, true},      {"4K", {1280, 1024}, {3200, 2560}, true}};
    for (const auto& test : cases) {
        const About about(std::string(test.resolution) + " on " + Named(test.display));
        const TsrView view = ViewIn(On(AspectOf(test.display), "render_resolution = " + std::string(test.resolution) + "\n"), test.display);
        CHECK(view.target == test.target && (view.reduced != 0) == test.reduced);
        CHECK((view.pro_memory != 0) == (int64_t(test.target.width) * test.target.height > 1920 * 1080));
    }
}
// Every setting on every screen.
void ForEveryTarget(const std::function<void(const TsrView&, TsrSize display, const TsrResolution&)>& run) {
    for (const TsrResolution& resolution : tsr_resolutions) {
        for (const TsrSize display : kScreens) {
            const About about(std::string(resolution.key) + " on " + Named(display));
            run(ViewIn(On(AspectOf(display), "render_resolution = " + std::string(resolution.key) + "\n"), display), display, resolution);
        }
    }
}
void DepthBuffer() {
    ForEveryTarget([](const TsrView& view, TsrSize, const TsrResolution&) {
        CHECK(Bytes(view.target, 4) <= kMemory);                                    // 32 bit depth
        CHECK(Bytes(view.target, 1) <= kMemory / 4 && Bytes(view.target, 8) <= kMemory * 2); // stencil, and 64 bit colour
    });
}
void LargestSide(bool width) {
    ForEveryTarget([&](const TsrView& view, TsrSize, const TsrResolution&) { CHECK((width ? view.target.width : view.target.height) <= 4096); });
    CHECK(tsr_render_target_fits(4096, 1728) && tsr_render_target_fits(2048, 3968));
    CHECK(width ? !tsr_render_target_fits(4098, 2) : !tsr_render_target_fits(2, 4098));
    CHECK(width ? !tsr_render_target_fits(4096, 2178) : !tsr_render_target_fits(2050, 4096));
    CHECK(tsr_render_target_fits(3840, 2160) && tsr_render_target_fits(1920, 1080));
}
void NoOverflow() {
    for (const TsrSize size : {TsrSize{INT_MAX, INT_MAX}, {INT_MAX, 2}, {2, INT_MAX}, {65536, 65536}, {46341, 46341}, {INT_MIN, 1080}}) {
        CHECK(!tsr_render_target_fits(size.width, size.height));
    }
    for (const TsrSize display : {TsrSize{INT_MAX, 1}, {INT_MAX, 1080}, {1 << 30, 1 << 29}, {2000000000, 1250000000}, {1920000000, 540000000}}) {
        const About about(Named(display));
        for (const TsrAspect& aspect : tsr_aspects) {
            for (const TsrResolution& resolution : tsr_resolutions) {
                const TsrView view = ViewIn(On(aspect.key, "render_resolution = " + std::string(resolution.key) + "\n"), display);
                CHECK(view.target.width > 0 && view.target.height > 0 && view.target.width <= 4096 && Bytes(view.target, 4) <= kMemory);
                CHECK(Shape(view.target) <= 32.0 / 9 * 1.002 && Shape(view.target) >= 1.25 * 0.998);
            }
        }
    }
}
void NoRoomForTheHooks() {
    InMainGame([](WideGame& game) {
        for (const size_t room : {size_t(0), size_t(1), wide_view_stub_bytes() / 2, wide_view_stub_bytes() - 1}) {
            char why[100] = "";
            CHECK(!wide_view_install(game.image(), game.size(), game.entry(), game.form.build, 2580, 1080, game.stubs(), room, why, sizeof(why)));
            CHECK(game.Untouched() && Contains(why, "no room"));
        }
        CHECK(game.Install({2580, 1080}));
    });
}
void SmallerInProportion() {
    int reduced = 0;
    ForEveryTarget([&](const TsrView& view, TsrSize display, const TsrResolution& resolution) {
        if (view.kind == TSR_ASPECT_NONE) {
            CHECK(view.target.width == resolution.width && view.target.height == resolution.height);
            return;
        }
        CHECK(Near(Shape(view.target) / std::min(Shape(display), 32.0 / 9), 1, 0.0025)); // smaller, never of another shape
        if (view.reduced) {
            ++reduced;
            const double height = view.target.height + 8, width = height * Shape(display);
            CHECK(width > 4096.5 || Bytes({int(width), int(height)}, 4) > kMemory); // no smaller than it has to be
            CHECK(view.target.height >= 1080);
        } else {
            CHECK(view.kind == TSR_ASPECT_WIDER ? view.target.height == resolution.height : view.target.width == resolution.width);
        }
    });
    CHECK(reduced > 0);
}
void SavesKept() {
    const Ini ini(On("21:9"));
    const fs::path saves = ini.temp.path() / "user" / "savedata" / "CUSA19610";
    Write(saves / "SAVE0" / "data.bin", "made-up save");
    Write(saves / "SAVE0" / "sce_sys" / "icon0.png", "made-up thumbnail");
    const Files before = ReadTree(saves);
    LauncherSettings settings(ini.file);
    for (const char* aspect : {"32:9", "4:3", "16:9"}) {
        settings.Set(kDisplayAspectKey, aspect);
        CHECK(settings.Save());
        const TsrView view = ViewIn(ini, {5120, 1440});
        InMainGame([&](WideGame& game) {
            if (view.kind != TSR_ASPECT_NONE) {
                CHECK(game.Install(view.target));
                game.Take(view.target);
            }
        });
        CHECK(ReadTree(saves) == before);
    }
}

void AllOff() {
    for (const TsrResolution& resolution : tsr_resolutions) {
        for (const char* aspect : {"16:9", "21:9", "32:9", "16:10", "4:3", "5:4"}) { // the shape alone changes the window, not the picture
            const About about(std::string(aspect) + " at " + resolution.key);
            const Ini ini("display_aspect = " + std::string(aspect) + "\nrender_resolution = " + resolution.key + "\n");
            for (const TsrSize screen : kScreens) {
                const TsrView view = ViewIn(ini, screen, screen);
                CHECK(IsOriginal(view, {resolution.width, resolution.height}) && view.pro_memory == resolution.pro_memory && !view.reduced);
            }
        }
    }
    InEveryGame([](WideGame& game) {
        CHECK(game.Untouched());
        const Shot original = OriginalShot(game);
        CHECK(original.hud == InterfaceOf() && Near(original.world[0], CameraOf(kOriginal)[0], 0.001) && Near(original.world[5], CameraOf(kOriginal)[5], 0.001));
        REQUIRE(game.Install({2580, 1080}));
        CHECK(!game.Untouched());
        game.Remove();
        CHECK(game.Untouched());
        const Shot again = game.Take(kFullHd);
        CHECK(again.hud == original.hud && again.world == original.world);
    });
}

// ------------------------------------------------------------- counterproofs ---

// A picture that is wrong in one way has to be found out, for that reason.
void Wrong(const Shot& shot, const std::set<std::string>& expected, const Shot& original = {kFullHd, CameraOf(kOriginal), InterfaceOf()}) {
    const Problems problems = Compare(original, shot);
    const About about(Named(shot.target) + ", found: " + Shown(problems));
    for (const std::string& problem : expected) {
        CHECK(problems.contains(problem));
    }
}
Shot Right(TsrSize target) {
    const double unit_across = std::min(kOriginal / Shape(target), 1.0), unit_down = std::min(Shape(target) / kOriginal, 1.0);
    return {target, Scaled(CameraOf(Shape(target)), unit_down, unit_down), Scaled(InterfaceOf(), unit_across, unit_down)};
}
void RightPicturesPass() {
    for (const TsrSize target : Every()) {
        CheckNothingWrong({kFullHd, CameraOf(kOriginal), InterfaceOf()}, Right(target));
    }
}
void Stretched() {
    RightPicturesPass();
    for (const TsrSize target : Every()) {
        const bool wider = Shape(target) > kOriginal;
        Wrong({target, CameraOf(kOriginal), InterfaceOf()}, {wider ? "width of things" : "height of things", "interface size"});
    }
}
void Zoomed() {
    for (const TsrSize target : Every()) {
        Shot shot = Right(target);
        const double more = std::max(Shape(target) / kOriginal, kOriginal / Shape(target)); // fills the screen by coming nearer
        shot.world = Scaled(shot.world, more, more);
        Wrong(shot, {"width of things", "height of things", "cut off"});
    }
}
void CutOff() {
    for (const TsrSize target : kWider) {
        Shot shot = Right(target);
        shot.world = Scaled(CameraOf(kOriginal), 1, Shape(target) / kOriginal); // round circles, but no more scene
        const Problems problems = Compare({kFullHd, CameraOf(kOriginal), InterfaceOf()}, shot);
        CHECK(problems.contains("cut off") && problems.contains("nothing more at the sides"));
        CHECK(Near(Roundness(shot.world, {0, 0, -2500}, 60, target), 1, 0.002));
    }
}
void FilledSides() {
    for (const TsrSize target : kWider) {
        Shot shot = Right(target);
        shot.drawn_across = 2500 * Tangent(40) * kOriginal; // the scene ends where it did; something else is beside it
        Wrong(shot, {"empty edges", "nothing more at the sides"});
    }
}
void LargerCanvasOnly() {
    InMainGame([](WideGame& game) {
        const Shot original = OriginalShot(game);
        for (const TsrSize target : kWider) { // the target grows and the projections do not know
            const Shot shot{target, game.Set(WideGame::kWorldPass, game.Camera(kFullHd), target), game.Set(WideGame::kInterfacePass, InterfaceOf(), target)};
            Wrong(shot, {"width of things", "nothing more at the sides", "interface size"}, original);
        }
    });
}
std::vector<uint8_t> Original(const WideGame& game, WideSite site) {
    const auto from = game.original().begin() + std::ptrdiff_t(game.At(site));
    return {from, from + game.Site(site).length};
}
void OriginalCulling() {
    ForEach(Targets(std::begin(kWider), std::end(kWider)), [](WideGame& game, const Shot& original, const Shot& shot) {
        CheckNothingWrong(original, shot);
        game.Change(game.At(WIDE_SITE_LIMIT_SHAPE), Original(game, WIDE_SITE_LIMIT_SHAPE)); // everything but the camera's limits
        Wrong(game.Take(shot.target), {"empty edges"}, original);
    });
}
void DeformedInterface() {
    ForEach(Every(), [](WideGame& game, const Shot& original, const Shot& shot) {
        game.Change(game.At(WIDE_SITE_PROJECTION), Original(game, WIDE_SITE_PROJECTION)); // everything but the projections
        const Shot wrong = game.Take(shot.target);
        Wrong(wrong, {"interface size"}, original);
        CHECK(!Near(Roundness(wrong.hud, {0, 0, 0}, 50, wrong.target), 1, 0.05));
    });
}
void DeformedCharacter() {
    ForEach(Every(), [](WideGame&, const Shot& original, const Shot& shot) {
        Shot wrong = shot;
        wrong.world = CameraOf(kOriginal);
        CHECK(Keeps(original, shot, Pilot(700, 2500)) && !Keeps(original, wrong, Pilot(700, 2500)));
        Wrong(wrong, {IsWider(shot) ? "width of things" : "height of things"}, original);
    });
}
void WrongConversion() {
    ForEach(Every(), [](WideGame&, const Shot&, const Shot& shot) {
        const Point place{1400, 800, -2500};
        const Pixel object = PixelOf(shot.world, place, shot.target);
        const double across = 960 / (2500 * Tangent(40) * Shape(shot.target)), down = 540 / (2500 * Tangent(40)); // from the target's shape
        const Pixel wrong = PixelOf(shot.hud, {place.x * across, place.y * down, 0}, shot.target), right = PixelOf(shot.hud, InterfacePlace(place), shot.target);
        CHECK(std::hypot(right.x - object.x, right.y - object.y) < 2 && std::hypot(wrong.x - object.x, wrong.y - object.y) > 20);
    });
}
void CursorElsewhere() {
    ForEach(Every(), [](WideGame&, const Shot&, const Shot& shot) {
        const std::vector<Point> enemies = EnemyPlaces();
        double farthest = 0;
        for (size_t i = 0; i < enemies.size(); ++i) {
            const Point aimed = InterfacePlace(enemies[i]);
            CHECK(NearestTo(PixelOf(shot.hud, aimed, shot.target), shot, enemies) == int(i));
            const Pixel cursor = PixelOf(InterfaceOf(), aimed, shot.target), enemy = PixelOf(shot.world, enemies[i], shot.target); // stretched
            farthest = std::max(farthest, std::hypot(cursor.x - enemy.x, cursor.y - enemy.y));
        }
        CHECK(farthest > 20);
    });
}
void Ellipse() {
    for (const TsrSize target : Every()) {
        const double stretched = Roundness(CameraOf(kOriginal), {0, 0, -2500}, 60, target), right = Roundness(Right(target).world, {0, 0, -2500}, 60, target);
        CHECK(Near(stretched, Shape(target) / kOriginal, 0.01) && Near(right, 1, 0.002) && !Near(stretched, 1, 0.05));
    }
}
void FadeWithGaps() {
    ForEach(Every(), [](WideGame& game, const Shot&, const Shot& shot) {
        CHECK(Uncovered(kWholeFill, 2, shot) > 50 && Uncovered(kWholeGradient, 4, shot) > 50); // the game's own rectangle
        CHECK(Uncovered(game.Fill(WIDE_SITE_FILL, kWholeFill, 2), 2, shot) < 0.5);
        CHECK(Uncovered(game.Fill(WIDE_SITE_GRADIENT, kWholeGradient, 4), 4, shot) < 0.5);
    });
}
void OverTheLimit() {
    for (const TsrSize size : {TsrSize{5160, 2160}, {5120, 2160}, {5120, 1440}, {7680, 2160}, {3840, 2400}, {3840, 2880}, {4300, 1800}}) {
        const About about(Named(size));
        CHECK(!tsr_render_target_fits(size.width, size.height));
        CHECK(size.width > 4096 || Bytes(size, 4) > kMemory);
    }
    ForEveryTarget([](const TsrView& view, TsrSize, const TsrResolution&) { CHECK(tsr_render_target_fits(view.target.width, view.target.height)); });
}
void Overflowing() {
    const TsrSize wraps{65536, 65536}; // 32 bits of texels are 0
    CHECK(uint32_t(wraps.width) * uint32_t(wraps.height) == 0 && !tsr_render_target_fits(wraps.width, wraps.height));
    NoOverflow();
}
void OldSettingTurnsNothingOn() {
    for (const TsrSize screen : kScreens) {
        CHECK(IsOriginal(ViewIn("aspect_ratio = 21:9\n", screen, screen)) && IsOriginal(ViewIn(std::string("aspect_ratio = 21:9\n") + kBothOn, screen, screen)));
    }
    CHECK(ViewIn(On("21:9"), {3440, 1440}).kind == TSR_ASPECT_WIDER); // the new one does
}
void NotTheNominalShape() {
    const TsrView view = ViewIn(On("21:9"), {3440, 1440});
    CHECK(view.shape == (TsrSize{3440, 1440}) && view.target == (TsrSize{2580, 1080}));
    CHECK(!(view.target == (TsrSize{2560, 1080})) && !(view.target == (TsrSize{2520, 1080}))); // 64:27 and 21:9
    CHECK(ViewIn(On("21:9"), {3840, 1600}).target == (TsrSize{2592, 1080}) && ViewIn(On("21:9"), {5120, 2160}).target == (TsrSize{2560, 1080}));
    // At the nominal shape a 3440 x 1440 screen would show things wider than they are.
    const double wrong = Roundness(CameraOf(64.0 / 27), {0, 0, -2500}, 60, {3440, 1440}), right = Roundness(CameraOf(Shape({2580, 1080})), {0, 0, -2500}, 60, {3440, 1440});
    CHECK(!Near(wrong, 1, 0.005) && Near(right, 1, 0.001));
}
void ProjectionNotRun() {
    ForEach(kSome, [](WideGame& game, const Shot& original, const Shot& shot) {
        const int before = game.runs;
        game.Take(shot.target);
        CHECK(game.runs >= before + 2);
        Shot nothing = shot;
        nothing.world = nothing.hud = Matrix{}; // what is there when no code ran
        Wrong(nothing, {"width of things", "height of things", "cut off", "interface size"}, original);
        nothing.world = original.world;
        nothing.hud = original.hud;
        CHECK(!Compare(original, nothing).empty());
    });
}
void NoRealImage() {
    const TempFolder temp;
    CHECK(BootOf("CUSA19610-1.02", temp.path()).empty());
    {
        const Environment named("TSR_TEST_IMAGES", Utf8(temp.path()));
        CHECK(ImagesDemanded() && BootOf("CUSA19610-1.02").empty()); // demanded and missing is a failure (MissingImages)
    }
    for (const std::string& broken : {std::string(4096, 'x'), std::string(kBootImageMagic) + std::string(200, '\0')}) {
        Write(temp.path() / "CUSA19610-1.02" / "boot.bin", broken);
        const std::string boot = BootOf("CUSA19610-1.02", temp.path());
        CHECK(boot.size() == broken.size() && !OpenGuest(boot).value_or(Guest{}).size);
    }
    size_t here = 0;
    for (const WideForm& form : kWideForms) {
        here += GameOf(form, true) != nullptr;
    }
    std::printf("executables whose real code ran: %zu of %zu\n", here, std::size(kWideForms));
    MissingImages(std::size(kWideForms) - here, std::size(kWideForms));
}

// ------------------------------------------------- the original, byte by byte ---

void OriginalUntouched() {
    InEveryGame([](WideGame& game) {
        CHECK(game.Changed().empty());
        const Shot original = OriginalShot(game);
        for (const TsrSize screen : kScreens) {
            const About about(Named(screen));
            const TsrView view = ViewIn("", screen);
            CHECK(IsOriginal(view)); // so the loader installs nothing
            const Shot shot = game.Take(view.target);
            CHECK(shot.world == original.world && shot.hud == original.hud && game.Untouched() && game.Changed().empty());
        }
        for (const double degrees : {25.0, 60.0}) { // measuring leaves nothing behind
            game.Take(kFullHd, degrees);
            game.LimitUp(degrees, 2500);
            game.MarkerRoom(40, 25);
            game.Draw(WIDE_SITE_COPY_0, kWholeFill);
            CHECK(game.Untouched() && game.Changed().empty());
        }
        REQUIRE(game.Install({2580, 1080}));
        const std::vector<Span> changed = game.Changed();
        CHECK(!changed.empty() && std::ranges::all_of(changed, [&](const Span& span) { return std::string_view(game.ChangedBy(span.from)) == "the port's hooks"; }));
        game.Remove();
        CHECK(game.Untouched() && game.Changed().empty());
    });
}
bool Within(const std::vector<Span>& spans, uint32_t at) {
    return std::ranges::any_of(spans, [&](const Span& span) { return at >= span.from && at < span.to; });
}
void OriginalStartingData() {
    InEveryGame([](WideGame& game) {
        const std::string boot = BootOf(game.form.build);
        const auto* const stored = reinterpret_cast<const uint8_t*>(boot.data() + (boot.size() - game.size()));
        const auto as_stored = [&](std::vector<uint8_t> image) { // without what the start of the game accounts for
            for (const auto& [from, to] : game.Prepared()) {
                std::copy(stored + from, stored + to, image.begin() + from);
            }
            return Differences(stored, image.data(), image.size());
        };
        CHECK(std::memcmp(stored, game.original().data(), game.original().size()) != 0 && as_stored(game.original()).empty());
        std::vector<Span> code;
        for (const Span& span : game.Prepared()) {
            if (std::string_view(game.SectionOf(span.from)) == "code") {
                code.push_back(span);
            }
        }
        CHECK(code.size() == 1 && code[0].to - code[0].from == 11); // the function that says where the engine is
        for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
            CHECK(!game.At(WideSite(site)) || !Within(code, game.At(WideSite(site))));
        }
        game.Take(kFullHd);
        CHECK(game.Untouched());
        std::vector<uint8_t> wrong(game.original()); // the counterproof: a byte that nothing accounts for
        const uint32_t at = game.At(WIDE_SITE_PROJECTION);
        wrong[at] ^= 1;
        CHECK(as_stored(wrong) == (std::vector<Span>{{at, at + 1}}));
    }, Only::kReal);
}
using SizePlaces = std::span<const TsrResolutionSite>;
using HookPlaces = std::array<WideSiteFound, WIDE_SITE_COUNT>;
bool ForPro(const TsrResolutionSite& site) { return site.value == 3840 || site.value == 2160; }
// The size the game's code gives its picture: each pair of places has one number for the PS4 and one for the PS4 Pro.
TsrSize SizeInTheCode(Guest& guest, SizePlaces places, bool pro) {
    std::set<uint32_t> widths, heights;
    for (const TsrResolutionSite& site : places) {
        if (ForPro(site) == pro) {
            uint32_t value;
            std::memcpy(&value, guest.image() + site.offset + site.opcode_length, 4);
            (site.height ? heights : widths).insert(value);
        }
    }
    return widths.size() == 1 && heights.size() == 1 ? TsrSize{int(*widths.begin()), int(*heights.begin())} : TsrSize{};
}
// Empty when `after` is the image before with this size written into the places for it and nothing else, or with nothing written.
std::string OtherThan(std::optional<TsrSize> written, const Guest& before, const Guest& after, SizePlaces sizes, const HookPlaces& hooks) {
    std::vector<uint8_t> expected = before.bytes;
    for (const TsrResolutionSite& site : sizes) {
        if (written) {
            const uint32_t value = uint32_t(site.height ? written->height : written->width);
            std::memcpy(&expected[site.offset + site.opcode_length], &value, 4);
        }
    }
    const std::vector<Span> others = Differences(expected.data(), after.bytes.data(), before.size);
    if (others.empty()) {
        return "";
    }
    const auto [from, to] = others.front();
    const auto inside = [at = from](uint32_t start, uint32_t length) { return at >= start && at - start < length; };
    const char* const by = std::ranges::any_of(sizes, [&](const TsrResolutionSite& site) { return inside(site.offset, site.opcode_length + 4u); }) ? "Render Resolution"
                           : std::ranges::any_of(hooks, [&](const WideSiteFound& site) { return inside(site.offset, site.length); })              ? "the camera's hooks"
                                                                                                                                             : "something unknown";
    return Text("%zu places are not as expected, the first at 0x%x, of %s: expected ", others.size(), from, by) + HexOf(&expected[from], to - from) +
           ", received " + HexOf(&after.bytes[from], to - from);
}
// A real image as the loader leaves it for a settings file.
struct Started {
    Started(const Guest& before, const GameBuild& build, const std::string& settings, TsrSize display) : guest(before) {
        const Ini ini(settings);
        requested = &tsr_resolutions[tsr_render_resolution(ini.path().c_str(), "")];
        view = ViewIn(ini, display);
        const TsrResolution size{"", "", view.target.width, view.target.height, view.pro_memory};
        const SizePlaces places = build.resolution_sites;
        char why[200] = "";
        if (view.kind != TSR_ASPECT_NONE) {
            hooked = wide_view_install(guest.image(), guest.size, guest.entry, CodeBuildKey(build).c_str(), size.width, size.height, guest.stubs(), kStubRoom, why,
                                       sizeof(why)) == 1;
        }
        if (hooked || (view.kind == TSR_ASPECT_NONE && requested != &tsr_resolutions[0])) {
            sized = tsr_apply_resolution(guest.image(), guest.size, places.data(), places.size(), &size, why, sizeof(why)) == 1;
        }
        error = why;
    }
    ~Started() { wide_view_remove(guest.image()); }
    Started(const Started&) = delete;
    Started& operator=(const Started&) = delete;

    Guest guest;
    const TsrResolution* requested;
    TsrView view;
    bool hooked = false, sized = false;
    std::string error;
};
struct RealBuild {
    const GameBuild& build;
    const Guest& original;
    HookPlaces hooks{};

    std::string Told(Started& started, std::optional<TsrSize> written) const {
        const std::vector<Span> changed = Differences(original.bytes.data(), started.guest.bytes.data(), original.size);
        size_t bytes = 0;
        for (const Span& span : changed) {
            bytes += span.to - span.from;
        }
        const TsrSize effective = SizeInTheCode(started.guest, build.resolution_sites, started.view.pro_memory != 0);
        const std::string problem = OtherThan(written, original, started.guest, build.resolution_sites, hooks);
        return std::string("build ") + build.label + ", requested " + started.requested->key + " (" + Named({started.requested->width, started.requested->height}) +
               "), selected " + Named(started.view.target) + ", in the code " + Named(effective) + (started.view.pro_memory ? ", PS4 Pro path" : "") +
               "\nsize patch: expected " + (written ? Named(*written) : "none") + ", " + (started.sized ? "written" : "not written") + "; camera hooks " +
               (started.hooked ? "installed" : "not installed") + (started.error.empty() ? "" : "; " + started.error) + "\n" + std::to_string(bytes) +
               " bytes changed" + (problem.empty() ? "" : "; " + problem) + "\n";
    }
    bool HooksUntouched(const Guest& guest) const {
        return std::ranges::all_of(hooks, [&](const WideSiteFound& place) {
            return !std::memcmp(&guest.bytes[place.offset], &original.bytes[place.offset], place.length);
        });
    }
};
void ForEachRealBuild(const std::function<void(RealBuild& real)>& run) {
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(BuildKey(build));
        const std::optional<Guest> guest = OpenGuest(BootOf(BuildKey(build)));
        if (!guest) {
            ++missing;
            continue;
        }
        RealBuild real{build, *guest};
        REQUIRE(wide_view_locate(guest->bytes.data(), guest->size, CodeBuildKey(build).c_str(), real.hooks.data(), nullptr, 0) == WIDE_VIEW_FOUND);
        run(real);
    }
    MissingImages(missing, SupportedBuilds().size());
}
void ResolutionAlone() {
    for (const TsrResolution& resolution : tsr_resolutions) {
        const std::string line = "render_resolution = " + std::string(resolution.key) + "\n";
        for (const std::string& settings : {line, line + "display_aspect = 32:9\n", line + "display_aspect = 21:9\n", line + On("16:9")}) {
            const About about(settings);
            const TsrView view = ViewIn(settings, {3440, 1440});
            CHECK(IsOriginal(view, {resolution.width, resolution.height}) && view.pro_memory == resolution.pro_memory);
        }
    }
    ForEachRealBuild([](RealBuild& real) {
        for (const TsrResolution& resolution : tsr_resolutions) {
            const bool native = std::string_view(resolution.key) == "native";
            const TsrSize size{resolution.width, resolution.height};
            const std::optional<TsrSize> written = native ? std::nullopt : std::optional(size);
            Started started(real.original, real.build, "render_resolution = " + std::string(resolution.key) + "\n", {3440, 1440});
            const About about(resolution.key, [&] { return real.Told(started, written); });
            CHECK(started.requested == &resolution && started.error.empty());
            CHECK(started.sized == !native);
            CHECK(OtherThan(written, real.original, started.guest, real.build.resolution_sites, real.hooks).empty());
            CHECK(SizeInTheCode(started.guest, real.build.resolution_sites, resolution.pro_memory != 0) == size);
            CHECK(!started.hooked);
            CHECK(real.HooksUntouched(started.guest));
        }
    });
}
// Native leaves the choice between 1080p and 4K in the game's code; the same size written there would take it away.
void NativeIsNoPatch() {
    const std::string loader = ReadWhole(SourceFolder() / "src" / "loader.c");
    CHECK(Contains(loader, "} else if (render_resolution!=&tsr_resolutions[0]) {") && std::string_view(tsr_resolutions[0].key) == "native");
    ForEachRealBuild([](RealBuild& real) {
        const SizePlaces places = real.build.resolution_sites;
        Started native(real.original, real.build, "", {1920, 1080});
        {
            const About about("Native", [&] { return real.Told(native, std::nullopt); });
            CHECK(native.requested == &tsr_resolutions[0] && !native.view.pro_memory && !native.sized && !native.hooked);
            CHECK(OtherThan(std::nullopt, real.original, native.guest, places, real.hooks).empty());
            CHECK(SizeInTheCode(native.guest, places, false) == kFullHd);
            CHECK(SizeInTheCode(native.guest, places, true) == (TsrSize{3840, 2160}));
        }
        Started& forced = native;
        char error[200] = "";
        forced.sized = tsr_apply_resolution(forced.guest.image(), forced.guest.size, places.data(), places.size(), &tsr_resolutions[0], error, sizeof(error)) == 1;
        const About about("1080p written", [&] { return real.Told(forced, kFullHd); });
        REQUIRE(forced.sized);
        CHECK(OtherThan(kFullHd, real.original, forced.guest, places, real.hooks).empty());
        CHECK(Contains(OtherThan(std::nullopt, real.original, forced.guest, places, real.hooks), "of Render Resolution"));
        CHECK(SizeInTheCode(forced.guest, places, false) == kFullHd && SizeInTheCode(forced.guest, places, true) == kFullHd);
        for (const TsrResolutionSite& site : places) {
            CHECK((std::memcmp(&forced.guest.bytes[site.offset], &real.original.bytes[site.offset], site.opcode_length + 4u) != 0) == ForPro(site));
        }
    });
}
void NativeWithTheTrueModes() {
    const struct {
        TsrSize display, target;
        TsrAspectKind kind;
    } cases[] = {{{3440, 1440}, {2580, 1080}, TSR_ASPECT_WIDER}, {{1920, 1200}, {1920, 1200}, TSR_ASPECT_TALLER}};
    ForEachRealBuild([&](RealBuild& real) {
        const SizePlaces places = real.build.resolution_sites;
        for (const auto& [display, target, kind] : cases) {
            Started started(real.original, real.build, On(AspectOf(display)), display);
            const About about(kind == TSR_ASPECT_WIDER ? "True Ultrawide" : "True Aspect Ratio", [&, size = target] { return real.Told(started, size); });
            CHECK(started.requested == &tsr_resolutions[0] && started.view.kind == kind && started.view.target == target);
            CHECK(started.hooked && started.sized && started.error.empty() && !real.HooksUntouched(started.guest));
            CHECK(SizeInTheCode(started.guest, places, started.view.pro_memory != 0) == target);
            const std::vector<uint8_t> hooked = started.guest.bytes;
            wide_view_remove(started.guest.image());
            CHECK(real.HooksUntouched(started.guest));
            CHECK(OtherThan(target, real.original, started.guest, places, real.hooks).empty()); // the size is all that is left
            for (const WideSiteFound& place : real.hooks) {
                std::memcpy(&started.guest.bytes[place.offset], &hooked[place.offset], place.length);
            }
            CHECK(started.guest.bytes == hooked); // and the hooks were nowhere else
        }
    });
}
void OtherThanTheSize() {
    ForEachRealBuild([](RealBuild& real) {
        const SizePlaces places = real.build.resolution_sites;
        constexpr TsrSize kSmall{1280, 720};
        Started started(real.original, real.build, "render_resolution = 720p\n", {1920, 1080});
        const About about("720p", [&] { return real.Told(started, kSmall); });
        const auto problem = [&] { return OtherThan(kSmall, real.original, started.guest, places, real.hooks); };
        REQUIRE(problem().empty());
        const auto found = [&](uint32_t at, const char* by) {
            const uint8_t before = started.guest.bytes[at];
            started.guest.bytes[at] ^= 1;
            CHECK(problem() == Text("1 places are not as expected, the first at 0x%x, of %s: expected %02x, received %02x", at, by, unsigned(before), unsigned(before ^ 1)));
            started.guest.bytes[at] = before;
            CHECK(problem().empty());
        };
        const TsrResolutionSite& first = places.front();
        found(first.offset, "Render Resolution");     // the instruction
        found(first.offset + 1, "Render Resolution"); // its number
        found(first.offset - 1, "something unknown");
        found(uint32_t(started.guest.size - 1), "something unknown");
        found(real.hooks[WIDE_SITE_PROJECTION].offset, "the camera's hooks");
        std::memcpy(&started.guest.bytes[first.offset + first.opcode_length], &first.value, 4); // one place left out
        CHECK(Contains(problem(), "of Render Resolution"));
    });
}
void OneByte() {
    InEveryGame([](WideGame& game) {
        CHECK(game.Untouched() && game.Changed().empty());
        const uint32_t hook = game.At(WIDE_SITE_LIMIT_FOV), last = uint32_t(game.size() - 1);
        for (const uint32_t at : {0u, hook, hook + 5, game.form.camera, 4095u, 4096u, last / 2, last}) {
            const uint8_t before = game.image()[at];
            game.image()[at] ^= 0x01;
            CHECK(!game.Untouched() && game.Changed() == (std::vector<Span>{{at, at + 1}}) && std::string_view(game.ChangedBy(at)) == "something unknown");
            const std::string state = game.State();
            CHECK(Contains(state, Text("0x%x, 1 bytes of %s, by something unknown: %02x is now %02x", at, game.SectionOf(at), unsigned(before), unsigned(before ^ 1))));
            CHECK(Contains(state, std::string("build ") + game.form.build) && Contains(state, game.real ? "real image" : "synthetic image"));
            game.image()[at] = before;
            CHECK(game.Untouched() && game.Changed().empty());
        }
        game.Change(hook + 5, {uint8_t(game.image()[hook + 5] ^ 0xff)});
        CHECK(!game.Untouched() && std::string_view(game.ChangedBy(hook + 5)) == "the test");
        game.Remove();
        CHECK(game.Untouched());
    });
}
// What the hooks do in an image and what comes out of it, as numbers.
std::vector<double> Measured(WideGame& game, TsrSize target) {
    REQUIRE(target == kFullHd || game.Install(target));
    const Shot shot = game.Take(target);
    std::vector<double> numbers{shot.drawn_across, game.LimitUp(40, 2500)};
    numbers.insert(numbers.end(), shot.world.begin(), shot.world.end());
    numbers.insert(numbers.end(), shot.hud.begin(), shot.hud.end());
    for (int site = WIDE_SITE_FIRST_CONSTANT; site < WIDE_SITE_COUNT; ++site) {
        if (game.At(WideSite(site))) {
            numbers.push_back(game.Constant(WideSite(site))[0]);
        }
    }
    if (!(target == kFullHd)) {
        const Corners filled = game.Fill(WIDE_SITE_FILL, kWholeFill, 2), drawn = game.Draw(WIDE_SITE_COPY_0, kWholeFill);
        for (const Corners& corners : {filled, drawn}) {
            numbers.insert(numbers.end(), {corners.at[0][0], corners.at[0][1], corners.at[1][0], corners.at[1][1]});
        }
        const std::array<float, 2> room = game.MarkerRoom(40, 25);
        numbers.insert(numbers.end(), {room[0], room[1], double(game.Covers({WideGame::kInterfacePass})), double(game.Covers({game.form.first_world_pass}))});
    }
    game.Remove();
    return numbers;
}
void MadeUpAgainstReal() {
    size_t missing = 0;
    for (const WideForm& form : kWideForms) {
        const About about(form.build);
        WideGame& made_up = *GameOf(form, false);
        WideGame* const real = GameOf(form, true);
        if (!real) {
            ++missing;
            continue;
        }
        for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
            const About place(wide_site_name(WideSite(site)));
            const WideSnippet code = WideCode(form.build, WideSite(site));
            CHECK(made_up.At(WideSite(site)) == real->At(WideSite(site)) && made_up.Site(WideSite(site)).length == real->Site(WideSite(site)).length);
            size_t other = 0;
            for (size_t i = 0; i < code.bytes.size(); ++i) {
                const size_t at = made_up.At(WideSite(site)) - code.site + i;
                other += code.exact[i] && made_up.original()[at] != real->original()[at];
            }
            CHECK(other == 0);
        }
        for (const TsrSize target : {kFullHd, TsrSize{2580, 1080}, {3840, 1080}, {1920, 1440}}) {
            const About picture(Named(target));
            const std::vector<double> expected = Measured(*real, target), received = Measured(made_up, target);
            REQUIRE(expected.size() == received.size());
            for (size_t i = 0; i < expected.size(); ++i) {
                CHECK(Near(received[i], expected[i], 0.0005 + std::abs(expected[i]) * 0.0005));
            }
        }
        CHECK(made_up.Untouched() && real->Untouched());
    }
    MissingImages(missing, std::size(kWideForms));
}

// ------------------------------------------------- the game's two conversions ---

void ConversionAroundTheHooks() {
    InEveryGame([](WideGame& game) {
        const auto places = [&](TsrSize target) {
            game.Take(target);
            std::vector<Point> at;
            for (int which = 0; which < kConversions; ++which) {
                for (const Point& place : kPlaces) {
                    at.push_back(game.ToInterface(place, which));
                }
            }
            return at;
        };
        const auto same = [](const std::vector<Point>& a, const std::vector<Point>& b, double tolerance) {
            return std::ranges::equal(a, b, [&](const Point& one, const Point& other) { return Near(one.x, other.x, tolerance) && Near(one.y, other.y, tolerance); });
        };
        const std::vector<Point> before = places(kFullHd);
        for (const TsrSize target : Every()) {
            const About about(Named(target));
            REQUIRE(game.Install(target));
            CHECK(same(places(target), before, 1.5)); // the interface has its own units, whatever the shape
            game.Change(game.At(WIDE_SITE_PROJECTION), Original(game, WIDE_SITE_PROJECTION));
            CHECK(!same(places(target), before, 1.5)); // and gets them from the hook
            game.Remove();
            CHECK(same(places(kFullHd), before, 0) && game.Untouched());
        }
    }, Only::kReal);
}
void RoundTripAtTheEdges() {
    InEveryGame([](WideGame& game) {
        const Shot original = OriginalShot(game);
        Targets targets = Every();
        targets.insert(targets.begin(), kFullHd);
        for (const TsrSize target : targets) {
            const About about(Named(target));
            REQUIRE(target == kFullHd || game.Install(target));
            const Shot shot = game.Take(target);
            for (const double depth : {700.0, 2500.0, 9000.0}) {
                const Point edge = Half(shot.world, depth);
                for (const double x : {-0.98, -0.8, 0.1, 0.8, 0.98}) { // the outer ones are outside a 16:9 picture
                    for (const double y : {-0.98, 0.3, 0.98}) {
                        const Point place{edge.x * x, edge.y * y, -depth};
                        for (int which = 0; which < kConversions; ++which) {
                            const Point there = game.ToInterface(place, which);
                            const Pixel shown = PixelOf(shot.hud, {there.x, there.y, 0}, target), object = PixelOf(shot.world, place, target);
                            CHECK(object.visible && Near(shown.x, object.x, 0.05) && Near(shown.y, object.y, 0.05));
                            if (which == 0 && depth > 1000) {
                                continue;
                            }
                            const Point back = game.ToScene(there, which);
                            CHECK(Near(back.x, place.x, 0.2) && Near(back.y, place.y, 0.2) && Near(back.z, place.z, 0.2));
                        }
                    }
                }
            }
            CHECK(target == kFullHd || Appears(original, shot, {Beyond(original, shot, 2500, 1, 0.9)}));
        }
    }, Only::kReal);
}

constexpr auto kNone = TSR_ASPECT_NONE;
constexpr auto kWide = TSR_ASPECT_WIDER;
constexpr auto kTall = TSR_ASPECT_TALLER;

constexpr Scenario kScenarios[] = {
    {1, "no settings file", NoSettings},
    {2, "settings from before", OldSettings},
    {3, "invalid settings", InvalidSettings},
    {4, "16:9 Original by default", OriginalByDefault},
    {5, "the screen's own shape, by the chosen aspect ratio", RealShapes},
    {6, "persistence", Persistence},
    {7, "Reset to defaults", ResetToDefaults},
    {8, "start without the launcher", WithoutLauncher},
    {9, "a setting changes", ChangedSettings},
    {10, "safe fallback", SafeFallback},
    {11, "1280x720 [game code]", [] { Screen({1280, 720}, "16:9", kNone, kFullHd); }},
    {12, "1920x1080 [game code]", [] { Screen({1920, 1080}, "16:9", kNone, kFullHd); }},
    {13, "2560x1440 [game code]", [] { Screen({2560, 1440}, "16:9", kNone, kFullHd); }},
    {14, "3840x2160 [game code]", [] { Screen({3840, 2160}, "16:9", kNone, kFullHd); }},
    {15, "1280x800 [game code]", [] { Screen({1280, 800}, "16:10", kTall, {1920, 1200}); }},
    {16, "1920x1200 [game code]", [] { Screen({1920, 1200}, "16:10", kTall, {1920, 1200}); }},
    {17, "2560x1600 [game code]", [] { Screen({2560, 1600}, "16:10", kTall, {1920, 1200}); }},
    {18, "2560x1080 [game code]", [] { Screen({2560, 1080}, "21:9", kWide, {2560, 1080}); }},
    {19, "3440x1440 [game code]", [] { Screen({3440, 1440}, "21:9", kWide, {2580, 1080}); }},
    {20, "3840x1600 [game code]", [] { Screen({3840, 1600}, "21:9", kWide, {2592, 1080}); }},
    {21, "5120x2160 [game code]", [] { Screen({5120, 2160}, "21:9", kWide, {2560, 1080}); }},
    {22, "3840x1080 [game code]", [] { Screen({3840, 1080}, "32:9", kWide, {3840, 1080}); }},
    {23, "5120x1440 [game code]", [] { Screen({5120, 1440}, "32:9", kWide, {3840, 1080}); }},
    {24, "7680x2160 [game code]", [] { Screen({7680, 2160}, "32:9", kWide, {3840, 1080}); }},
    {25, "1024x768 [game code]", [] { Screen({1024, 768}, "4:3", kTall, {1920, 1440}); }},
    {26, "1280x960 [game code]", [] { Screen({1280, 960}, "4:3", kTall, {1920, 1440}); }},
    {27, "1280x1024 [game code]", [] { Screen({1280, 1024}, "5:4", kTall, {1920, 1536}); }},
    {28, "odd sizes [mathematics]", OddSizes},
    {29, "invalid sizes", InvalidSizes},
    {30, "a monitor of another shape [game code]", UnlistedShape},
    {31, "centre [game code]", CentreKept},
    {32, "horizontal scale [game code]", [] { Scale(true); }},
    {33, "vertical scale [game code]", [] { Scale(false); }},
    {34, "circle [game code]", RoundCircle},
    {35, "square [game code]", SquareSquare},
    {36, "a character's proportions [game code]", CharacterProportions},
    {37, "more scene at the sides [game code]", MoreAcross},
    {38, "more scene above and below [game code]", MoreDown},
    {39, "nothing cut off [game code]", NothingCutOff},
    {40, "no zoom [game code]", NoZoom},
    {41, "the interface's projection [game code]", InterfaceProjection},
    {42, "perspective [game code]", Perspective},
    {43, "from the world to the screen [real image]", WorldToScreen},
    {44, "from the screen to the world [real image]", ScreenToWorld},
    {45, "there and back [real image]", RoundTrip},
    {46, "the size scissors come from [real image]", PictureSizeInTheCode},
    {47, "viewports [game code]", Viewports},
    {48, "culling on the left [game code]", [] { Culling(-1); }},
    {49, "culling on the right [game code]", [] { Culling(1); }},
    {50, "camera limits [game code]", CameraLimits},
    {51, "Remembrance: characters [game code]", Characters},
    {52, "Remembrance: backgrounds [game code]", Background},
    {53, "Remembrance: foreground [game code]", Foreground},
    {54, "Remembrance: parallax [game code]", Parallax},
    {55, "Remembrance: walking through a stage [game code]", Exploration},
    {56, "Remembrance: characters at the edges [game code]", CharactersAtTheEdges},
    {57, "Remembrance: objects beyond the original picture [game code]", ObjectsBeyond},
    {58, "Remembrance: dialogue [game code]", [] { OverTheScene({{-700, -500, 1400, 230}, {-690, -300, 300, 40}}); }},
    {59, "Remembrance: Thought Cloud [game code]", [] { OverTheScene({{-940, -520, 1880, 1040}, {-420, 60, 240, 90}, {380, -210, 260, 80}}); }},
    {60, "Remembrance: choices [game code]", [] { OverTheScene({{-300, 40, 600, 70}, {-300, -50, 600, 70}, {-300, -140, 600, 70}}); }},
    {61, "Remembrance: balloons [game code]", Balloons},
    {62, "Remembrance: scripted events [game code]", ScriptedEvents},
    {63, "Remembrance: illustrations [game code]", Illustrations},
    {64, "Remembrance: the end of a stage [game code]", EndOfTheStage},
    {65, "Remembrance: scene changes [game code]", Transitions},
    {66, "Destruction: battlefield [game code]", Battlefield},
    {67, "Destruction: grid [game code]", Grid},
    {68, "Destruction: Sentinels [game code]", [] { Units(90, {-1300, 0, 800}); }},
    {69, "Destruction: enemies [game code]", [] { Units(35, {-1700, -500, 60, 1500}); }},
    {70, "Destruction: indicators [game code]", Indicators},
    {71, "Destruction: projectiles [game code]", Projectiles},
    {72, "Destruction: area of an attack [game code]", AttackArea},
    {73, "Destruction: range [game code]", AttackRange},
    {74, "Destruction: cursor [game code]", Cursor},
    {75, "Destruction: choosing targets [game code]", TargetSelection},
    {76, "Destruction: camera movement [game code]", CameraMovement},
    {77, "Destruction: zoom [game code]", Zoom},
    {78, "Destruction: the terminal [game code]", [] { Units(140, {0}); OverTheScene({{-200, 420, 400, 60}}); }},
    {79, "Destruction: HUD [game code]", [] { OverTheScene({{-950, 380, 420, 150}, {560, -530, 390, 200}, {-950, -530, 700, 120}}); }},
    {80, "Destruction: results [game code]", [] { Page({{-800, -450, 1600, 900}, {-760, 300, 500, 80}}); }},
    {81, "Analysis: Mystery Files [game code]", [] { Page({{-900, -480, 500, 960}, {-360, -480, 1260, 960}}); }},
    {82, "Analysis: Event Archive [game code]", [] { Page({{-920, -420, 1840, 840}, {-900, 440, 300, 60}}); }},
    {83, "Analysis: lists [game code]", [] { Page({{-900, 320, 480, 44}, {-900, 270, 480, 44}, {-900, -460, 480, 44}}); }},
    {84, "Analysis: texts [game code]", [] { Page({{-340, -440, 1180, 820}, {-340, 420, 700, 34}}); }},
    {85, "Analysis: portraits [game code]", [] { Page({{-880, -500, 520, 1000}, {400, 100, 128, 128}}); }},
    {86, "Analysis: pictures [game code]", [] { Page({{-640, -360, 1280, 720}, {-960, -540, 1920, 1080}}); }},
    {87, "Analysis: maps [game code]", [] { Page({{-960, -540, 1920, 1080}, {-20, -20, 40, 40}}); }},
    {88, "main menu [game code]", [] { Page({{-250, -400, 500, 60}, {-250, -330, 500, 60}, {-960, -540, 1920, 1080}}); }},
    {89, "title screen [game code]", [] { Page({{-960, -540, 1920, 1080}, {-430, 0, 860, 300}}); }},
    {90, "Exit Game row [game code]", [] { Page({{-200, -470, 400, 50}}); }},
    {91, "character selection [game code]", [] { Page({{-950, -300, 140, 600}, {810, -300, 140, 600}}); }},
    {92, "Save [game code]", [] { Page({{-860, -480, 1100, 960}, {300, 40, 560, 315}}); }},
    {93, "Load [game code]", [] { Page({{-860, -480, 1100, 960}, {300, 40, 560, 315}, {300, -300, 560, 200}}); }},
    {94, "tutorials [game code]", [] { OverTheScene({{-600, -350, 1200, 700}}); }},
    {95, "subtitles [game code]", [] { OverTheScene({{-800, -510, 1600, 60}}); }},
    {131, "sizes of the render target [mathematics]", TargetSizes},
    {132, "depth buffer [mathematics]", DepthBuffer},
    {136, "largest width [mathematics]", [] { LargestSide(true); }},
    {137, "largest height [mathematics]", [] { LargestSide(false); }},
    {138, "no overflow [mathematics]", NoOverflow},
    {139, "not enough memory for the hooks", NoRoomForTheHooks},
    {140, "smaller in proportion [mathematics]", SmallerInProportion},
    {145, "saves untouched", SavesKept},
    {175, "all off is the original game [game code]", AllOff},
    {176, "counterproof: only stretched", Stretched},
    {177, "counterproof: zoomed", Zoomed},
    {178, "counterproof: cut off above and below", CutOff},
    {179, "counterproof: sides filled with something else", FilledSides},
    {180, "counterproof: larger canvas, original projection [game code]", LargerCanvasOnly},
    {181, "counterproof: original limits of the camera [game code]", OriginalCulling},
    {182, "counterproof: deformed interface [game code]", DeformedInterface},
    {183, "counterproof: deformed character", DeformedCharacter},
    {184, "counterproof: wrong conversion", WrongConversion},
    {185, "counterproof: cursor beside its target", CursorElsewhere},
    {186, "counterproof: circle drawn as an ellipse", Ellipse},
    {187, "counterproof: fade with gaps [game code]", FadeWithGaps},
    {190, "counterproof: render target over the limit", OverTheLimit},
    {191, "counterproof: overflow", Overflowing},
    {197, "counterproof: an old setting turns nothing on", OldSettingTurnsNothingOn},
    {198, "counterproof: 3440x1440 is not 64:27", NotTheNominalShape},
    {199, "counterproof: no pass without running the projection", ProjectionNotRun},
    {200, "counterproof: no pass without a real image", NoRealImage},
    {201, "the original changes no byte [game code]", OriginalUntouched},
    {202, "the original with its starting data [real image]", OriginalStartingData},
    {203, "Render Resolution alone [real image]", ResolutionAlone},
    {204, "counterproof: one changed byte is found [game code]", OneByte},
    {205, "the made-up images against the real ones [real image]", MadeUpAgainstReal},
    {209, "conversion before, with and after the hooks [real image]", ConversionAroundTheHooks},
    {210, "there and back at the new edges [real image]", RoundTripAtTheEdges},
    {226, "Native writes no size [real image]", NativeIsNoPatch},
    {227, "Native with the True modes [real image]", NativeWithTheTrueModes},
    {228, "counterproof: a byte that is not the size [real image]", OtherThanTheSize},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("ultrawide", argc, argv); }
