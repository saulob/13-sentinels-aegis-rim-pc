// True Ultrawide and True Aspect Ratio scene by scene, as the game's own drawing code and the port's hooks lay them out. What
// is drawn here is a simulation of layers with known places: it shows what each kind of layer does, not how a scene of the
// game looks. The real boot images, sprite files and layouts are used where they are here.
#include "ultrawide_scene_rules.h"

#include "announced.h"
#include "sprite_file.h"
#include "guest_card.h"
#include "title_art.h"
#include "video_core/renderer_opengl/gl_post_plan.h"

#include <limits>
#include <thread>

#include "isa_emulate.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using namespace scene;

namespace {

using Results = std::array<Problems, std::size(kRules)>;
struct Asked {
    std::string where;
    Results problems;
};

Asked Ask(WideGame& game, const Shot& original, TsrSize target) {
    Asked asked{std::string(game.form.build) + (game.real ? ", real image, " : ", made-up image, ") + Named(target), {}};
    if (!game.Install(target)) {
        asked.problems.fill({std::string("not installed: ") + game.why});
        return asked;
    }
    for (size_t rule = 0; rule < std::size(kRules); ++rule) {
        try {
            asked.problems[rule] = kRules[rule].check(game, original, target);
        } catch (const std::exception& error) {
            asked.problems[rule] = {std::string("stopped: ") + error.what()};
        }
    }
    game.Remove();
    return asked;
}

// Every executable's code in every picture that is not 16:9, once for all the scenarios.
const std::vector<Asked>& Everything() {
    static const std::vector<Asked> all = [] {
        std::vector<Asked> results;
        for (const WideForm& form : kWideForms) {
            WideGame game(form);
            const Shot original = OriginalShot(game);
            for (const TsrSize target : kPictures) {
                if (IsWide(target) || IsTall(target)) {
                    results.push_back(Ask(game, original, target));
                }
            }
        }
        return results;
    }();
    return all;
}
void Expect(const std::string& where, const Problems& problems) {
    const About about(where + ", wrong: " + Shown(problems));
    CHECK(problems.empty());
}
void RuleHolds(std::string_view name) {
    const auto* const rule = std::ranges::find_if(kRules, [&](const Rule& each) { return each.name == name; });
    REQUIRE(rule != std::end(kRules) && Everything().size() == 10 * std::size(kWideForms));
    for (const Asked& asked : Everything()) {
        Expect(asked.where, asked.problems[size_t(rule - kRules)]);
    }
}

void Original169() {
    for (const WideForm& form : kWideForms) {
        WideGame game(form);
        Expect(form.build, OriginalRule(game));
    }
}

// ---------------------------------------------------------------- the nine builds ---

// What the port reads of a render pass, from the render thread's own function. What it reads of a layer's command is not
// looked up here: the game's instructions make and read each command of a real image (WideGame::Queue).
void LayoutInCode(const WideGame& game) {
    const std::vector<uint8_t>& code = game.original();
    const WideLayout& layout = *wide_view_layout(game.form.build);
    const auto number = [&](size_t at) {
        uint32_t value;
        std::memcpy(&value, &code[at], 4);
        return value;
    };
    const auto behind = [&](size_t from, size_t length, std::initializer_list<uint8_t> bytes) -> size_t {
        const auto end = code.begin() + std::ptrdiff_t(from + length), found = std::search(code.begin() + std::ptrdiff_t(from), end, bytes.begin(), bytes.end());
        fixture::Require(found != end, __LINE__, "the instructions that tell the layout of a pass");
        return size_t(found - code.begin()) + bytes.size();
    };
    const size_t record = game.At(WIDE_SITE_PASSES);
    CHECK(number(behind(record - 0x40, 0x40, {0x4d, 0x8b, uint8_t(game.form.later ? 0xb4 : 0xbc), 0x24})) == 0x540); // the list, tested before
    std::set<uint32_t> numbers;
    for (size_t at = record; at < record + 0x170; ++at) {
        numbers.insert(number(at));
    }
    for (const uint32_t each : {layout.pass_size, layout.frame_index, layout.frame_size, layout.frame + layout.queue, layout.frame + layout.queue + 8}) {
        CHECK(numbers.contains(each));
    }
}
// Each hook is where the game goes, its stub says what it does, and the code around it goes on as before.
void Hooks(WideGame& game) {
    if (game.real) { // the hooks, and the places that read a constant
        const CallGraph graph = GraphOf(game);
        for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
            const uint32_t at = game.At(WideSite(site));
            if (!at) continue;
            const About about(wide_site_name(WideSite(site)));
            Expect(wide_site_name(WideSite(site)), LiveRule(graph, at));
            // None of what a hook moves into its stub is an instruction the older processors' workarounds rewrite or emulate.
            const uint8_t* const moved = game.original().data() + at;
            const size_t length = game.Site(WideSite(site)).length;
            CHECK(length > 0);
            for (size_t i = 0; i < length; ++i) {
                CHECK(!isa_emulated_set(moved + i, length - i));
                const bool counts_zeros = i + 3 < length && moved[i] == 0xf3 &&
                    ((moved[i + 1] == 0x0f && moved[i + 2] == 0xbd) || ((moved[i + 1] & 0xf0) == 0x40 && moved[i + 2] == 0x0f && moved[i + 3] == 0xbd));
                CHECK(!counts_zeros);
            }
        }
    }
    for (int times = 0; times < 2; ++times) {
        REQUIRE(game.Install({3414, 1440}));
        Expect("stubs", StubRule(game));
    }
    game.Remove();
    Expect("registers", TransparentRule(game, {3414, 1440}));
}
// A place that is not as expected, or a build that is not known: nothing is written.
void Refusals(const WideGame& game) {
    std::vector<uint8_t> copy = game.original();
    copy.resize(size_t(game.size()) + wide_view_stub_bytes(), 0xaa);
    char why[200] = "";
    const auto install = [&](const char* as) {
        return wide_view_install(copy.data(), game.size(), game.entry(), as, 3416, 1440, copy.data() + game.size(), wide_view_stub_bytes(), why, sizeof(why));
    };
    for (const char* unknown : {"CUSA18093-1.02", "CUSA99999-1.00", ""}) {
        const std::vector<uint8_t> before = copy;
        CHECK(install(unknown) == 0 && copy == before && *why);
    }
    copy[game.At(WIDE_SITE_LAYER)] ^= 1;
    const std::vector<uint8_t> before = copy;
    CHECK(install(game.form.build) == 0 && copy == before && *why);
}
// The diagnosis of an unknown build looks for every place too.
void Surveyed(const WideGame& game) {
    CodeSurvey survey;
    wide_view_survey(game.original().data(), game.size(), &survey);
    std::set<std::string> groups, points;
    for (size_t i = 0; i < survey.check_count; ++i) {
        groups.insert(survey.checks[i].name);
        CHECK(survey.checks[i].found == survey.checks[i].expected);
    }
    for (size_t i = 0; i < survey.point_count; ++i) {
        points.insert(survey.points[i].name);
    }
    CHECK(survey.validated && !*survey.problem && survey.range_count == size_t(wide_view_site_count(game.form.build)));
    CHECK(groups.contains("sprite layers") && groups.contains("transitions") && points.size() == WIDE_SITE_COUNT + size_t(kConversions));
}
void NineBuilds() {
    CHECK(SupportedBuilds().size() == 9);
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build), boot = BootOf(key);
        const WideForm& form = WideFormOf(CodeBuildKey(build));
        const About about(key + (boot.empty() ? ", made-up image" : ", real image"));
        missing += boot.empty();
        WideGame game(form, boot.empty() ? nullptr : &boot);
        Refusals(game);
        Surveyed(game);
        for (const TsrSize target : {TsrSize{3416, 1440}, {5120, 1440}, {1920, 1200}}) {
            Expect(Named(target), PlacesRule(game, target));
        }
        if (game.real) {
            LayoutInCode(game);
        }
        Hooks(game);
    }
    MissingImages(missing, SupportedBuilds().size());
}
void RulesInRealCode() {
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build), boot = BootOf(key);
        if (boot.empty()) {
            ++missing;
            continue;
        }
        WideGame game(WideFormOf(CodeBuildKey(build)), &boot);
        const Shot original = OriginalShot(game);
        for (const TsrSize target : {TsrSize{3416, 1440}, {5120, 1440}, {1920, 1200}}) {
            const Asked asked = Ask(game, original, target);
            for (size_t rule = 0; rule < std::size(kRules); ++rule) {
                Expect(key + ", " + Named(target) + ", " + kRules[rule].name, asked.problems[rule]);
            }
        }
        Expect(key + ", 16:9", OriginalRule(game));
    }
    MissingImages(missing, SupportedBuilds().size());
}

// The file is made for 960 x 540; the game shows it twice as large. No record the game has moves; a wider picture gets
// copies of the painting beside it.
void RealTitle() {
    WithSprites("GUI/title.mbs", [](WideGame& game, const SpriteFile& sprites) {
        title_art_reset(); // the layout of the build before is gone
        card::Recycle();
        card::Connect();
        Expect("title tables", sprites.Tables());
        for (const TsrSize target : {TsrSize{3414, 1440}, {3440, 1440}, {5120, 1440}, {1920, 1200}}) {
            const About about(Named(target));
            REQUIRE(game.Install(target));
            game.Take(target);
            const auto queue = [&](const SpriteFile::Shown& shown) {
                return game.Queue(sprites.file(), sprites.Around(shown.element), shown.matrix, shown.opacity);
            };
            size_t art = 0, texts = 0;
            Problems problems;
            for (const SpriteFile::Shown& shown : sprites.Layers("title_0", 2, ~size_t(0))) {
                const Matrix queued = queue(shown);
                const SpriteFile::Content content = sprites.ContentOf(shown.element);
                if (content.all && content.plain == content.all) {
                    const bool covers = Whole(SpriteFile::Extent(shown.element, shown.matrix), 956, 536);
                    if (!Same(queued, shown.matrix) != covers || (covers && !Whole(SpriteFile::Extent(shown.element, queued), Across(target) - 0.5, Up(target) - 0.5))) {
                        problems.insert(shown.part + ": veil");
                    }
                    continue;
                }
                texts += content.textures == std::set<int>{4};
                art += content.textures.contains(0) || content.textures.contains(2) || content.textures.contains(3);
                AskKept(problems, queued, shown.matrix);
            }
            Expect("layers", problems);
            CHECK(art > 1000 && texts > 100);
            for (const char* part : {"title_01", "title_02"}) { // the screen that waits, and its menu
                const About screen(part);
                Begin(game, false);
                size_t painted = 0;
                for (const SpriteFile::Shown& shown : sprites.Layers(part, 2, 1)) {
                    const std::array<double, 4> one = SpriteFile::Extent(shown.element, queue(shown));
                    if (sprites.ContentOf(shown.element).textures.contains(0) && Whole(one, 956, 536)) {
                        ++painted;
                        CHECK(!Whole(one, 966, 546)); // at its own size: the painting ends where 16:9 does
                    }
                }
                Problems sides;
                const double kept = End(game, false);
                if (!IsWide(target)) AskCovered(sides, kept, target);
                else if (kept != 0 || wide_view_compositions().now != WIDE_TITLE) sides.insert("title not continued");
                Expect("sides", sides);
                CHECK(painted > 0);
            }
            Begin(game, false); // the white flash of the start reaches the edges, and only it uncovers them
            for (const SpriteFile::Shown& shown : sprites.Layers("title_00", 2, 1)) {
                queue(shown);
            }
            CHECK(End(game, false) == 0);
            game.Remove();
        }
    });
}
// Of the battle's interface only the frame around the city spans the picture; every other part stays.
void RealBattle() {
    WithSprites("GUI/BattleInterface.mbs", [](WideGame& game, const SpriteFile& sprites) {
        Expect("battle tables", sprites.Tables());
        const TsrSize target{3416, 1440};
        REQUIRE(game.Install(target));
        game.Take(target);
        Begin(game, true);
        size_t frames = 0, others = 0;
        Problems problems;
        size_t bands = 0;
        for (const SpriteFile::Shown& shown : sprites.Layers("", 1, 2)) {
            const Matrix queued = game.Queue(sprites.file(), sprites.Around(shown.element), shown.matrix);
            const std::array<double, 4> before = SpriteFile::Extent(shown.element, shown.matrix), after = SpriteFile::Extent(shown.element, queued);
            if (shown.part == "BLACK_FRAME") {
                ++frames;
                if (sprites.ContentOf(shown.element).plain != sprites.ContentOf(shown.element).all) problems.insert("the frame is not flat");
                if (!Whole(before, 959, 539) || !Whole(after, Across(target) - 1, 539) || !Near(after[3], before[3], 0.5)) problems.insert("the frame does not reach the edges");
            } else if (before[0] <= -956 && before[2] >= 956 && before[1] > -536 && sprites.ContentOf(shown.element).plain == sprites.ContentOf(shown.element).all && sprites.ContentOf(shown.element).all) {
                ++bands; // the dark band behind the help text
                if (shown.part != "HELP_FRAME" && shown.part != "HELP_FRAME_END") problems.insert(shown.part + " is a band too");
                if (after[0] > 1 - Across(target) || after[2] < Across(target) - 1 || !Near(after[1], before[1], 0.5) || !Near(after[3], before[3], 0.5)) problems.insert("the band ends inside the picture");
            } else if (!Whole(before, 956, 536) || sprites.ContentOf(shown.element).plain != sprites.ContentOf(shown.element).all) {
                ++others;
                if (!Same(queued, shown.matrix)) problems.insert(shown.part + " changed");
            }
        }
        Expect("layers", problems);
        CHECK(frames > 0 && bands > 0 && others > 100);
        CHECK(End(game, true) == 0);
    });
}

// ------------------------------------------------------- effects made by the game's code ---

struct Effects {
    std::array<float, 8> settings{}; // answers, in turn
    size_t asked = 0;
    bool most = false;
    std::array<Pixel, 8> made{}; // the replacements run on the guest's stack and allocate nothing
    size_t count = 0;
    std::array<float, 2> place{};
};
Effects effects;
GUEST_HOOK_ABI float SettingOf(uint32_t) { return effects.settings[effects.asked++ % effects.settings.size()]; }
GUEST_HOOK_ABI float AnyBetween(float least, float most) {
    return effects.most ? most : least;
}
GUEST_HOOK_ABI void MadeParticle(void*, uint32_t, float x, float y) { effects.made[effects.count++ % effects.made.size()] = {x, y}; }
GUEST_HOOK_ABI void PlaceOnScreen(float* out) { std::memcpy(out, effects.place.data(), sizeof(effects.place)); }
GUEST_HOOK_ABI float One(void*) { return 1; }

template <typename Function> void Replace(WideGame& game, uint32_t function, Function* with) {
    std::vector<uint8_t> jump{0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
    const uint64_t host = reinterpret_cast<uint64_t>(with);
    std::memcpy(&jump[2], &host, 8);
    game.Change(function, jump);
}
uint32_t CalledAt(WideGame& game, uint32_t from, uint32_t into) {
    fixture::Require(game.Image()[from + into] == 0xe8, __LINE__, "the effect's code has its call there");
    return RelativeTarget(game.Image(), from + into + 5);
}

// The corners the game's own function sends particles to: one wave of two, first at the least and then at the most.
Problems ParticleProblems(WideGame& game, TsrSize target) {
    const uint32_t site = game.At(WIDE_SITE_CLOUD_4), function = site - (game.form.later ? 0xaa : 0x6a);
    fixture::Require(!std::memcmp(game.Image() + function, "\x55\x48\x89\xe5", 4), __LINE__, "the function of the particles begins there");
    Replace(game, CalledAt(game, site, uint32_t(-5)), SettingOf);
    Replace(game, CalledAt(game, function, 0x25), SettingOf); // Japan 1.00 and Asia read their second setting apart
    Replace(game, CalledAt(game, site, 0x10), AnyBetween);
    Replace(game, CalledAt(game, site, 0x3e), MadeParticle);
    Problems problems;
    for (const bool most : {false, true}) {
        effects = {};
        effects.settings.fill(1); // how many, waves, steps
        effects.settings[0] = 2;
        effects.most = most;
        game.Call(function, WideGame::Registers());
        if (effects.count != 2) problems.insert("another number of particles");
        for (const Pixel& at : {effects.made[0], effects.made[1]}) {
            const double side = most ? 1 : -1;
            if (!Near(at.x, side * Across(target), 0.5)) problems.insert("particles stop inside the picture");
            if (!Near(at.y, side * Up(target), 0.5)) problems.insert("another height");
        }
    }
    return problems;
}
// Tiles of a transition by the game's own code: how many it lays out, and where the centre may be.
Problems TileProblems(WideGame& game, TsrSize target) {
    const uint32_t site = game.At(WIDE_SITE_TILE_ROWS), getter = CalledAt(game, site, 0x20);
    static std::array<uint8_t, 0x700> person;
    person.fill(0);
    Replace(game, CalledAt(game, site, uint32_t(-5)), SettingOf);
    Replace(game, CalledAt(game, site, 0x45), One);
    Replace(game, CalledAt(game, site, 0x75), PlaceOnScreen);
    Problems problems;
    for (const float size : {60.0f, 97.0f, 240.0f}) {
        for (const float side : {-1.0f, 0.25f, 1.0f}) {
            effects = {};
            effects.settings.fill(size);
            effects.place = {side * 5000, side * 5000};
            if (side == 0.25f) effects.place = {float(Across(target)) - 20, 30};
            std::vector<uint8_t> give{0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xc3};
            const uint64_t address = reinterpret_cast<uint64_t>(person.data());
            std::memcpy(&give[2], &address, 8);
            game.Change(getter, give);
            alignas(16) std::array<uint8_t, 0x200> frame{};
            GuestState state = WideGame::Registers();
            uint8_t* const base = frame.data() + 0x180;
            state.rbp = reinterpret_cast<uint64_t>(base);
            std::memcpy(state.xmm[0], &size, 4);
            game.RunUntil(site, game.At(WIDE_SITE_TILE_LEFT), state);
            int32_t rows, columns;
            std::array<float, 2> centre;
            float top;
            std::memcpy(&rows, base - 0x50, 4);
            std::memcpy(&columns, base - 0x74, 4);
            std::memcpy(&top, base - 0x4c, 4);
            std::memcpy(centre.data(), base - 0xa0, 8);
            const double left = game.Constant(WIDE_SITE_TILE_LEFT)[0];
            if (!Near(left, -Across(target), 0.1) || left + double(columns) * size < Across(target) - 0.1) problems.insert("no tiles at the sides");
            if (!Near(top, -Up(target), 0.1) || top + double(rows) * size < Up(target) - 0.1) problems.insert("no tiles above or below");
            if (left + double(columns - 1) * size > Across(target) + 0.1 || top + double(rows - 1) * size > Up(target) + 0.1) problems.insert("tiles past the picture");
            const std::array<double, 2> wanted = side == 0.25f ? std::array{Across(target) - 20, 30.0} : std::array{side * Across(target), side * Up(target)};
            if (!Near(centre[0], wanted[0], 0.5) || !Near(centre[1], wanted[1], 0.5)) problems.insert("the centre is held inside 16:9");
        }
    }
    return problems;
}
void InEveryRealImage(const std::function<void(WideGame& game)>& run) {
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string boot = BootOf(BuildKey(build));
        const About about(BuildKey(build));
        if (boot.empty()) {
            ++missing;
            continue;
        }
        WideGame game(WideFormOf(CodeBuildKey(build)), &boot);
        run(game);
    }
    MissingImages(missing, SupportedBuilds().size());
}
void EffectsInCode(Problems (*ask)(WideGame&, TsrSize)) {
    InEveryRealImage([&](WideGame& game) {
        for (const TsrSize target : {TsrSize{3416, 1440}, {5120, 1440}, {1920, 1200}}) {
            const About about(Named(target));
            REQUIRE(game.Install(target));
            Expect("effect", ask(game, target));
            game.Remove();
        }
        Expect("16:9", ask(game, kFullHd)); // the original code, with the same questions
        game.Remove();
        CHECK(game.Untouched());
    });
}
// The same functions with the game's own numbers do not reach the sides: both checks see it.
void EffectsUnpatched() {
    InEveryRealImage([](WideGame& game) {
        CHECK(ParticleProblems(game, {3416, 1440}).contains("particles stop inside the picture"));
        game.Remove();
        const Problems tiles = TileProblems(game, {3416, 1440});
        CHECK(tiles.contains("no tiles at the sides") && tiles.contains("the centre is held inside 16:9"));
        game.Remove();
    });
}

// Everything of the Remembrance's own effects: no painted piece is changed, every flat one that spans the picture or lights it
// from a side reaches the new edge there, and the black panel of a scene change leaves nothing of the scene beside it.
void RealSceneChanges() {
    WithSprites("GUI/ADVEffect.mbs", [](WideGame& game, const SpriteFile& sprites) {
        Expect("effect tables", sprites.Tables());
        for (const TsrSize target : {TsrSize{3440, 1440}, {5120, 1440}}) {
            const About about(Named(target));
            REQUIRE(game.Install(target));
            game.Take(target);
            size_t painted = 0, lights = 0, films = 0, black = 0, open = 0;
            Problems problems;
            for (const SpriteFile::Shown& shown : sprites.Layers("", 1, 8)) {
                const SpriteFile::Content content = sprites.ContentOf(shown.element);
                if (!content.all) continue;
                const bool panel = shown.part.starts_with("SIDE_");
                if (panel) Begin(game, true);
                const Matrix queued = game.Queue(sprites.file(), sprites.Around(shown.element), shown.matrix, shown.opacity, kHud, shown.shade);
                const std::array<double, 4> before = SpriteFile::Extent(shown.element, shown.matrix), after = SpriteFile::Extent(shown.element, queued);
                if (panel) {
                    const double kept = End(game, true);
                    if (!Same(queued, shown.matrix)) problems.insert(shown.part + ": changed");
                    if (before[0] < -1000) {
                        ++black;
                        if (std::abs(kept - kOriginal) > 0.001) problems.insert("the scene is seen beside the panel");
                    } else {
                        ++open;
                        if (kept != 0) problems.insert("covered before the panel is there");
                    }
                    continue;
                }
                if (content.plain != content.all) {
                    ++painted;
                    if (!Same(queued, shown.matrix)) problems.insert(shown.part + ": a painted piece changed");
                    continue;
                }
                const bool left = before[0] <= -956, right = before[2] >= 956, high = before[1] <= -536 && before[3] >= 536;
                const bool light = shown.part.ends_with("_LIGHT");
                if (left && right) {
                    ++films;
                    if (after[0] > 1 - Across(target) || after[2] < Across(target) - 1) problems.insert(shown.part + ": ends inside the picture");
                } else if (light && high && (left || right)) {
                    ++lights;
                    if (left ? after[0] > 1 - Across(target) || !Near(after[2], before[2], 0.5) : after[2] < Across(target) - 1 || !Near(after[0], before[0], 0.5)) {
                        problems.insert(shown.part + ": a hard edge in the scene");
                    }
                } else if (!Same(queued, shown.matrix)) {
                    problems.insert(shown.part + ": a small piece changed");
                }
                if (!Near(after[1], before[1], 0.5) || !Near(after[3], before[3], 0.5)) problems.insert(shown.part + ": another height");
            }
            Expect("effects", problems);
            CHECK(painted > 50 && films > 20 && lights >= 10 && black == 2 && open == 2);
            game.Remove();
        }
    });
}

// ---------------------------------------------------------------------- the crash ---

// Session 083: CUSA19610 1.00 at 3414x1440, the first layer of the title in the first frame after the start.
void FirstTitleLayer() {
    size_t missing = 0;
    for (const WideForm& form : kWideForms) {
        for (const bool real : {false, true}) {
            const std::string boot = real ? BootOf(form.build) : "";
            if (real && boot.empty()) {
                ++missing;
                continue;
            }
            const About about(std::string(form.build) + (real ? ", real image" : ", made-up image"));
            WideGame game(form, real ? &boot : nullptr);
            const TsrSize target{3414, 1440};
            REQUIRE(game.Install(target));
            game.Take(target);
            const SpriteLayer art{.sprites = {{0}, {2}}, .part = "title_01"};
            for (int times = 0; times < 2; ++times) {
                CHECK(Same(game.Queue(art), art.matrix));
            }
        }
    }
    MissingImages(missing, std::size(kWideForms));
}
// The game queues layers on several threads while its render thread takes up frames.
void ManyThreads() {
    constexpr int kThreads = 8, kTimes = 20000;
    WideGame& game = *GameOf(kWideForms[0], false);
    REQUIRE(game.Install({3414, 1440}));
    game.Take({3414, 1440});
    game.Covers({WideGame::kInterfacePass});
    const SpriteLayer art{.sprites = {{0, true}}};
    const Matrix wanted = game.Queue(art);
    CHECK(!Same(wanted, art.matrix));
    std::array<uint64_t, 0x560 / 8> recorder{};
    recorder[0x540 / 8] = reinterpret_cast<uint64_t>(game.PassList());
    std::atomic<int> wrong = 0, queueing = kThreads;
    wide_view_set_cover_handler([](float) {});
    std::vector<std::thread> threads;
    for (int i = 0; i < kThreads; ++i) {
        threads.emplace_back([&] {
            std::array<uint64_t, 0x300 / 8> command{};
            std::array<uint64_t, 0x200 / 8> resource{};
            for (int times = 0; times < kTimes; ++times) {
                game.Fabricate(command, resource, art);
                GuestRegs regs{};
                regs.r12 = reinterpret_cast<uint64_t>(command.data());
                regs.rcx = reinterpret_cast<uint64_t>(game.PassAt(WideGame::kInterfacePass));
                wide_layer_hook(&regs);
                wrong += std::memcmp(&command[2], wanted.data(), sizeof(wanted)) != 0;
            }
            --queueing;
        });
    }
    threads.emplace_back([&] {
        while (queueing) {
            GuestRegs regs{};
            regs.r12 = reinterpret_cast<uint64_t>(recorder.data());
            wide_passes_hook(&regs);
        }
    });
    for (std::thread& thread : threads) {
        thread.join();
    }
    game.Remove();
    CHECK(wrong == 0);
}

// -------------------------------------------------------- renderers and a session ---

// The functions both presenters and the overlay take the places from; no renderer draws here.
void Renderers() {
    std::vector<TsrSize> windows{{1280, 720},  {1518, 640},  {1920, 810},  {1920, 1080}, {2560, 1080}, {2560, 1440}, {3414, 1440},
                                 {3416, 1440}, {3440, 1440}, {3840, 2160}, {5120, 1440}, {1280, 800},  {1920, 1200}, {1024, 768}};
    for (int width = 640; width <= 5120; width += 97) {
        for (int height = 360; height <= 2160; height += 71) windows.push_back({width, height});
    }
    for (const TsrSize target : kPictures) {
        if (!IsWide(target) && !IsTall(target)) continue;
        const float shape = float(target.width) / float(target.height);
        for (const TsrSize window : windows) {
            const About about(Named(target) + " in a window of " + Named(window));
            const TsrPicture::Area gl = TsrPicture::Fit(target.width, target.height, window.width, window.height);
            const TsrPicture::Area frame = TsrPicture::Frame(shape, window.width, window.height);
            const TsrPicture::Area vulkan = TsrPicture::Blit(frame.width, frame.height, window.width, window.height);
            const TsrPicture::Outside cover =
                TsrPicture::Cover(target.width, target.height, window.width, window.height, false, TsrPicture::kOriginalShape);
            CHECK(frame.width <= window.width && frame.height <= window.height);
            for (const TsrPicture::Area& shown : {gl, vulkan}) {
                CHECK(shown.x >= 0 && shown.y >= 0 && shown.x + shown.width <= window.width && shown.y + shown.height <= window.height);
                Expect("placement", PlacementRule(shape, shown, cover));
            }
            CHECK(std::abs(gl.x - vulkan.x) <= 1 && std::abs(gl.y - vulkan.y) <= 1 && std::abs(gl.width - vulkan.width) <= 1 &&
                  std::abs(gl.height - vulkan.height) <= 1);
            // OpenGL and Direct3D 11 upscale to the size the picture is shown at.
            const OpenGL::PostPlan plan = OpenGL::PlanPicture(false, true, true, target.width, target.height, window.width, window.height);
            CHECK(plan.fsr ? plan.width == gl.width && plan.height == gl.height : plan.width == target.width && plan.height == target.height);
            const TsrPicture::Area all{0, 0, window.width, window.height};
            Expect("stretched",
                   PlacementRule(shape, all, TsrPicture::Cover(target.width, target.height, window.width, window.height, true, TsrPicture::kOriginalShape)));
            CHECK(!TsrPicture::Cover(target.width, target.height, window.width, window.height, false, 0).any);
        }
    }
}
void Session() {
    size_t missing = 0;
    for (const WideForm& form : kWideForms) {
        for (const bool real : {false, true}) {
            const std::string boot = real ? BootOf(form.build) : "";
            if (real && boot.empty()) {
                ++missing;
                continue;
            }
            const About about(std::string(form.build) + (real ? ", real image" : ", made-up image"));
            WideGame game(form, real ? &boot : nullptr);
            Expect("session", SessionRule(game));
        }
    }
    MissingImages(missing, std::size(kWideForms));
}

// ------------------------------------------------------------------- diagnostics ---

// What the hooks tell of themselves, for the log and the crash report.
void Statistics() {
    for (const WideForm& form : kWideForms) {
        const About about(form.build);
        WideGame game(form);
        const TsrSize target{3416, 1440};
        REQUIRE(game.Install(target));
        const auto text = [] {
            char line[WIDE_HOOK_TEXT];
            wide_view_hook_text(line, sizeof(line));
            return std::string(line);
        };
        CHECK(text().find("projection not run") != std::string::npos && text().find("sprite layer not run") != std::string::npos);
        game.Take(target);
        for (int frame = 0; frame < 3; ++frame) game.Covers({kHud}, uint32_t(frame));
        const Corners whole{{{{-960, 540}, {960, -540}}}}, part{{{{-300, 540}, {960, -540}}}};
        game.Fill(WIDE_SITE_FILL, whole, 2);
        game.Fill(WIDE_SITE_FILL, part, 2);
        game.Draw(WIDE_SITE_COPY_0, whole);
        game.MarkerRoom(0, 0);
        game.ShowIllustration(WIDE_SITE_ART_0);
        game.LimitTangent(40);
        game.Queue({.sprites = {{0}, {2}}, .part = "title_01"});
        game.Queue({.sprites = {{4}}, .part = "title_01", .bounds = {-420, 120, 420, 420}});
        game.Queue({.bounds = {-300, -300, 300, 300}});
        game.Queue({.sprites = {{0, true}}});
        game.Queue(SpriteLayer{}, 0x40);
        GuestRegs empty{};
        wide_layer_hook(&empty);
        const WideHookCounts counts = wide_view_hook_counts();
        const About said(text());
        CHECK(counts.calls[WIDE_HOOK_PROJECTION] == 2 && counts.applied[WIDE_HOOK_PROJECTION] == 1);
        CHECK(counts.calls[WIDE_HOOK_FILL] == 2 && counts.applied[WIDE_HOOK_FILL] == 1 && counts.first_frame[WIDE_HOOK_FILL] == 3);
        CHECK(counts.calls[WIDE_HOOK_COPY] == 1 && counts.applied[WIDE_HOOK_COPY] == 1 && counts.calls[WIDE_HOOK_MARKER] == 1);
        CHECK(counts.calls[WIDE_HOOK_ART] == 1 && counts.applied[WIDE_HOOK_ART] == 1);
        CHECK(counts.calls[WIDE_HOOK_LIMIT] == 2 && counts.applied[WIDE_HOOK_LIMIT] == 0); // the shot reads the camera's limit too
        CHECK(counts.calls[WIDE_HOOK_PASSES] == 3 && counts.calls[WIDE_HOOK_GRADIENT] == 0 && counts.first_frame[WIDE_HOOK_PROJECTION] == 0);
        CHECK(counts.layers[WIDE_LAYER_GROWN] == 1 && counts.layers[WIDE_LAYER_PICTURE_KEPT] == 1 && counts.layers[WIDE_LAYER_SMALL] == 2);
        CHECK(counts.layers[WIDE_LAYER_NOT_CANVAS] == 1 && counts.layers[WIDE_LAYER_INCOMPLETE] == 1);
        CHECK(counts.calls[WIDE_HOOK_LAYER] == 6 && counts.applied[WIDE_HOOK_LAYER] == 1);
        CHECK(text().find("sprite layer 6/1@3") != std::string::npos && text().find("frames with 16:9 kept") != std::string::npos);
        char tiny[16];
        std::memset(tiny, 'x', sizeof(tiny));
        wide_view_hook_text(tiny, 8);
        CHECK(std::strlen(tiny) == 7 && tiny[8] == 'x');
        wide_view_hook_text(tiny, 0);
        CHECK(std::strlen(tiny) == 7);
        REQUIRE(game.Install(target));
        CHECK(wide_view_hook_counts().calls[WIDE_HOOK_LAYER] == 0 && wide_view_hook_counts().layers[WIDE_LAYER_GROWN] == 0);
        game.Remove();
    }
}
// The game's own code writes the colour of a command where the port reads its opacity, and hands it on as four bytes.
void ColourInCode() {
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build), boot = BootOf(key);
        if (boot.empty()) {
            ++missing;
            continue;
        }
        const About about(key);
        const WideForm& form = WideFormOf(CodeBuildKey(build));
        WideGame game(form, &boot);
        const std::vector<uint8_t>& code = game.original();
        const uint32_t colour = form.later ? 0x188 : 0x180;
        CHECK(wide_view_layout(form.build)->command_bounds - 5 == colour + 3); // the alpha of those four bytes
        std::array<uint8_t, 8> store{0x41, 0x89, 0x84, 0x24}; // mov [r12 + colour], eax
        std::memcpy(&store[4], &colour, 4);
        uint32_t start = game.At(WIDE_SITE_LAYER);
        while (start && std::memcmp(&code[start], "\x55\x48\x89\xe5", 4)) --start;
        const auto begin = code.begin() + start, end = code.begin() + game.At(WIDE_SITE_LAYER);
        CHECK(std::search(begin, end, store.begin(), store.end()) != end);
        size_t readers = 0; // vpmovzxbd of the same four bytes
        for (const auto& [from, to] : game.Code()) {
            for (uint32_t at = from; at + 10 <= to; ++at) {
                if (code[at] != 0xc4 || code[at + 2] != 0x79 || code[at + 3] != 0x31 || (code[at + 4] & 0xc0) != 0x80) continue;
                uint32_t displacement;
                std::memcpy(&displacement, &code[at + ((code[at + 4] & 7) == 4 ? 6 : 5)], 4);
                readers += displacement == colour;
            }
        }
        CHECK(readers == 1);
    }
    MissingImages(missing, SupportedBuilds().size());
}

// What the crash report says of an address in a hook.
void CrashText() {
    WideGame& game = *GameOf(kWideForms[0], false);
    REQUIRE(game.Install({3414, 1440}));
    const uintptr_t stubs = reinterpret_cast<uintptr_t>(game.stubs()), layer = stubs + 4 * 0xf0;
    REQUIRE(guest_hook_stub_size() == 0xf0);
    char text[320] = "";
    CHECK(guest_hook_describe(text, sizeof(text), layer + 0x63)); // the return address of session 083
    const std::string said = text;
    const About about(said);
    for (const char* part : {"\"sprite layer\"", "0x637556", "+0x63", "0xf0", "back from the port's handler", "0x63755e"}) {
        CHECK(said.find(part) != std::string::npos);
    }
    GuestHookPlace place;
    CHECK(guest_hook_place(layer, &place) && place.into == 0 && guest_hook_place(layer + 0xef, &place) && place.into == 0xef);
    CHECK(guest_hook_place(layer - 1, &place) && std::string(place.name) == "render passes");
    CHECK(!guest_hook_place(stubs - 1, &place) && !guest_hook_place(stubs + 15 * 0xf0, &place) && !guest_hook_place(0, &place));
    CHECK(!guest_hook_place(reinterpret_cast<uintptr_t>(game.image()) + 0x637556, &place) && !guest_hook_place(UINTPTR_MAX, &place));
    char tiny[8] = "";
    CHECK(guest_hook_describe(tiny, sizeof(tiny), layer) && std::strlen(tiny) == sizeof(tiny) - 1);
    game.Remove();
}

void Counters() {
    WideGame& game = *GameOf(kWideForms[0], false);
    REQUIRE(game.Install({3416, 1440}));
    game.Take({3416, 1440});
    for (int frame = 0; frame < 300; ++frame) {
        game.Covers({game.form.first_world_pass}, uint32_t(frame));
    }
    WideCompositions seen = wide_view_compositions();
    CHECK(seen.now == WIDE_WORLD && seen.frames[WIDE_WORLD] == 300 && seen.changes == 1); // one line, not one for every frame
    for (int frame = 0; frame < 300; ++frame) {
        game.Covers({WideGame::kInterfacePass}, uint32_t(frame));
    }
    seen = wide_view_compositions();
    CHECK(seen.now == WIDE_ORIGINAL && seen.frames[WIDE_ORIGINAL] == 300 && seen.changes == 2);
    game.ShowIllustration(WIDE_SITE_ART_0);
    game.Covers({game.form.first_world_pass}, 0);
    CHECK(wide_view_compositions().now == WIDE_ILLUSTRATION);
    std::set<std::string> names;
    for (int kind = 0; kind < WIDE_COMPOSITIONS; ++kind) {
        names.insert(wide_composition_name(WideComposition(kind)));
    }
    CHECK(names.size() == WIDE_COMPOSITIONS && !names.contains(""));
    REQUIRE(game.Install({3416, 1440}));
    CHECK(wide_view_compositions().changes == 0);
    game.Remove();
}

// Each structure ends at the last field a hook is meant to use; the elements of the other keyframes cannot be read at all.
void WalledBuffers() {
    static int covers = 0;
    const SpriteLayer layers[] = {{}, {.sprites = {{.plain = true}}}, {.sprites = {{0, true}, {0, true}}}, {.sprites = {{0}, {2}}, .part = "title_01"}};
    for (const WideForm& form : kWideForms) {
        const About about(form.build);
        const size_t resource = form.later ? 0x78 : 0x70, file = form.later ? 0x180 : 0x160, bounds = form.later ? 0x190 : 0x188;
        WideGame game(form);
        REQUIRE(game.Install({3414, 1440}));
        game.Take({3414, 1440});
        game.Covers({WideGame::kInterfacePass});
        for (const SpriteLayer& layer : layers) {
            const Matrix wanted = game.Queue(layer);
            CHECK((wanted != layer.matrix) == std::ranges::all_of(layer.sprites, [](const SpriteKind& sprite) { return sprite.plain; }));
            const auto [made, elements] = game.MakeFile(layer);
            for (const bool at_start : {false, true}) {
                const Walled command(bounds + 0x20, at_start), holder(file + 8, at_start), header(0x108, at_start), colours(24, at_start),
                    sprites(layer.sprites.size() * 20, at_start), element(28, at_start), wall(0, false);
                const auto table = [&](size_t at) {
                    uint64_t address;
                    std::memcpy(&address, made + at, sizeof(address));
                    return reinterpret_cast<const uint8_t*>(address);
                };
                std::memcpy(colours.data(), table(0xb0), 24);
                std::memcpy(sprites.data(), table(0xd0), layer.sprites.size() * 20);
                std::memcpy(element.data(), elements[1], 28);
                header.put(0xb0, colours.address());
                header.put(0xd0, sprites.address());
                holder.put(file, header.address());
                command.put(resource, holder.address());
                command.put(bounds + 0x10, wall.address());
                for (size_t after = bounds + 0x20; at_start && after <= bounds + 0x28; after += 8) command.put(after, wall.address());
                command.put(bounds + 0x18, element.address());
                command.data()[bounds - 5] = layer.opacity;
                std::memcpy(command.data() + 0x10, layer.matrix.data(), sizeof(layer.matrix));
                GuestRegs regs{};
                regs.r12 = command.address();
                regs.rcx = reinterpret_cast<uint64_t>(game.PassAt(WideGame::kInterfacePass));
                wide_layer_hook(&regs);
                CHECK(std::memcmp(command.data() + 0x10, wanted.data(), sizeof(wanted)) == 0);
            }
        }
        for (const bool at_start : {false, true}) {
            const Walled recorder(0x548, at_start), list(24, at_start);
            std::memcpy(list.data(), game.PassList(), 24);
            recorder.put(0x540, list.address());
            GuestRegs regs{};
            regs.r12 = recorder.address();
            const int before = covers;
            wide_view_set_cover_handler([](float) { ++covers; });
            wide_passes_hook(&regs);
            wide_view_set_cover_handler(nullptr);
            CHECK(covers == before + 1);
            const float corners[2][2] = {{-960, 540}, {960, -540}};
            const uint8_t white[4] = {0xff, 0xff, 0xff, 0xff};
            GuestRegs fill{};
            fill.rsi = reinterpret_cast<uint64_t>(corners[0]);
            fill.rdx = reinterpret_cast<uint64_t>(corners[1]);
            fill.rcx = reinterpret_cast<uint64_t>(white);
            fill.rdi = 0xffffffff; // a pass the list does not have
            wide_fill_hook(&fill);
            CHECK(fill.rsi != reinterpret_cast<uint64_t>(corners[0]));
        }
        game.Remove();
    }
}

// The same picture in every size a player can choose: its height, scale and marks stay, and only the sides are added.
void Framing() {
    for (const WideForm& form : kWideForms) {
        WideGame game(form);
        const Shot original = OriginalShot(game);
        for (const TsrSize target : kPictures) {
            const About about(std::string(form.build) + ", " + Named(target));
            if (!IsWide(target) && !IsTall(target)) {
                game.Remove();
                const Shot shot = game.Take(target);
                const SpriteLayer art{};
                Problems problems;
                AskReference(problems, Compose(shot, kPanel, {{art.matrix, art.bounds, Reference}}, 0));
                Expect("16:9", problems);
                continue;
            }
            REQUIRE(game.Install(target));
            Expect("framing", FramingRule(game, original, target));
            game.Remove();
        }
    }
}

// -------------------------------------------------------- data that cannot be read ---

// A made-up sprite layer command for one hook call, and what the hook made of it.
struct LayerCall {
    std::array<uint64_t, 0x300 / 8> command{};
    std::array<uint64_t, 0x200 / 8> resource{};
    uint8_t* file = nullptr;
    uint8_t* element = nullptr;

    void Make(WideGame& game, const SpriteLayer& layer) {
        const auto [made, elements] = game.MakeFile(layer);
        file = const_cast<uint8_t*>(made);
        element = const_cast<uint8_t*>(elements[1]);
        game.Fabricate(command, resource, layer);
    }
    uint8_t* bytes() { return reinterpret_cast<uint8_t*>(command.data()); }
    // The outcome, and whether the command's matrix was left alone.
    std::pair<WideLayerOutcome, bool> Run(WideGame& game, uint64_t at) const {
        const WideHookCounts before = wide_view_hook_counts();
        const auto kept = command;
        GuestRegs regs{};
        regs.r12 = at;
        regs.rcx = reinterpret_cast<uint64_t>(game.PassAt(WideGame::kInterfacePass));
        wide_layer_hook(&regs);
        const WideHookCounts after = wide_view_hook_counts();
        int outcome = 0;
        while (outcome + 1 < WIDE_LAYER_OUTCOMES && after.layers[outcome] == before.layers[outcome]) ++outcome;
        return {WideLayerOutcome(outcome), kept == command};
    }
};

template <typename Value> void Put(uint8_t* at, Value value) { std::memcpy(at, &value, sizeof(value)); }

struct BadData {
    const char* name;
    WideLayerOutcome expected;
    void (*damage)(LayerCall& call, const WideLayout& layout, uint64_t wall);
};
constexpr uint64_t kSentinel = ~uint64_t(0), kFreed = 0xcdcdcdcdcdcdcdcd, kNoAddress = 0x8000000000000100;
constexpr BadData kBadData[] = {
    {"no resource yet", WIDE_LAYER_INCOMPLETE, [](LayerCall& c, const WideLayout& l, uint64_t) { Put<uint64_t>(c.bytes() + l.command_resource, 0); }},
    {"a sentinel for a resource", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout& l, uint64_t) { Put(c.bytes() + l.command_resource, kSentinel); }},
    {"a resource that was released", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout& l, uint64_t wall) { Put(c.bytes() + l.command_resource, wall); }},
    {"no file yet", WIDE_LAYER_INCOMPLETE, [](LayerCall& c, const WideLayout& l, uint64_t) { Put<uint64_t>(reinterpret_cast<uint8_t*>(c.resource.data()) + l.resource_file, 0); }},
    {"a freed pattern for a file", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout& l, uint64_t) { Put(reinterpret_cast<uint8_t*>(c.resource.data()) + l.resource_file, kFreed); }},
    {"a file of no address", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout& l, uint64_t) { Put(reinterpret_cast<uint8_t*>(c.resource.data()) + l.resource_file, kNoAddress); }},
    {"a file that was released", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout& l, uint64_t wall) { Put(reinterpret_cast<uint8_t*>(c.resource.data()) + l.resource_file, wall); }},
    {"no element", WIDE_LAYER_INCOMPLETE, [](LayerCall& c, const WideLayout& l, uint64_t) { Put<uint64_t>(c.bytes() + l.command_bounds + 0x18, 0); }},
    {"an element that was released", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout& l, uint64_t wall) { Put(c.bytes() + l.command_bounds + 0x18, wall); }},
    {"an element cut by the end of a page", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout& l, uint64_t wall) { Put(c.bytes() + l.command_bounds + 0x18, wall - 20); }},
    {"bounds that are not numbers", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout&, uint64_t) { Put(c.element, std::nanf("")); }},
    {"a matrix without end", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout&, uint64_t) { Put(c.bytes() + 0x10, std::numeric_limits<float>::infinity()); }},
    {"no sprite table yet", WIDE_LAYER_INCOMPLETE, [](LayerCall& c, const WideLayout&, uint64_t) { Put<uint64_t>(c.file + 0xd0, 0); }},
    {"a sprite table that was released", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout&, uint64_t wall) { Put(c.file + 0xd0, wall); }},
    {"no colour table yet", WIDE_LAYER_INCOMPLETE, [](LayerCall& c, const WideLayout&, uint64_t) { Put<uint64_t>(c.file + 0xb0, 0); }},
    {"a colour table that was released", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout&, uint64_t wall) { Put(c.file + 0xb0, wall); }},
    {"an element of no sprite", WIDE_LAYER_INCOMPLETE, [](LayerCall& c, const WideLayout&, uint64_t) { Put<uint16_t>(c.element + 0x16, 0); }},
    {"a count past the table", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout&, uint64_t) { Put<uint16_t>(c.element + 0x16, 0xffff); }},
    {"a first sprite that overflows", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout&, uint64_t) { Put<uint32_t>(c.element + 0x10, 0xffffffff); }},
    {"one sprite past the table", WIDE_LAYER_INVALID, [](LayerCall& c, const WideLayout&, uint64_t) { Put<uint32_t>(c.element + 0x10, 179); }},
    {"the last sprite of the table", WIDE_LAYER_PICTURE_KEPT, [](LayerCall& c, const WideLayout&, uint64_t) { Put<uint32_t>(c.element + 0x10, 178); }},
    {"a colour past the table", WIDE_LAYER_INVALID,
     [](LayerCall& c, const WideLayout&, uint64_t) {
         Put(c.file + 0xb8, reinterpret_cast<uint64_t>(c.file) + 0x1100 + 48);
         Put<uint16_t>(c.file + 0x200 + 14, 2);
     }},
};

// Nothing that cannot be read is read, the game's own call goes on unchanged, and the next good layer is widened as before.
void UnreadableData() {
    static int covers = 0;
    const SpriteLayer veil{.sprites = {{.plain = true}}};
    for (const WideForm& form : kWideForms) {
        const About about(form.build);
        const WideLayout& layout = *wide_view_layout(form.build);
        WideGame game(form);
        REQUIRE(game.Install({3414, 1440}));
        game.Take({3414, 1440});
        game.Covers({WideGame::kInterfacePass});
        const Walled wall(0, false);
        LayerCall call;
        for (const BadData& bad : kBadData) {
            const About which(bad.name);
            call.Make(game, veil);
            bad.damage(call, layout, wall.address());
            const auto [outcome, untouched] = call.Run(game, reinterpret_cast<uint64_t>(call.bytes()));
            CHECK(outcome == bad.expected && untouched);
        }
        call.Make(game, veil);
        const Walled cut(0x20, false);
        for (const uint64_t at : {uint64_t(0x20), kNoAddress, kSentinel, wall.address(), cut.address()}) {
            const About which(Text("a command at %llx", static_cast<unsigned long long>(at)));
            CHECK(call.Run(game, at) == std::pair(WIDE_LAYER_INVALID, true));
        }
        CHECK(call.Run(game, 0) == std::pair(WIDE_LAYER_INCOMPLETE, true));
        // A neighbouring field taken for the element is never widened from.
        Put(call.bytes() + layout.command_bounds + 0x18, reinterpret_cast<uint64_t>(call.bytes() + layout.command_resource));
        CHECK(call.Run(game, reinterpret_cast<uint64_t>(call.bytes())).first != WIDE_LAYER_GROWN);
        call.Make(game, veil);
        CHECK(call.Run(game, reinterpret_cast<uint64_t>(call.bytes())) == std::pair(WIDE_LAYER_GROWN, false));

        // The game's mappings are asked first; what they do not hold is still asked of the system.
        static int asked = 0;
        wide_view_set_memory_map([](uintptr_t, uint64_t) -> int { return ++asked, 0; });
        call.Make(game, veil);
        CHECK(call.Run(game, reinterpret_cast<uint64_t>(call.bytes())).first == WIDE_LAYER_GROWN && asked > 0);
        wide_view_set_memory_map(nullptr);

        wide_view_set_cover_handler([](float) { ++covers; });
        const auto passes = [&](uint64_t held) {
            GuestRegs regs{};
            regs.r12 = held;
            const int before = covers;
            wide_passes_hook(&regs);
            return covers - before;
        };
        const Walled recorder(0x548, false), list(24, false), shortened(8, false);
        CHECK(passes(wall.address()) == 0 && passes(0x20) == 0 && passes(kNoAddress - 0x540) == 0);
        recorder.put(0x540, wall.address());
        CHECK(passes(recorder.address() - 0) == 1);
        recorder.put(0x540, shortened.address());
        CHECK(passes(recorder.address()) == 1);
        recorder.put(0x540, list.address());
        list.put(8, wall.address());
        list.put(16, wall.address() + 64 * uint64_t(layout.pass_size));
        CHECK(passes(recorder.address()) == 1);
        list.put(16, wall.address() - layout.pass_size); // ends before it begins
        CHECK(passes(recorder.address()) == 1);
        // Queues that begin past their end, lie in released memory or are far too many hold no commands.
        std::memcpy(list.data(), game.PassList(), 24);
        uint8_t* const pass = const_cast<uint8_t*>(game.PassAt(layout.first_world_pass));
        static uint64_t queue[4] = {0, 1, 2, 0};
        const uint64_t good = reinterpret_cast<uint64_t>(queue);
        const std::pair<uint64_t, uint64_t> queues[] = {{good + 0x20, good}, {wall.address(), wall.address() + 0x20}, {good, good + (uint64_t(1) << 32)}, {good, good + 0x20}};
        for (size_t i = 0; i < std::size(queues); ++i) {
            const About which(Text("queue %d", int(i)));
            game.Covers({});
            for (uint32_t frame = 0; frame < 2; ++frame) {
                uint8_t* const at = pass + layout.frame + frame * layout.frame_size + layout.queue;
                std::memcpy(at, &queues[i].first, 8);
                std::memcpy(at + 8, &queues[i].second, 8);
            }
            wide_view_set_cover_handler([](float) { ++covers; });
            const uint64_t before = wide_view_hook_counts().applied[WIDE_HOOK_PASSES];
            CHECK(passes(recorder.address()) == 1);
            CHECK(wide_view_hook_counts().applied[WIDE_HOOK_PASSES] - before == (i == 3 ? 1u : 0u));
        }
        wide_view_set_cover_handler(nullptr);
        game.Remove();
    }
}

// A scene's data goes away while the next one is drawn, from several threads at once.
void ReleasedScenes() {
    const SpriteLayer veil{.sprites = {{.plain = true}}};
    for (const WideForm& form : kWideForms) {
        const About about(form.build);
        const WideLayout& layout = *wide_view_layout(form.build);
        WideGame game(form);
        REQUIRE(game.Install({3414, 1440}));
        game.Take({3414, 1440});
        game.Covers({WideGame::kInterfacePass});
        LayerCall call;
        call.Make(game, veil);
        // The scene's sprite file and element in pages of their own: header, one sprite, one colour, one element.
        auto scene_file = std::make_unique<Walled>(0x1000, true);
        std::memcpy(scene_file->data() + 0x200, call.file + 0x200, 20);
        std::memcpy(scene_file->data() + 0x400, call.file + 0x1100, 24);
        std::memcpy(scene_file->data() + 0x600, call.element, 28);
        scene_file->put(0xb0, scene_file->address() + 0x400);
        scene_file->put(0xd0, scene_file->address() + 0x200);
        Put(reinterpret_cast<uint8_t*>(call.resource.data()) + layout.resource_file, scene_file->address());
        Put(call.bytes() + layout.command_bounds + 0x18, scene_file->address() + 0x600);
        const uint64_t command = reinterpret_cast<uint64_t>(call.bytes());
        const LayerCall first = call;
        CHECK(call.Run(game, command).first == WIDE_LAYER_GROWN);
        call.command = first.command;
        scene_file.reset();
        CHECK(call.Run(game, command) == std::pair(WIDE_LAYER_INVALID, true));

        // The list of passes is remembered for the fades: it may be gone by the next one, and another scene brings a new one.
        wide_view_set_cover_handler([](float) {});
        const Walled recorder(0x548, false);
        auto passes = std::make_unique<Walled>(24, false);
        std::memcpy(passes->data(), game.PassList(), 24);
        recorder.put(0x540, passes->address());
        GuestRegs frame{};
        frame.r12 = recorder.address();
        wide_passes_hook(&frame);
        passes.reset();
        const float corners[2][2] = {{-960, 540}, {960, -540}};
        const uint8_t white[4] = {0xff, 0xff, 0xff, 0xff};
        GuestRegs fade{};
        fade.rsi = reinterpret_cast<uint64_t>(corners[0]);
        fade.rdx = reinterpret_cast<uint64_t>(corners[1]);
        fade.rcx = reinterpret_cast<uint64_t>(white);
        fade.rdi = WideGame::kInterfacePass;
        wide_fill_hook(&fade);
        CHECK(fade.rsi != reinterpret_cast<uint64_t>(corners[0]));
        wide_view_set_cover_handler(nullptr);
        game.Covers({WideGame::kInterfacePass});
        call.Make(game, veil);
        CHECK(call.Run(game, reinterpret_cast<uint64_t>(call.bytes())).first == WIDE_LAYER_GROWN);

        constexpr int kThreads = 4, kRounds = 200;
        std::vector<std::unique_ptr<LayerCall>> calls;
        for (int i = 0; i < kThreads; ++i) {
            calls.push_back(std::make_unique<LayerCall>());
            calls.back()->Make(game, veil);
            if (i & 1) Put(calls.back()->bytes() + layout.command_resource, kFreed);
        }
        const WideHookCounts before = wide_view_hook_counts();
        std::vector<std::thread> threads;
        for (int i = 0; i < kThreads; ++i) {
            threads.emplace_back([&, i] {
                LayerCall& own = *calls[size_t(i)];
                const auto kept = own.command;
                GuestRegs regs{};
                regs.r12 = reinterpret_cast<uint64_t>(own.bytes());
                regs.rcx = reinterpret_cast<uint64_t>(game.PassAt(WideGame::kInterfacePass));
                for (int round = 0; round < kRounds; ++round) {
                    own.command = kept;
                    wide_layer_hook(&regs);
                }
            });
        }
        for (std::thread& thread : threads) thread.join();
        const WideHookCounts after = wide_view_hook_counts();
        CHECK(after.layers[WIDE_LAYER_GROWN] - before.layers[WIDE_LAYER_GROWN] == kThreads / 2 * kRounds);
        CHECK(after.layers[WIDE_LAYER_INVALID] - before.layers[WIDE_LAYER_INVALID] == kThreads / 2 * kRounds);
        game.Remove();
    }
}

// The camera line: how much wider than 16:9 the view is, told once however often and however close the camera looks.
void CameraTold() {
    for (const WideForm& form : kWideForms) {
        const About about(form.build);
        WideGame game(form);
        for (const TsrSize target : {TsrSize{3416, 1440}, {5120, 1440}, {1920, 1200}}) {
            const About which(Named(target));
            REQUIRE(game.Install(target));
            CHECK(wide_view_camera().changes == 0);
            for (const double degrees : {40.0, 40.0, 25.0, 60.0}) game.Take(target, degrees);
            const WideCamera told = wide_view_camera();
            CHECK(told.changes == 1 && std::abs(told.expansion - Shape(target) / kOriginal) < 0.005);
            game.Remove();
        }
    }
}

// What a log is to tell: the part of a texture that is shown, where and how large; the reason for black sides; how much was
// refused and in which structure.
void Diagnostics() {
    for (const WideForm& form : kWideForms) {
        const About about(form.build);
        WideGame game(form);
        const TsrSize target{3440, 1440};
        REQUIRE(game.Install(target));
        game.Take(target);
        const auto text = [] {
            char line[WIDE_PICTURE_TEXT];
            wide_view_picture_text(line, sizeof(line));
            return std::string(line);
        };
        CHECK(!wide_view_picture().known && text().empty());
        Begin(game, false);
        game.Queue({.sprites = {{3, false, false, {}, {0.25f, 0.125f, 0.5f, 0.75f}}, {3, false, false, {}, {0.5f, 0.125f, 0.875f, 0.75f}}}, .bounds = {-960, -546, 960, 546}});
        CHECK(End(game, false) > 0 && wide_view_compositions().now == WIDE_ORIGINAL);
        const WidePicture picture = wide_view_picture();
        CHECK(picture.known && picture.sprites == 2 && picture.texture == 3 && picture.low[1] == -546 && picture.high[0] == 960);
        CHECK(picture.area_low[0] == 0.25f && picture.area_high[0] == 0.875f && picture.area_low[1] == 0.125f && picture.area_high[1] == 0.75f);
        const std::string said = text();
        const About line(said);
        for (const char* part : {"texture 3", "0.250-0.875 x 0.125-0.750", "2560x1456 at 440, -8 in 3440x1440", "scaled by the port 1.000 x 1.000", "top 8, bottom 8, left 0, right 0", "still or animated: unknown"}) {
            CHECK(said.find(part) != std::string::npos);
        }
        char tiny[8];
        wide_view_picture_text(tiny, sizeof(tiny));
        CHECK(std::strlen(tiny) == sizeof(tiny) - 1);
        game.Queue({.sprites = {{0, true}}}); // a flat film is not a picture
        CHECK(wide_view_picture().texture == 3);

        const std::pair<const char*, WideBad> kRefused[] = {
            {"a sentinel for a resource", WIDE_BAD_RESOURCE}, {"a file that was released", WIDE_BAD_FILE}, {"an element that was released", WIDE_BAD_ELEMENT},
            {"bounds that are not numbers", WIDE_BAD_NUMBERS}, {"a count past the table", WIDE_BAD_SPRITES}, {"a colour past the table", WIDE_BAD_COLOURS}};
        const Walled wall(0, false);
        LayerCall call;
        for (const auto& [name, kind] : kRefused) {
            const About which(name);
            const auto bad = std::ranges::find(kBadData, std::string_view(name), [](const BadData& data) { return std::string_view(data.name); });
            REQUIRE(bad != std::end(kBadData));
            call.Make(game, {.sprites = {{.plain = true}}});
            bad->damage(call, *wide_view_layout(form.build), wall.address());
            const WideHookCounts before = wide_view_hook_counts();
            call.Run(game, reinterpret_cast<uint64_t>(call.bytes()));
            const WideHookCounts after = wide_view_hook_counts();
            for (int other = 0; other < WIDE_BAD_KINDS; ++other) CHECK(after.bad[other] - before.bad[other] == (other == kind));
        }
        call.Run(game, kNoAddress);
        char hooks[WIDE_HOOK_TEXT];
        wide_view_hook_text(hooks, sizeof(hooks));
        const std::string counted = hooks;
        const About counters(counted);
        for (const char* part : {"refused command 1,", "refused resource 1,", "refused sprite file 1,", "refused element 1,", "refused numbers 1,", "refused sprites 1,", "refused colours 1,"}) {
            CHECK(counted.find(part) != std::string::npos);
        }
        CHECK(counted.size() + 1 < sizeof(hooks));

        Begin(game, true);
        game.Queue({.sprites = {{1}, {1, true}}, .shade = {0, 0, 0}});
        CHECK(End(game, true) > 0 && wide_view_compositions().now == WIDE_CLOSED);
        REQUIRE(game.Install(target));
        CHECK(!wide_view_picture().known && wide_view_hook_counts().bad[WIDE_BAD_COMMAND] == 0);
        game.Remove();
    }
}

constexpr Scenario kScenarios[] = {
    {841, "scenes in real time: more at the sides, nothing bent, moved, cut off or empty", [] { RuleHolds("world"); }},
    {842, "a title the port does not know: its picture keeps its place between black sides, its flat films reach the edges", [] { RuleHolds("title"); }},
    {843, "pictures behind a page, filters over the world, pages without a picture", [] { RuleHolds("backdrop"); }},
    {844, "the dark frame around the city reaches the new edges", [] { RuleHolds("vignette"); }},
    {845, "fades, flashes, film bars and copies of the scene reach the new edges", [] { RuleHolds("fades"); }},
    {846, "subtitles, portraits, gauges, texts and pictures in the picture stay", [] { RuleHolds("interface"); }},
    {847, "markers stay on their units, to the new edges", [] { RuleHolds("markers"); }},
    {848, "illustrations with their own text keep 16:9", [] { RuleHolds("illustrations"); }},
    {849, "16:9 Original is as it was", Original169},
    {850, "the nine builds: places, refusals, what is written and put back, and the layout in the code", NineBuilds},
    {851, "all rules in the code of the nine real images", RulesInRealCode},
    {852, "the title's real sprites: no textured one is changed", RealTitle},
    {853, "the battle interface's real sprites", RealBattle},
    {944, "scene changes, lights and dark bands over a scene reach the new edges, with nothing of it beside a black panel", [] { RuleHolds("scene changes"); }},
    {945, "the scene changes and lights of the Remembrance, by their real sprites", RealSceneChanges},
    {947, "particles by the nine builds' own code: as many, to the new edges", [] { EffectsInCode(ParticleProblems); }},
    {948, "the tiles of a transition by the nine builds' own code cover the whole picture", [] { EffectsInCode(TileProblems); }},
    {949, "counterproof: the game's own numbers leave particles and tiles inside 16:9", EffectsUnpatched},
    {946, "what the log says of a picture, a view and refused data", Diagnostics},
    {854, "the log's counters change with the picture, not with every frame", Counters},
    {855, "the first layer of the title after the start, as in session 083", FirstTitleLayer},
    {856, "no canvas, no passes, nothing to record, an empty frame, then a scene; and again after putting everything back", [] { RuleHolds("first frame"); }},
    {857, "layers queued on eight threads while frames are taken up", ManyThreads},
    {858, "a crash in a hook is reported with its name and place", CrashText},
    {859, "Vulkan, OpenGL and Direct3D 11: where the picture and the cover land in every window", Renderers},
    {860, "one run: first fade and picture, an empty frame, wider, taller, 16:9 and back", Session},
    {878, "what each hook tells of its calls, and why a layer is left as it is", Statistics},
    {879, "the colour of a layer's command in the nine builds' own code", ColourInCode},
    {889, "the layer and passes hooks use nothing before or behind the fields they read", WalledBuffers},
    {912, "pointers, counts and indices that do not hold what they should leave the game's own call", UnreadableData},
    {913, "a scene released while the next one is drawn, and threads with good and bad layers", ReleasedScenes},
    {917, "the camera line tells how much wider the view is, once for each shape", CameraTold},
    {890, "a reference picture keeps its height, corners, lines and shapes at every size", Framing},
};

} // namespace

int main(int argc, char** argv) {
    return RunAnnounced<kScenarios>("ultrawide scenes", argc, argv);
}
