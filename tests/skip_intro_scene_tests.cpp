// Skip Intro in the logo scene's own code of every real boot image, frame by frame, and the title screen it leads to with True
// Ultrawide and Exit Game in the same image. Only the controller's query and the scene's change of state are replaced.
#include "announced.h"
#include "exit_game_layout.h"
#include "sprite_file.h"

#include "exit_game.h"
#include "skip_intro.h"

using namespace fixture;
using namespace scene;

namespace {

void Expect(const std::string& where, const Problems& problems) {
    for (const std::string& problem : problems) std::fprintf(stderr, "%s: %s\n", where.c_str(), problem.c_str());
    CHECK(problems.empty());
}

constexpr uint32_t kWaiting = 4; // any state of the scene's: the code only adds one to it

struct Frame {
    int queries = 0, changes = 0;
    uint32_t state = 0;
    bool operator==(const Frame&) const = default;
};
constexpr Frame kPollsAndStays{6, 0, 0}, kNobodyAsked{0, 1, kWaiting + 1};

bool pressing;
Frame seen;
GUEST_HOOK_ABI uint32_t QueriedPlayer(void*, uint32_t) {
    ++seen.queries;
    return pressing;
}
GUEST_HOOK_ABI void ChangedState(void*, uint32_t kind, uint32_t state) {
    seen.changes += kind == 1;
    seen.state = state;
}

// The wait of the logo scene: from the test of the finished layout to where the scene goes on either way.
class LogoScene {
public:
    explicit LogoScene(WideGame& game) : game_(game) {
        uint32_t call = 0;
        std::string why(200, 0);
        Require(skip_intro_locate_why(game.Image(), game.ImageSize(), game.form.build, &call, why.data(), why.size()) == SKIP_INTRO_FOUND, __LINE__, why.c_str());
        call_ = call;
        const uint8_t* const image = game.Image();
        const bool western = image[call + 7] == 0x0f && image[call + 8] == 0x85, by_register = !western && image[call - 22] == 0x41;
        begin_ = call - (western ? 26 : 22);
        flag_ = Word(begin_ + (by_register ? 3 : 13));
        end_ = western ? RelativeTarget(image, call + 18) : image[call + 7] == 0x74 ? call + 9 + image[call + 8] : RelativeTarget(image, call + 13);
        const uint32_t poll = RelativeTarget(image, call + 5);
        query_ = RelativeTarget(image, poll + 85);
        getter_ = RelativeTarget(image, poll + 75);
        Require(image[poll + 70] == 0xe8 && image[poll + 80] == 0xe8 && image[end_ - 5] == 0xe8 && flag_ < 0x1000, __LINE__, "the scene and its poll have the known form");
        original_.assign(image + begin_, image + end_);
    }
    // One frame, with or without a button held and with the logos over or not.
    Frame Run(bool held, bool finished = false) {
        const uint32_t kept_from[] = {query_, getter_};
        std::vector<std::vector<uint8_t>> kept;
        for (const uint32_t at : kept_from) kept.emplace_back(game_.Image() + at, game_.Image() + at + 12);
        std::vector<uint8_t> jump{0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
        const uint64_t host = reinterpret_cast<uint64_t>(&QueriedPlayer);
        std::memcpy(&jump[2], &host, 8);
        std::memcpy(game_.Image() + query_, jump.data(), jump.size());
        game_.Image()[getter_] = 0xc3;

        std::array<uint64_t, 16> functions;
        functions.fill(reinterpret_cast<uint64_t>(&ChangedState));
        std::array<uint64_t, 64> scene{};
        scene[0] = reinterpret_cast<uint64_t>(functions.data());
        const uint16_t state = kWaiting;
        std::memcpy(reinterpret_cast<uint8_t*>(scene.data()) + 0x16, &state, 2);
        std::vector<uint64_t> layout(0x1008 / 8);
        const uint32_t flags = finished ? ~0u : 0;
        std::memcpy(reinterpret_cast<uint8_t*>(layout.data()) + flag_, &flags, 4);
        GuestState registers = WideGame::Registers();
        registers.rbx = reinterpret_cast<uint64_t>(scene.data());
        registers.r15 = reinterpret_cast<uint64_t>(layout.data());
        const std::array<uint64_t, 64> scene_before = scene;
        const std::vector<uint64_t> layout_before = layout;
        pressing = held;
        seen = {};
        const GuestState after = game_.RunUntil(begin_, end_, registers);
        CHECK(after.rbx == registers.rbx && after.r15 == registers.r15 && scene == scene_before && layout == layout_before);
        for (size_t i = 0; i < std::size(kept_from); ++i) std::memcpy(game_.Image() + kept_from[i], kept[i].data(), kept[i].size());
        return seen;
    }
    bool Original() const { return std::equal(original_.begin(), original_.end(), game_.Image() + begin_); }
    uint32_t call() const { return call_; }
    uint32_t begin() const { return begin_; }

private:
    uint32_t Word(uint32_t at) const {
        uint32_t value;
        std::memcpy(&value, game_.Image() + at, 4);
        return value;
    }
    WideGame& game_;
    uint32_t call_ = 0, begin_ = 0, end_ = 0, flag_ = 0, query_ = 0, getter_ = 0;
    std::vector<uint8_t> original_;
};

// The other features in the same image, in the loader's order; all of it is undone in the end.
class Features {
public:
    explicit Features(WideGame& game) : game_(game), before_(game.Image(), game.Image() + game.ImageSize()) {}
    ~Features() { Undo(); }
    Features(const Features&) = delete;
    Features& operator=(const Features&) = delete;
    int SkipIntro(size_t room = ~size_t(0)) {
        return skip_intro_install(game_.Image(), game_.ImageSize(), game_.Entry(), game_.form.build, game_.OtherStubs().first, std::min(room, skip_intro_stub_bytes()));
    }
    int ExitGame() {
        const auto [stubs, room] = game_.OtherStubs();
        Require(skip_intro_stub_bytes() + exit_game_stub_bytes() <= room, __LINE__, "the stubs of the other features fit");
        return exit_game_install(game_.Image(), game_.ImageSize(), game_.Entry(), game_.form.build, stubs + skip_intro_stub_bytes(), exit_game_stub_bytes());
    }
    void Undo() {
        exit_game_reset();
        skip_intro_claim();
        std::memcpy(game_.Image(), before_.data(), before_.size());
    }
    bool Undone() const { return !std::memcmp(game_.Image(), before_.data(), before_.size()); }

private:
    WideGame& game_;
    const std::vector<uint8_t> before_;
};

// Every one of the nine builds, with its own boot image.
void InEveryBuild(const std::function<void(const GameBuild& build, WideGame& game)>& run) {
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build), boot = BootOf(key);
        const About about(key);
        if (boot.empty()) {
            ++missing;
            continue;
        }
        WideGame game(WideFormOf(CodeBuildKey(build)), &boot);
        run(build, game);
    }
    MissingImages(missing, SupportedBuilds().size());
}

// What the scene does by itself: it waits for a button or for the logos to end.
void AskOriginalFlow(LogoScene& logo) {
    for (int frame = 0; frame < 3; ++frame) CHECK(logo.Run(false) == kPollsAndStays);
    const Frame pressed = logo.Run(true);
    CHECK(pressed.queries == 1 && pressed.changes == 1 && pressed.state == kWaiting + 1);
    CHECK(logo.Run(false, true) == kNobodyAsked);
}
// With the setting on the first frame leaves the logos, once; whatever polls again later gets the player's own answer.
Problems SkipProblems(LogoScene& logo) {
    Problems problems;
    if (logo.Run(false) != kNobodyAsked) problems.insert("the first frame does not leave the logos");
    for (int frame = 0; frame < 3; ++frame) {
        if (logo.Run(false) != kPollsAndStays) problems.insert("a later poll is answered too");
    }
    const Frame pressed = logo.Run(true);
    if (pressed.changes != 1 || pressed.queries != 1) problems.insert("the player's button is lost");
    return problems;
}

void Off() {
    InEveryBuild([](const GameBuild&, WideGame& game) {
        LogoScene logo(game);
        AskOriginalFlow(logo);
        Features features(game);
        REQUIRE(game.Install({3440, 1440}));
        CHECK(features.ExitGame() == 1);
        CHECK(logo.Original());
        AskOriginalFlow(logo);
    });
}

void On() {
    InEveryBuild([](const GameBuild& build, WideGame& game) {
        LogoScene logo(game);
        Features features(game);
        REQUIRE(game.Install({3440, 1440}));
        REQUIRE(features.SkipIntro() == 1);
        CHECK(features.ExitGame() == 1);
        CHECK(!logo.Original());
        Expect("the setting on", SkipProblems(logo));
        skip_intro_arm();
        CHECK(logo.Run(false, true) == kNobodyAsked); // logos over before the first poll
        CHECK(skip_intro_claim() == 1);
        std::printf("coverage: Skip Intro in the game's own scene | %s\n", BuildKey(build).c_str());
    });
}

void Again() {
    InEveryBuild([](const GameBuild&, WideGame& game) {
        LogoScene logo(game);
        Features features(game);
        for (int start = 0; start < 2; ++start) {
            REQUIRE(features.SkipIntro() == 1);
            const std::vector<uint8_t> hooked(game.Image(), game.Image() + game.ImageSize());
            CHECK(features.SkipIntro() == 0); // over its own hook nothing is written
            CHECK(!std::memcmp(hooked.data(), game.Image(), hooked.size()));
            Expect("installed again", SkipProblems(logo));
            features.Undo();
            CHECK(logo.Original() && features.Undone());
            AskOriginalFlow(logo);
        }
    });
}

// An installation that cannot be whole leaves the scene as the game has it.
void Refused() {
    InEveryBuild([](const GameBuild&, WideGame& game) {
        LogoScene logo(game);
        Features features(game);
        CHECK(features.SkipIntro(16) == 0);
        CHECK(features.Undone() && skip_intro_claim() == 0);
        AskOriginalFlow(logo);
        game.Image()[logo.begin() + 1] ^= 0x10;
        const std::vector<uint8_t> damaged(game.Image(), game.Image() + game.ImageSize());
        CHECK(features.SkipIntro() == 0);
        CHECK(!std::memcmp(damaged.data(), game.Image(), damaged.size()) && skip_intro_claim() == 0);
    });
}

// ------------------------------------------------------------------------------ the title after it ---

using Queued = std::vector<Matrix>;
Queued Compose(WideGame& game, const SpriteFile& sprites, std::string_view part, size_t moments, Problems& problems, TsrSize target) {
    Queued all;
    for (const SpriteFile::Shown& shown : sprites.Layers(part, 2, moments)) {
        const Matrix queued = game.Queue(sprites.file(), sprites.Around(shown.element), shown.matrix, shown.opacity);
        const SpriteFile::Content content = sprites.ContentOf(shown.element);
        const bool veil = content.all && content.plain == content.all && Whole(SpriteFile::Extent(shown.element, shown.matrix), 956, 536);
        if (veil && !Whole(SpriteFile::Extent(shown.element, queued), Across(target) - 0.5, Up(target) - 0.5)) problems.insert(shown.part + ": a fade leaves the sides uncovered");
        if (!veil && !Same(queued, shown.matrix)) problems.insert(shown.part + ": moved or resized");
        all.push_back(queued);
    }
    return all;
}

// The first title screen, its fades and its menu of three rows are the same with and without the logos skipped.
void TitleAfterLogos() {
    std::string missing;
    InEveryBuild([&](const GameBuild& build, WideGame& game) {
        for (const TextLanguage& language : TextLanguagesOf(&build)) {
            const About about(std::string(language.key));
            const official::Found found = official::Find(build, "GUI/title.mbs", {language.key});
            if (found.bytes.empty()) {
                missing += BuildKey(build) + " " + std::string(language.key) + ": " + found.why + "; ";
                continue;
            }
            const Patched patched = PatchLayout(LabelsOf(language.key), found.bytes);
            REQUIRE(patched.status == EXIT_GAME_PATCHED);
            const SpriteFile sprites(patched.bytes);
            LogoScene logo(game);
            for (const TsrSize target : {TsrSize{3440, 1440}, TsrSize{5120, 1440}}) {
                const About shape(Named(target));
                std::array<std::vector<Queued>, 2> with;
                Problems problems;
                for (const bool skipped : {false, true}) {
                    Features features(game);
                    REQUIRE(game.Install(target));
                    CHECK(features.ExitGame() == 1);
                    if (skipped) REQUIRE(features.SkipIntro() == 1);
                    CHECK(logo.Run(!skipped).changes == 1);
                    game.Take(target);
                    for (const char* part : {"title_00", "title_01", "title_02", "NEW_GAME_P0", "LOAD_GAME_P0", "EXTRA_GAME_P0"}) {
                        with[skipped].push_back(Compose(game, sprites, part, part[0] == 't' ? 4 : 1, problems, target));
                        CHECK(!with[skipped].back().empty());
                    }
                    game.Remove();
                }
                Expect("title", problems);
                CHECK(with[0] == with[1]);
            }
        }
    });
    if (!missing.empty()) Skip("title layouts not here: " + missing);
}

// Hooks that do the wrong thing in place of the port's, in the real scene.
void Defects() {
    InEveryBuild([](const GameBuild&, WideGame& game) {
        LogoScene logo(game);
        Features features(game);
        const auto instead = [&](std::array<uint8_t, 5> code) {
            features.Undo();
            std::memcpy(game.Image() + logo.call(), code.data(), code.size());
            return SkipProblems(logo);
        };
        CHECK(instead({0xb8, 1, 0, 0, 0}).contains("a later poll is answered too"));                // always pressed
        const Problems never = instead({0xb8, 0, 0, 0, 0});                                        // never pressed
        CHECK(never.contains("the first frame does not leave the logos") && never.contains("the player's button is lost"));
        features.Undo();
        CHECK(SkipProblems(logo).contains("the first frame does not leave the logos"));            // not installed
        REQUIRE(features.SkipIntro() == 1);
        skip_intro_claim();
        CHECK(SkipProblems(logo).contains("the first frame does not leave the logos"));            // installed, never armed
    });
}

constexpr Scenario kScenarios[] = {
    {970, "the setting off: the logo scene of every build waits as the game made it", Off},
    {971, "the setting on: the first frame leaves the logos, once, beside True Ultrawide and Exit Game", On},
    {972, "installed again after its removal, and never twice", Again},
    {973, "no room for the hook, or other code: the scene stays the game's own", Refused},
    {974, "the first title screen, its fades and three rows are the same after skipped logos", TitleAfterLogos},
    {975, "counterproof: a hook that always or never answers, is missing or not armed", Defects},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("Skip Intro scene", argc, argv); }
