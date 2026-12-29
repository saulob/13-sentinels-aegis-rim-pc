// Issue 1: the places in the game's code that True Ultrawide and True Aspect Ratio change, in the nine supported builds. Each
// build is tried on a made-up image and on its real boot image where that is here: found, changed, the picture that comes
// out, and put back. The rest damages images and has to be refused with nothing written. Nothing of the game starts.
#include "edition_lab.h"
#include "wide_lab.h"
#include "announced.h"

#include "cheat_hooks.h"
#include "cheat_sites.h"
#include "cheats.h"
#include "log_scrubber.h"
#include "lzcnt_compat.h"
#include "menu_buttons.h"
#include "settings.h"
#include "tsr_launcher.h"

using namespace edition;

namespace {

constexpr const char* kBuildKeys[] = {"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19610-1.02", "CUSA19620-1.00", "CUSA19620-1.01",
                                      "CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04", "CUSA18093-1.00"};
constexpr char kMain[] = "CUSA19610-1.02";
constexpr TsrSize kTarget{2580, 1080};

const GameBuild& Supported(std::string_view key) {
    for (const GameBuild& build : SupportedBuilds()) {
        if (BuildKey(build) == key) {
            return build;
        }
    }
    throw std::runtime_error("not a supported build: " + std::string(key));
}

// ------------------------------------------------------------------ each build ---

void Works(WideGame& game, const GameBuild& build) {
    const Shot original = OriginalShot(game);
    CHECK(Compare(original, original).empty());
    CHECK(game.Untouched());
    for (const TsrSize target : {TsrSize{2560, 1080}, {2580, 1080}, {3840, 1080}, {1920, 1200}, {1920, 1536}}) {
        const About about(std::to_string(target.width) + "x" + std::to_string(target.height));
        REQUIRE(game.Install(target));
        for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
            const WideSiteFound& found = game.Site(WideSite(site));
            CHECK(found.right && (site >= WIDE_SITE_FIRST_CONSTANT || !found.offset || game.image()[found.offset] == 0xe9));
        }
        const Shot shot = game.Take(target);
        const Problems problems = Compare(original, shot);
        const About wrong("wrong: " + Shown(problems));
        CHECK(problems.empty());
        const float across = float(std::max(540 * Shape(target), 960.0)), up = float(std::max(960 / Shape(target), 540.0));
        const Corners whole{{{{-960, 540}, {960, -540}}}};
        for (const Corners& filled : {game.Fill(WIDE_SITE_FILL, whole, 2), game.Draw(WIDE_SITE_COPY_0, whole), game.Draw(WIDE_SITE_COPY_4, whole)}) {
            CHECK(Near(filled.at[0][0], -across, 0.2) && Near(filled.at[1][0], across, 0.2) && Near(filled.at[0][1], up, 0.2) && Near(filled.at[1][1], -up, 0.2));
        }
        CHECK(game.Covers({WideGame::kInterfacePass}) && !game.Covers({game.form.first_world_pass}));
        CHECK(game.Covers({game.form.first_world_pass - 1}));
        for (int which = 0; game.real && which < kConversions; ++which) {
            const Point person{1700, 200, -2500};
            game.Take(target);
            const Point there = game.ToInterface(person, which);
            const Pixel name = PixelOf(shot.hud, {there.x, there.y, 0}, target), body = PixelOf(shot.world, person, target);
            CHECK(Near(name.x, body.x, 0.05) && Near(name.y, body.y, 0.05));
        }
        game.Remove();
        CHECK(game.Untouched());
    }
    if (game.real) {
        char error[200] = "";
        CHECK(tsr_check_resolution(game.image(), game.size(), build.resolution_sites.data(), build.resolution_sites.size(), error, sizeof(error)));
        REQUIRE(game.Install(kTarget)); // the sizes of the render target are other places
        CHECK(tsr_check_resolution(game.image(), game.size(), build.resolution_sites.data(), build.resolution_sites.size(), error, sizeof(error)));
        game.Remove();
    }
}
void SupportedBuild(const char* key, int places) {
    const GameBuild& build = Supported(key);
    const std::string code = CodeBuildKey(build);
    CHECK(wide_view_known(code.c_str()) && wide_view_site_count(code.c_str()) == places && build.resolution_sites.size() == 12);
    const WideForm& form = WideFormOf(code);
    size_t missing = 0;
    for (const bool real : {false, true}) {
        const About opening(real ? "real image" : "made-up image");
        const std::string boot = real ? BootOf(key) : "";
        if (real && boot.empty()) {
            ++missing;
            continue;
        }
        WideGame game(form, real ? &boot : nullptr);
        const About about("this game", [&] { return game.State(); });
        Works(game, build);
    }
    MissingImages(missing, 1);
}

void AlternateEurope() {
    const GameBuild& europe = LabBuild("CUSA19620-1.01");
    REQUIRE(europe.alternate_eboots.size() == 1);
    for (const size_t packaging : {size_t(0), size_t(1)}) {
        const FileIdentity found = Identify(LabEboot(europe, packaging), europe);
        CHECK(found.accepted() && found.build == &europe && found.packaging == packaging);
        CHECK(wide_view_known(CodeBuildKey(*found.build).c_str()));
    }
}
void EquivalentExecutable() {
    for (const char* key : kBuildKeys) {
        const About about(key);
        const GameBuild& lab = LabBuild(key);
        const FileIdentity found = Identify(LabEboot(lab, "another signature"), lab);
        CHECK(found.kind == FileKind::kEquivalent && found.build == &lab && wide_view_known(CodeBuildKey(*found.build).c_str()));
    }
}

// ------------------------------------------------------------- damaged images ---

constexpr uint8_t kFiller = 0xaa;
// An image nothing of which runs, with room for the hooks behind it.
struct Copy {
    explicit Copy(const WideGame& game) : bytes(game.original()), size(game.size()), entry(game.entry()), build(game.form.build), game_(game) {
        bytes.resize(size + wide_view_stub_bytes(), kFiller);
    }
    ~Copy() { wide_view_remove(bytes.data()); }
    Copy(const Copy&) = delete;
    Copy& operator=(const Copy&) = delete;

    WideViewLocate Locate() { return wide_view_locate(bytes.data(), size, build, sites.data(), why, sizeof(why)); }
    bool Install(const char* as) {
        return wide_view_install(bytes.data(), size, entry, as, kTarget.width, kTarget.height, bytes.data() + size, wide_view_stub_bytes(), why, sizeof(why)) == 1;
    }
    void Refuses(const char* as) {
        const std::vector<uint8_t> before = bytes;
        CHECK(!Install(as) && *why && bytes == before);
    }

    std::vector<uint8_t> bytes;
    uint64_t size, entry;
    const char* build;
    std::array<WideSiteFound, WIDE_SITE_COUNT> sites{};
    char why[200] = "";

private:
    std::string State() const {
        std::string text = Text("copy of the %s image of %s (%s), not run\nthe port says: ", game_.real ? "real" : "synthetic", build, game_.form.region) +
                           (*why ? why : "nothing") + "\n";
        const std::vector<Span> changed = Differences(game_.original().data(), bytes.data(), size, 8);
        if (!changed.empty()) {
            const auto [from, to] = changed.front();
            text += std::to_string(changed.size()) + Text(" places changed, the first at 0x%x: ", from) + HexOf(&game_.original()[from], to - from) + " is now " +
                    HexOf(&bytes[from], to - from) + "\n";
        }
        return text;
    }

    const WideGame& game_;
    const About about_{"this copy", [this] { return State(); }};
};
WideGame& MadeUp(const char* build = kMain) { return *GameOf(WideFormOf(build), false); }

// Every place of two builds of different ages, one at a time.
template <typename Run> void ForEachPlace(Run&& run) {
    for (const char* build : {kMain, "CUSA10602-1.00"}) {
        WideGame& game = MadeUp(build);
        for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
            const WideSnippet code = WideCode(build, WideSite(site));
            if (code.bytes.empty()) {
                continue;
            }
            const About about(std::string(build) + ", " + wide_site_name(WideSite(site)));
            Copy copy(game);
            REQUIRE(copy.Locate() == WIDE_VIEW_FOUND);
            run(copy, WideSite(site), code, game.At(WideSite(site)) - uint32_t(code.site));
        }
    }
}

void UnknownBuild() {
    for (const char* build : {static_cast<const char*>(nullptr), "", "CUSA19610", "CUSA19610-1.03", "CUSA99999-1.00", "cusa19610-1.02"}) {
        const About about(build ? build : "no build");
        CHECK(!wide_view_known(build) && wide_view_site_count(build) == 0 && !wide_view_layout(build) && !wide_site_code(build, WIDE_SITE_FILL));
        for (const WideForm& form : kWideForms) { // the right code is no reason to change it
            Copy copy(MadeUp(form.build));
            copy.Refuses(build);
            CHECK(Has(copy.why, "not a verified game build"));
        }
    }
    for (const WideForm& image : kWideForms) { // nor is the name of a build with other code
        for (const WideForm& named : kWideForms) {
            if (image.build != named.build) {
                const About about(std::string(image.build) + " taken for " + named.build);
                Copy copy(MadeUp(image.build));
                copy.Refuses(named.build);
            }
        }
    }
}
void AsiaVersion102() {
    CHECK(std::none_of(SupportedBuilds().begin(), SupportedBuilds().end(), [](const GameBuild& build) { return BuildKey(build) == kAsia102; }));
    CHECK(!wide_view_known(kAsia102));
    Copy copy(MadeUp("CUSA18093-1.00"));
    copy.Refuses(kAsia102);
    const BuildSurvey survey = SurveyOf(TheEdition());
    CHECK(Is(survey, kSurveyWideView, SurveyState::kMatched)); // its made-up code looks right
    CHECK(HasLine(Diagnose(TheEdition()).lines, "  a match is evidence for adding support, not support"));
}
void AbsentSignature() {
    ForEachPlace([](Copy& copy, WideSite site, const WideSnippet& code, uint32_t start) {
        std::fill_n(copy.bytes.begin() + start, code.bytes.size(), uint8_t(0xcc));
        CHECK(copy.Locate() == WIDE_VIEW_MISMATCH && !copy.sites[site].right && Has(copy.why, "code differs"));
        copy.Refuses(copy.build);
    });
}
void DuplicatedSignature() {
    ForEachPlace([](Copy& copy, WideSite site, const WideSnippet& code, uint32_t start) {
        constexpr uint32_t kFree = 0x6f0000;
        std::copy_n(copy.bytes.begin() + start, code.bytes.size(), copy.bytes.begin() + kFree);
        CHECK(copy.Locate() == WIDE_VIEW_MISMATCH && !copy.sites[site].right && Has(copy.why, "more than once"));
        copy.Refuses(copy.build);
    });
}
void ChangedSignature() {
    ForEachPlace([](Copy& copy, WideSite site, const WideSnippet& code, uint32_t start) {
        const std::vector<uint8_t> whole = copy.bytes;
        for (size_t at = 0; at < code.bytes.size(); at += 3) { // any of its fixed bytes
            if (code.exact[at]) {
                copy.bytes[start + at] ^= 0x10;
                CHECK(copy.Locate() == WIDE_VIEW_MISMATCH && !copy.sites[site].right);
                copy.bytes[start + at] ^= 0x10;
            }
        }
        if (site < WIDE_SITE_COPY_0) {
            return;
        }
        // The instruction is right and leads somewhere else.
        const uint32_t end = start + uint32_t(code.site + code.site_length);
        int32_t displacement;
        std::memcpy(&displacement, &copy.bytes[end - 4], 4);
        const auto lead = [&](int64_t target) {
            const int32_t there = int32_t(target - end);
            std::memcpy(&copy.bytes[end - 4], &there, 4);
        };
        lead(int64_t(copy.size) + 0x100);
        CHECK(copy.Locate() == WIDE_VIEW_MISMATCH && Has(copy.why, "outside the image"));
        lead(-0x100);
        CHECK(copy.Locate() == WIDE_VIEW_MISMATCH && Has(copy.why, "outside the image"));
        if (site != WIDE_SITE_LIMIT_FOV) {
            lead(int64_t(end) + displacement + 0x10);
            CHECK(copy.Locate() == WIDE_VIEW_MISMATCH && Has(copy.why, site >= WIDE_SITE_FIRST_CONSTANT ? "reads another constant" : "calls another function"));
        }
        copy.Refuses(copy.build);
        std::memcpy(&copy.bytes[end - 4], &displacement, 4);
        if (site >= WIDE_SITE_FIRST_CONSTANT) { // the constant is not the one of a 16:9 picture
            const float other = 1000;
            std::memcpy(&copy.bytes[size_t(int64_t(end) + displacement)], &other, 4);
            CHECK(copy.Locate() == WIDE_VIEW_MISMATCH && Has(copy.why, "reads another constant"));
            copy.bytes = whole;
        }
        CHECK(copy.bytes == whole && copy.Locate() == WIDE_VIEW_FOUND);
    });
}
void CutImage() {
    ForEachPlace([](Copy& copy, WideSite, const WideSnippet& code, uint32_t start) {
        for (const size_t size : {size_t(start), start + code.bytes.size() - 1}) {
            const std::vector<uint8_t> cut(copy.bytes.begin(), copy.bytes.begin() + std::ptrdiff_t(size));
            CHECK(wide_view_locate(cut.data(), cut.size(), copy.build, nullptr, nullptr, 0) == WIDE_VIEW_MISMATCH);
        }
    });
    for (const size_t size : {size_t(0), size_t(1), size_t(16)}) {
        const std::vector<uint8_t> cut(size + 1, uint8_t(0x55));
        CHECK(wide_view_locate(cut.data(), size, kMain, nullptr, nullptr, 0) == WIDE_VIEW_MISMATCH);
    }
}
void MovedSignature() {
    ForEachPlace([](Copy& copy, WideSite site, const WideSnippet& code, uint32_t start) {
        const std::vector<uint8_t> bytes(copy.bytes.begin() + start, copy.bytes.begin() + start + std::ptrdiff_t(code.bytes.size()));
        std::fill_n(copy.bytes.begin() + start, code.bytes.size(), uint8_t(0xcc));
        std::copy(bytes.begin(), bytes.end(), copy.bytes.begin() + 0x6f0000);
        CHECK(copy.Locate() == WIDE_VIEW_MISMATCH && !copy.sites[site].right);
        copy.Refuses(copy.build);
    });
}

// ----------------------------------------------------- with the port's other patches ---

using Range = std::pair<uint32_t, uint32_t>;
bool Meet(const Range& a, const Range& b) { return a.first < b.second && b.first < a.second; }
std::vector<Range> Places(const WideGame& game) {
    std::vector<Range> places;
    for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
        if (const WideSiteFound& found = game.Site(WideSite(site)); found.offset) {
            places.emplace_back(found.offset, found.offset + found.length);
        }
    }
    return places;
}
void InstallCheats(Guest& guest, const char* key) {
    cheats_start(nullptr);
    CHECK(cheat_sites_install(guest.image(), guest.size, guest.entry, key, guest.stubs(), kStubRoom) == CHEAT_COUNT);
    static constexpr CheatLayout kNowhere{};
    static constexpr CheatRegisters kNone{};
    const CheatGame nothing{&kNowhere, &kNone, nullptr, 0, nullptr, nullptr};
    cheat_hooks_configure(&nothing);
}
void InstallLzcnt(Guest& guest, const char*) {
    CHECK(lzcnt_compat_install(guest.image(), guest.size, guest.entry, guest.stubs(), kStubRoom, nullptr) == LZCNT_COMPAT_OK);
}
void InstallIntro(Guest& guest, const char* key) { CHECK(InstallSkipIntro(guest, key)); }
void InstallExit(Guest& guest, const char* key) { CHECK(InstallExitGame(guest, key)); }
void InstallThumbnails(Guest& guest, const char* key) { CHECK(InstallReadback(guest, key)); }
void InstallSizes(Guest& guest, const char* key) { CHECK(InstallResolution(guest, key) == 1); }

struct Patch {
    const char* name;
    void (*install)(Guest&, const char*);
};
constexpr Patch kSizes{"Render Resolution", InstallSizes}, kIntro{"Skip Intro", InstallIntro}, kExit{"Exit Game", InstallExit},
    kThumbnails{"save thumbnails", InstallThumbnails}, kCheats{"cheats", InstallCheats}, kLzcnt{"CPU compatibility", InstallLzcnt};

// Another feature of the port changes other bytes of the real image, and both work whichever comes first.
void Beside(std::initializer_list<Patch> others) {
    size_t missing = 0;
    for (const WideForm& form : kWideForms) {
        const About about(form.build);
        const std::string boot = BootOf(form.build);
        const WideGame* const game = GameOf(form, true);
        if (!game) {
            ++missing;
            continue;
        }
        const std::vector<Range> places = Places(*game);
        for (const Patch& other : others) {
            Guest guest = *OpenGuest(boot);
            const std::vector<uint8_t> before = guest.bytes;
            char why[200] = "";
            std::string shared;
            const About both(other.name, [&] { return "the port says: " + std::string(*why ? why : "nothing") + "\nshared places:" + (shared.empty() ? " none" : shared); });
            other.install(guest, form.build);
            const std::vector<Span> changed = Differences(before.data(), guest.bytes.data(), guest.size);
            for (const auto& [from, to] : changed) {
                if (std::ranges::any_of(places, [&](const Range& place) { return Meet(place, {from, to}); })) {
                    shared += Text(" 0x%x", from);
                }
            }
            CHECK(!changed.empty() && shared.empty());
            CHECK(wide_view_locate(guest.image(), guest.size, form.build, nullptr, why, sizeof(why)) == WIDE_VIEW_FOUND);
            CHECK(wide_view_install(guest.image(), guest.size, guest.entry, form.build, kTarget.width, kTarget.height,
                                    guest.stubs() + kStubRoom - wide_view_stub_bytes(), wide_view_stub_bytes(), why, sizeof(why)) == 1);
            wide_view_remove(guest.image());
        }
    }
    MissingImages(missing, std::size(kWideForms));
}
void NoOverlap() {
    for (const char* key : kBuildKeys) {
        const About about(key);
        const GameBuild& build = Supported(key);
        std::vector<Range> places = Places(MadeUp(WideFormOf(CodeBuildKey(build)).build));
        for (const TsrResolutionSite& site : build.resolution_sites) {
            places.emplace_back(site.offset, site.offset + site.opcode_length + 4u);
        }
        std::sort(places.begin(), places.end());
        for (size_t i = 1; i < places.size(); ++i) {
            CHECK(!Meet(places[i - 1], places[i]));
        }
    }
    Beside({kSizes, kIntro, kExit, kThumbnails, kCheats, kLzcnt});
}

// -------------------------------------------------------------- all or nothing ---

void PartialInstall() {
    ForEachPlace([](Copy& copy, WideSite site, const WideSnippet& code, uint32_t start) {
        copy.bytes[start + code.site] ^= 1; // one of them is not right
        const std::vector<uint8_t> before = copy.bytes;
        CHECK(!copy.Install(copy.build) && copy.bytes == before);
        CHECK(std::all_of(copy.bytes.begin() + std::ptrdiff_t(copy.size), copy.bytes.end(), [](uint8_t byte) { return byte == kFiller; }));
        CHECK(copy.Locate() == WIDE_VIEW_MISMATCH && !copy.sites[site].right);
        copy.bytes[start + code.site] ^= 1;
        CHECK(copy.Install(copy.build) && !*copy.why);
    });
}
void Rollback() {
    for (const WideForm& form : kWideForms) {
        const About about(form.build);
        Copy copy(MadeUp(form.build));
        const std::vector<uint8_t> image(copy.bytes.begin(), copy.bytes.begin() + std::ptrdiff_t(copy.size));
        const auto original = [&] { return std::equal(image.begin(), image.end(), copy.bytes.begin()); };
        REQUIRE(copy.Install(form.build));
        CHECK(!original());
        const std::vector<uint8_t> installed = copy.bytes;
        CHECK(!copy.Install(form.build) && copy.bytes == installed); // a second time finds its own changes
        std::vector<uint8_t> other(image);
        wide_view_remove(other.data());
        wide_view_remove(nullptr);
        CHECK(other == image && copy.bytes == installed);
        wide_view_remove(copy.bytes.data());
        CHECK(original());
        wide_view_remove(copy.bytes.data());
        CHECK(original() && copy.Install(form.build));
    }
    // As the loader does it when the size of the render target cannot be set afterwards.
    const GameBuild& build = Supported(kMain);
    Copy copy(MadeUp());
    for (const TsrResolutionSite& site : build.resolution_sites.subspan(1)) {
        std::memcpy(&copy.bytes[site.offset], site.opcode, site.opcode_length);
        std::memcpy(&copy.bytes[site.offset + site.opcode_length], &site.value, 4);
    }
    const std::vector<uint8_t> before(copy.bytes.begin(), copy.bytes.begin() + std::ptrdiff_t(copy.size));
    REQUIRE(copy.Install(kMain));
    const TsrResolution wanted{"", "", kTarget.width, kTarget.height, 0};
    char error[200] = "";
    CHECK(!tsr_apply_resolution(copy.bytes.data(), copy.size, build.resolution_sites.data(), build.resolution_sites.size(), &wanted, error, sizeof(error)) && *error);
    wide_view_remove(copy.bytes.data());
    CHECK(std::equal(before.begin(), before.end(), copy.bytes.begin()));
}

// ------------------------------------------------------------- the other features ---

struct Ini {
    TempFolder temp;
    fs::path file = temp.path() / "user" / "tsr.ini";
    explicit Ini(std::string_view text) { Write(file, text); }
    std::string path() const { return Utf8(file); }
};
constexpr char kUltrawide[] = "display_aspect = 21:9\ntrue_ultrawide = 1\n";
TsrView ViewIn(const Ini& ini) {
    TsrViewChoice choice{};
    tsr_view_choice(ini.path().c_str(), &choice);
    return tsr_view_select(&choice, &tsr_resolutions[0], {3440, 1440}, {});
}
// Neither changes what the other does: read at the start, saved by the launcher, turned off again.
void OtherSettings(std::string_view others) {
    const Ini alone(others), both(std::string(others) + kUltrawide);
    CHECK(ViewIn(alone).kind == TSR_ASPECT_NONE);
    CHECK(ViewIn(both).kind == TSR_ASPECT_WIDER && ViewIn(both).target.width == 2580);
    CHECK(tsr_skip_intro(alone.path().c_str()) == tsr_skip_intro(both.path().c_str()));
    CHECK(tsr_japanese_menu_buttons(alone.path().c_str()) == tsr_japanese_menu_buttons(both.path().c_str()));
    std::array<int, CHEAT_COUNT> before{}, after{};
    tsr_cheats(alone.path().c_str(), before.data());
    tsr_cheats(both.path().c_str(), after.data());
    CHECK(before == after);
    LauncherSettings settings(both.file);
    settings.Set(kTrueUltrawideKey, "0");
    CHECK(settings.Save() && ViewIn(both).kind == TSR_ASPECT_NONE);
    const std::string text = Read(both.file);
    for (size_t at = 0; at < others.size();) {
        const size_t end = others.find('\n', at);
        CHECK(Has(text, others.substr(at, end - at)));
        at = end + 1;
    }
}
void MenuButtons() {
    const Ini ini(std::string("japanese_menu_buttons = 1\n") + kUltrawide);
    CHECK(tsr_japanese_menu_buttons(ini.path().c_str()) == 1 && ViewIn(ini).kind == TSR_ASPECT_WIDER);
    OtherSettings("japanese_menu_buttons = 1\n");
}
void Cheats() {
    OtherSettings("cheat_infinite_health = 1\ncheat_damage_multiplier = 25\n");
    Beside({kCheats});
}
void SkipIntro() {
    OtherSettings("skip_intro = 1\n");
    Beside({kIntro, kExit});
}
void Diagnosis() {
    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    CHECK(HasLine(lines, "  Ultrawide and Aspect Ratio: MATCHED: every site is there once and they fit together; that they work here is not proven"));
    CHECK(Says(lines, "    projection: expected 1, found 1, first at 0x"));
    const Files changed = EditionGame([](FeatureCode& code) { code.Put(FeatureCode::kWide + MakeWideBlob("CUSA10602-1.04").sites[WIDE_SITE_MARKER], "cc"); });
    CHECK(Is(SurveyOf(changed), kSurveyWideView, SurveyState::kMissing) && Is(SurveyOf(changed), kSurveyCheats, SurveyState::kMatched));

    const auto line = [](const std::string& ini, const TsrView* view) {
        const Ini file(ini);
        const TsrRunSettings run{"label", 2580, 1080, "native", 0, nullptr, view};
        return SettingsSummary(LauncherSettings(file.file), &SupportedBuilds().front(), LanguagesOf({}, &SupportedBuilds().front()), &run);
    };
    const TsrView view = ViewIn(Ini(kUltrawide)), original = ViewIn(Ini("display_aspect = 21:9\n"));
    const std::string on = line(kUltrawide, &view);
    CHECK(Has(on, "Settings: Aspect Ratio 21:9 Ultrawide, True Ultrawide on, True Aspect Ratio off") && Has(on, "in effect for 3440:1440"));
    CHECK(Has(line("display_aspect = 21:9\n", &original), "original 16:9 picture (True Ultrawide is off)"));
    CHECK(Has(line("", nullptr), "Settings: Aspect Ratio 16:9 Original, True Ultrawide off, True Aspect Ratio off"));
    const std::string logged = "Aspect Ratio: True Ultrawide in effect, shape 3440:1440 of the display, 30 places of CUSA19610-1.02 set, "
                               "render target 2580x1080, 16:9 part 1920x1080\n";
    const PrivateFacts somebody{{"marina.silva"}, {"THEIR-PC"}, {"C:\\Users\\marina.silva"}, {"D:\\Games\\13S"}};
    CHECK(ScrubText(logged, somebody) == logged && ScrubText(on, somebody) == on); // a report keeps all of it
}
void SameOnBothSystems() {
    for (const char* file : {"src/wide_view.c", "src/wide_view.h", "launcher/aspect.c", "launcher/tsr_aspect.h", "launcher/aspect_rows.cpp", "gpu/shim/tsr_picture.h"}) {
        const About about(file);
        const std::string text = ReadWhole(SourceFolder() / file);
        CHECK(!text.empty() && !Has(text, "_WIN32") && !Has(text, "__linux__") && !Has(text, "__unix__"));
    }
    const std::string cmake = ReadWhole(SourceFolder() / "CMakeLists.txt"), launcher = ReadWhole(SourceFolder() / "launcher" / "CMakeLists.txt");
    CHECK(Has(cmake.substr(cmake.find("set(TSR_HOOK_SOURCES"), 400), "src/wide_view.c"));
    CHECK(Has(launcher, "add_library(tsr_launcher_core STATIC aspect.c ") && Has(launcher, "add_library(tsr_launcher STATIC aspect_rows.cpp "));
    CHECK(sizeof(WideSiteFound) == 8 && sizeof(TsrView) == sizeof(int) * 7 + 2 * sizeof(void*) + 4);
    CHECK(wide_view_stub_bytes() == size_t(WIDE_SITE_FIRST_CONSTANT) * guest_hook_stub_size() + 16 * size_t(WIDE_SITE_COUNT - WIDE_SITE_FIRST_CONSTANT));
}

// ------------------------------------------- the game's conversions in each build ---

void ConversionsOfEachBuild() {
    size_t missing = 0;
    for (const char* key : kBuildKeys) {
        const About opening(key);
        const std::string boot = BootOf(key);
        if (boot.empty()) {
            ++missing;
            continue;
        }
        WideGame game(WideFormOf(CodeBuildKey(Supported(key))), &boot);
        const About about("this game", [&] { return game.State(); });
        for (int which = 0; which < kConversions; ++which) {
            const Conversion conversion = FindConversion(game.image(), game.size(), game.form, which);
            const About found(conversion.problem);
            CHECK(conversion.problem.empty() && conversion.found.size() == (game.form.later ? 1 : 2));
        }
        for (const TsrSize target : {kFullHd, TsrSize{2580, 1080}, {3840, 1080}, {1920, 1200}, {1920, 1440}}) {
            const About picture(Named(target));
            REQUIRE((target.width == kFullHd.width && target.height == kFullHd.height) || game.Install(target));
            const Shot shot = game.Take(target);
            for (int which = 0; which < kConversions; ++which) {
                for (const Point& place : {Point{0, 0, -2500}, Point{-1700, 200, -2500}, Point{2100, -700, -2500}, Point{-300, 150, -700}, Point{5000, 2400, -9000}}) {
                    const Point there = game.ToInterface(place, which);
                    const double unit = 540 / (-place.z * std::tan(std::acos(-1.0) / 9));
                    CHECK(Near(there.x, place.x * unit, 1.5) && Near(there.y, place.y * unit, 1.5));
                    const Pixel marker = PixelOf(shot.hud, {there.x, there.y, 0}, target), object = PixelOf(shot.world, place, target);
                    CHECK(Near(marker.x, object.x, 0.05) && Near(marker.y, object.y, 0.05));
                }
            }
        }
        game.Remove();
        CHECK(game.Untouched());
    }
    MissingImages(missing, std::size(kBuildKeys));
}

// The real images, only read or damaged in a copy.
template <typename Run> void ForEachImage(Run&& run) {
    size_t missing = 0;
    for (const WideForm& form : kWideForms) {
        const About about(form.build);
        if (std::optional<Guest> guest = OpenGuest(BootOf(form.build))) {
            run(form, *guest);
        } else {
            ++missing;
        }
    }
    MissingImages(missing, std::size(kWideForms));
}
bool Refused(const Conversion& conversion, const WideForm& form, int which, std::string_view reason) {
    const About about(conversion.problem.empty() ? "it was accepted" : conversion.problem);
    const bool told = Has(conversion.problem, Text("conversion %d of %s, expected at 0x%x: ", which + 1, form.build, form.conversions[size_t(which)])) &&
                      Has(conversion.problem, Text("its code is there %zu times (", conversion.found.size())) && Has(conversion.problem, reason);
    CHECK(told);
    return told;
}
void ConversionOfAnotherBuild() {
    ForEachImage([](const WideForm& form, Guest& guest) {
        for (int which = 0; which < kConversions; ++which) {
            CHECK(FindConversion(guest.image(), guest.size, form, which).problem.empty());
            for (const WideForm& other : kWideForms) {
                if (&other == &form) {
                    continue;
                }
                const About about(std::string("the addresses of ") + other.build);
                WideForm wrong = form;
                wrong.conversions = other.conversions;
                CHECK(Refused(FindConversion(guest.image(), guest.size, wrong, which), wrong, which, "byte +0x"));
                CHECK(!FindConversion(guest.image(), guest.size, other, which).problem.empty());
            }
        }
    });
}
void ConversionBesideItsPlace() {
    ForEachImage([](const WideForm& form, Guest& guest) {
        for (int which = 0; which < kConversions; ++which) {
            REQUIRE(FindConversion(guest.image(), guest.size, form, which).problem.empty());
            for (const int beside : {-16, -1, 1, 4, 16}) {
                WideForm wrong = form;
                wrong.conversions[size_t(which)] += uint32_t(beside);
                CHECK(Refused(FindConversion(guest.image(), guest.size, wrong, which), wrong, which, "byte +0x"));
            }
            WideForm outside = form;
            outside.conversions[size_t(which)] = uint32_t(guest.size - 8);
            CHECK(Refused(FindConversion(guest.image(), guest.size, outside, which), outside, which, "outside the image"));
        }
    });
}
void ConversionNotFound() {
    ForEachImage([](const WideForm& form, Guest& guest) {
        constexpr size_t kCode = 72;
        const std::vector<uint8_t> whole = guest.bytes;
        const uint32_t elsewhere = uint32_t(guest.size - 0x1000);
        for (int which = 0; which < kConversions; ++which) {
            const uint32_t at = form.conversions[size_t(which)];
            const size_t first_call = form.later && which == 1 ? 29 : 27;
            const Conversion right = FindConversion(guest.image(), guest.size, form, which);
            REQUIRE(right.problem.empty());
            const auto refused = [&](std::string_view reason, size_t times) {
                const Conversion found = FindConversion(guest.image(), guest.size, form, which);
                CHECK(Refused(found, form, which, reason) && found.found.size() == times);
                guest.bytes = whole;
            };
            for (const size_t byte : {size_t(0), size_t(5), size_t(20), first_call - 1}) {
                guest.bytes[at + byte] ^= 0x10;
                refused(Text("byte +0x%zx at 0x%zx is %02x instead of %02x", byte, at + byte, unsigned(guest.bytes[at + byte]), unsigned(whole[at + byte])),
                        right.found.size() - 1);
            }
            std::copy_n(whole.begin() + at, kCode, guest.bytes.begin() + elsewhere);
            refused(Text("0x%x", elsewhere), right.found.size() + 1);
            guest.bytes[at + first_call] ^= 0x10;
            refused("it calls other functions", right.found.size());
            guest.bytes[right.passes + 34] ^= 0x10; // the size of a render pass
            refused("finds passes of", right.found.size());
        }
    });
}

// --------------------------------------------------- what the diagnosis counts ---

std::vector<int> TimesFound(const char* build, const std::vector<uint8_t>& image) {
    std::vector<int> times;
    for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
        const WideSnippet code = WideCode(build, WideSite(site));
        int found = 0;
        for (size_t at = 0; !code.bytes.empty() && at + code.bytes.size() <= image.size(); ++at) {
            size_t i = 0;
            while (i < code.bytes.size() && (!code.exact[i] || image[at + i] == code.bytes[i])) {
                ++i;
            }
            found += i == code.bytes.size();
        }
        times.push_back(found);
    }
    return times;
}
CodeSurvey SurveyOfImage(const uint8_t* image, uint64_t size) {
    CodeSurvey survey;
    wide_view_survey(image, size, &survey);
    return survey;
}
std::string Told(const CodeSurvey& survey) {
    std::string text = survey.validated ? "validated" : "not validated";
    for (size_t i = 0; i < survey.check_count; ++i) {
        const CodeCheck& check = survey.checks[i];
        text += std::string("; ") + check.name + Text(": expected %u, found %u, first at 0x%x", check.expected, check.found, check.offset);
    }
    return text + (*survey.problem ? std::string("; ") + survey.problem : "");
}
bool AllThereOnce(const CodeSurvey& survey) {
    return survey.validated && !*survey.problem && *survey.like &&
           std::all_of(survey.checks, survey.checks + survey.check_count, [](const CodeCheck& check) { return check.found == check.expected; });
}
const CodeCheck& TransitionsOf(const CodeSurvey& survey) {
    return *std::find_if(survey.checks, survey.checks + survey.check_count - 1, [](const CodeCheck& check) { return std::string_view(check.name) == "transitions"; });
}
void SharedInstructions() {
    for (const WideForm& form : kWideForms) {
        for (const Neighbours neighbours : {Neighbours::kTogether, Neighbours::kApart}) {
            const bool apart = neighbours == Neighbours::kApart;
            const WideBlob blob = MakeWideBlob(form.build, neighbours);
            const CodeSurvey survey = SurveyOfImage(blob.bytes.data(), blob.bytes.size());
            const About about(std::string(form.build) + (apart ? ", each place apart: " : ", as in the game: ") + Told(survey));
            // Written apart, the end of one cloud's code is found again in what was written for the cloud beside it.
            const std::set<int> twice = !apart ? std::set<int>{} : form.later ? std::set<int>{WIDE_SITE_CLOUD_0, WIDE_SITE_CLOUD_1, WIDE_SITE_CLOUD_4, WIDE_SITE_CLOUD_5}
                                                                              : std::set<int>{WIDE_SITE_CLOUD_0, WIDE_SITE_CLOUD_1};
            const std::vector<int> times = TimesFound(form.build, blob.bytes);
            for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
                const About place(wide_site_name(WideSite(site)) + std::string(", found ") + std::to_string(times[size_t(site)]) + " times");
                CHECK(times[size_t(site)] == (!blob.sites[size_t(site)] ? 0 : twice.contains(site) ? 2 : 1));
            }
            CHECK(TransitionsOf(survey).expected == 15 && TransitionsOf(survey).found == 15 + twice.size());
            CHECK(AllThereOnce(survey) == !apart);
        }
    }
}
Files EditionWith(const WideBlob& blob, const CodeChange& more = {}) {
    return EditionGame([&](FeatureCode& code) {
        code.Put(FeatureCode::kWide, Hex(blob.bytes.data(), blob.bytes.size()));
        if (more) {
            more(code);
        }
    });
}
constexpr char kLikeTheEdition[] = "CUSA10602-1.04";
void AmbiguousCode() {
    constexpr uint32_t kFree = FeatureCode::kWide + 0x800;
    const WideBlob blob = MakeWideBlob(kLikeTheEdition);
    REQUIRE(blob.bytes.size() < 0x700);
    CHECK(Is(SurveyOf(EditionWith(blob)), kSurveyWideView, SurveyState::kMatched));
    for (const WideSite site : {WIDE_SITE_PROJECTION, WIDE_SITE_FILL, WIDE_SITE_COPY_2, WIDE_SITE_MARKER, WIDE_SITE_LIMIT_SHAPE, WIDE_SITE_TILE_LEFT, WIDE_SITE_CLOUD_7}) {
        const About about(std::string("a second ") + wide_site_name(site));
        const WideSnippet code = WideCode(kLikeTheEdition, site);
        const uint32_t start = FeatureCode::kWide + blob.sites[site] - uint32_t(code.site);
        const BuildSurvey survey = SurveyOf(EditionWith(blob, [&](FeatureCode& image) { image.Copy(start, kFree, code.bytes.size()); }));
        CHECK(Is(survey, kSurveyWideView, SurveyState::kAmbiguous) && Is(survey, kSurveyCheats, SurveyState::kMatched));
        CHECK(BeginsWith(FeatureOf(survey, kSurveyWideView), "not told apart: "));
    }
    ForEachPlace([](Copy& copy, WideSite, const WideSnippet& code, uint32_t start) { // nor is one of them chosen where the build is known
        std::copy_n(copy.bytes.begin() + start, code.bytes.size(), copy.bytes.begin() + 0x6f0000);
        const CodeSurvey survey = SurveyOfImage(copy.bytes.data(), copy.size);
        CHECK(!survey.validated && !survey.range_count);
        copy.Refuses(copy.build);
    });
}
void MatchedForAReason() {
    for (const WideForm& form : kWideForms) {
        const WideGame& game = MadeUp(form.build);
        const CodeSurvey survey = SurveyOfImage(game.original().data(), game.size());
        const About about(std::string(form.build) + ", made-up image: " + Told(survey));
        CHECK(AllThereOnce(survey) && TransitionsOf(survey).found == 15 && survey.range_count == size_t(wide_view_site_count(form.build)));
    }
    ForEachImage([](const WideForm& form, Guest& guest) {
        const CodeSurvey survey = SurveyOfImage(guest.image(), guest.size);
        const About about("real image: " + Told(survey));
        CHECK(AllThereOnce(survey) && TransitionsOf(survey).found == 15 && survey.range_count == size_t(wide_view_site_count(form.build)));
        std::array<WideSiteFound, WIDE_SITE_COUNT> places{};
        REQUIRE(wide_view_locate(guest.image(), guest.size, form.build, places.data(), nullptr, 0) == WIDE_VIEW_FOUND);
        CHECK(TransitionsOf(survey).offset == places[WIDE_SITE_TILE_ROWS].offset);
    });
    CHECK(Is(SurveyOf(TheEdition()), kSurveyWideView, SurveyState::kMatched));
    CHECK(Says(Diagnose(TheEdition()).lines, "    transitions: expected 15, found 15, first at 0x"));
}
void AmbiguousForAReason() {
    const Files files = EditionWith(MakeWideBlob(kLikeTheEdition, Neighbours::kApart));
    const BuildSurvey survey = SurveyOf(files);
    const FeatureSurvey& wide = FeatureOf(survey, kSurveyWideView);
    CHECK(Is(wide, SurveyState::kAmbiguous) && Because(wide, "not told apart: transitions"));
    CHECK(Says(Diagnose(files).lines, "    transitions: expected 15, found 19, first at 0x"));
    CHECK(Is(SurveyOf(EditionWith(MakeWideBlob(kLikeTheEdition))), kSurveyWideView, SurveyState::kMatched));
}
void ReportsAgree() {
    const Files matched = TheEdition(), ambiguous = EditionWith(MakeWideBlob(kLikeTheEdition, Neighbours::kApart)),
                missing = EditionWith(MakeWideBlob(kLikeTheEdition), [](FeatureCode& code) {
                    code.Put(FeatureCode::kWide + MakeWideBlob(kLikeTheEdition).sites[WIDE_SITE_MARKER], "cc");
                });
    const PrivateFacts somebody{{"marina.silva"}, {"THEIR-PC"}, {"C:\\Users\\marina.silva"}, {"D:\\Games\\13S"}};
    const BuildSurvey usual = SurveyOf(matched);
    for (const auto& [files, state] : {std::pair{&matched, SurveyState::kMatched}, {&ambiguous, SurveyState::kAmbiguous}, {&missing, SurveyState::kMissing}}) {
        const About about(SurveyStateName(state));
        const BuildSurvey survey = SurveyOf(*files);
        const std::vector<std::string> lines = Diagnose(*files).lines;
        const FeatureSurvey& wide = FeatureOf(survey, kSurveyWideView);
        CHECK(Is(wide, state));
        CHECK(HasLine(lines, "  Ultrawide and Aspect Ratio: " + std::string(SurveyStateName(state)) + ": " + wide.reason));
        for (const std::string& detail : wide.details) {
            CHECK(HasLine(lines, "    " + detail));
        }
        CHECK(HasLine(lines, "  a match is evidence for adding support, not support"));
        CHECK(Says(lines, std::to_string(survey.Count(state)) + " " + SurveyStateName(state) + " ("));
        CHECK(lines == Diagnose(*files).lines && ScrubText(Joined(lines), somebody) == Joined(lines));
        for (const FeatureSurvey& feature : usual.features) { // one feature's code says nothing of another's
            CHECK(std::string_view(feature.name) == kSurveyWideView || Is(survey, feature.name, feature.state));
        }
    }
}
void UnknownWithoutHooks() {
    for (const GameBuild& build : SupportedBuilds()) {
        CHECK(BuildKey(build) != kAsia102 && std::string_view(build.eboot_sha256) != kReportedEboot.sha256);
        CHECK(std::ranges::none_of(build.alternate_eboots, [](const char* hash) { return std::string_view(hash) == kReportedEboot.sha256; }));
    }
    for (const char* key : {kAsia102, "CUSA18093-1.02", "CUSA18093", "CUSA19610-1.03", ""}) {
        CHECK(!wide_view_known(key) && wide_view_site_count(key) == 0 && !wide_view_layout(key));
    }
    size_t missing = 0;
    for (const bool real : {false, true}) {
        const About about(real ? "the real image of VERSION 01.01" : "the made-up image");
        const WideGame* const game = GameOf(WideFormOf("CUSA18093-1.00"), real);
        if (!game) {
            ++missing;
            continue;
        }
        Copy copy(*game);
        CHECK(copy.Install(copy.build)); // under its own name the same code is accepted
        wide_view_remove(copy.bytes.data());
        std::copy(game->original().begin(), game->original().end(), copy.bytes.begin());
        copy.Refuses(kAsia102);
        CHECK(Has(copy.why, "not a verified game build"));
    }
    MissingImages(missing, 1);
}

// ---------------------------------------------------- everything the loader installs ---

// The nine builds of the catalog, each with its own image.
template <typename Run> void ForEachBuild(Run&& run) {
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const std::string key = BuildKey(build);
        const About about(key);
        if (std::optional<Guest> guest = OpenGuest(BootOf(key))) {
            run(build, *guest);
        } else {
            ++missing;
        }
    }
    MissingImages(missing, SupportedBuilds().size());
}
void WithEverythingElse() {
    ForEachBuild([](const GameBuild& build, Guest& guest) {
        const std::string code = CodeBuildKey(build);
        const std::vector<uint8_t> start = guest.bytes;
        uint8_t* at = guest.stubs();
        const auto room = [&](size_t size) { return std::exchange(at, at + size); };
        uint8_t *const intro = room(skip_intro_stub_bytes()), *const exit = room(exit_game_stub_bytes()), *const lzcnt = room(lzcnt_compat_stub_bytes()),
                *const readback = room(capture_readback_stub_bytes()), *const cheats = room(cheat_sites_stub_bytes()), *const wide = room(wide_view_stub_bytes());
        REQUIRE(size_t(at - guest.stubs()) <= kStubRoom);
        const TsrResolution size{"", "", kTarget.width, kTarget.height, 1};
        char why[200] = "";
        const struct {
            const char* name;
            std::function<bool()> install;
        } steps[] = {
            {"True Ultrawide", [&] { return wide_view_install(guest.image(), guest.size, guest.entry, code.c_str(), size.width, size.height, wide, wide_view_stub_bytes(), why, sizeof(why)) == 1; }},
            {"its render target", [&] { return tsr_apply_resolution(guest.image(), guest.size, build.resolution_sites.data(), build.resolution_sites.size(), &size, why, sizeof(why)) == 1; }},
            {"CPU compatibility", [&] { return lzcnt_compat_install(guest.image(), guest.size, guest.entry, lzcnt, lzcnt_compat_stub_bytes(), nullptr) == LZCNT_COMPAT_OK; }},
            {"Skip Intro", [&] { return skip_intro_install(guest.image(), guest.size, guest.entry, code.c_str(), intro, skip_intro_stub_bytes()) != 0; }},
            {"Exit Game", [&] {
                 const int installed = exit_game_install(guest.image(), guest.size, guest.entry, code.c_str(), exit, exit_game_stub_bytes());
                 exit_game_reset();
                 return installed != 0;
             }},
            {"save thumbnails", [&] { return capture_readback_install(guest.image(), guest.size, guest.entry, code.c_str(), readback, capture_readback_stub_bytes()) != 0; }},
            {"cheats", [&] {
                 cheats_start(nullptr);
                 return cheat_sites_install(guest.image(), guest.size, guest.entry, code.c_str(), cheats, cheat_sites_stub_bytes()) == CHEAT_COUNT;
             }}};
        std::vector<std::vector<Span>> changes;
        for (const auto& step : steps) {
            const About about(step.name, [&] { return "the port says: " + std::string(*why ? why : "nothing"); });
            const std::vector<uint8_t> before = guest.bytes;
            CHECK(step.install());
            const std::vector<Span> changed = Differences(before.data(), guest.bytes.data(), guest.size);
            CHECK(!changed.empty());
            for (const std::vector<Span>& earlier : changes) {
                for (const Span& span : changed) {
                    CHECK(std::ranges::none_of(earlier, [&](const Span& other) { return Meet({span.from, span.to}, {other.from, other.to}); }));
                }
            }
            changes.push_back(changed);
        }
        CHECK(menu_buttons_select(guest.image(), guest.size, code.c_str(), 1) == 1); // it patches nothing
        const std::vector<uint8_t> all = guest.bytes;
        wide_view_remove(guest.image());
        for (size_t step = 0; step < changes.size(); ++step) { // its places go back, the others' stay
            const About about(steps[step].name);
            CHECK(std::ranges::all_of(changes[step], [&](const Span& span) {
                return !std::memcmp(&guest.bytes[span.from], step ? &all[span.from] : &start[span.from], span.to - span.from);
            }));
        }
        static constexpr CheatLayout kNowhere{};
        static constexpr CheatRegisters kNone{};
        const CheatGame nothing{&kNowhere, &kNone, nullptr, 0, nullptr, nullptr};
        cheat_hooks_configure(&nothing);
    });
}
// As the loader does it: the hooks are in, one place of the render target's size is not right, and all of it goes back.
void FailureAfterTheHooks() {
    size_t missing = 0;
    for (const WideForm& form : kWideForms) {
        const std::span<const TsrResolutionSite> places = Supported(form.build).resolution_sites;
        for (const bool real : {false, true}) {
            const About about(std::string(form.build) + (real ? ", real image" : ", made-up image"));
            const WideGame* const game = GameOf(form, real);
            if (!game) {
                ++missing;
                continue;
            }
            Copy copy(*game);
            const auto image = [&] { return std::vector<uint8_t>(copy.bytes.begin(), copy.bytes.begin() + std::ptrdiff_t(copy.size)); };
            const TsrResolution size{"", "", kTarget.width, kTarget.height, 1};
            const auto apply = [&] {
                copy.why[0] = 0;
                return tsr_apply_resolution(copy.bytes.data(), copy.size, places.data(), places.size(), &size, copy.why, sizeof(copy.why)) == 1;
            };
            if (!real) {
                for (const TsrResolutionSite& site : places) {
                    std::memcpy(&copy.bytes[site.offset], site.opcode, site.opcode_length);
                    std::memcpy(&copy.bytes[site.offset + site.opcode_length], &site.value, 4);
                }
            }
            for (const size_t wrong : {size_t(0), places.size() / 2, places.size() - 1}) {
                copy.bytes[places[wrong].offset] ^= 1;
                const std::vector<uint8_t> before = image();
                REQUIRE(copy.Install(form.build));
                const std::vector<uint8_t> hooked = image();
                CHECK(hooked != before);
                CHECK(!apply() && *copy.why && image() == hooked);
                wide_view_remove(copy.bytes.data());
                CHECK(image() == before);
                copy.bytes[places[wrong].offset] ^= 1;
            }
            const std::vector<uint8_t> before = image();
            CHECK(copy.Install(form.build) && apply() && !*copy.why && image() != before); // nothing of the failure stays
        }
    }
    MissingImages(missing, std::size(kWideForms));
}

constexpr Scenario kScenarios[] = {
    {111, "CUSA19610 1.00 [real image]", [] { SupportedBuild("CUSA19610-1.00", 31); }},
    {112, "CUSA19610 1.01 [real image]", [] { SupportedBuild("CUSA19610-1.01", 31); }},
    {113, "CUSA19610 1.02 [real image]", [] { SupportedBuild("CUSA19610-1.02", 30); }},
    {114, "CUSA19620 1.00 [real image]", [] { SupportedBuild("CUSA19620-1.00", 31); }},
    {115, "CUSA19620 1.01 [real image]", [] { SupportedBuild("CUSA19620-1.01", 31); }},
    {116, "CUSA10602 1.00 [real image]", [] { SupportedBuild("CUSA10602-1.00", 31); }},
    {117, "CUSA10602 1.03 [real image]", [] { SupportedBuild("CUSA10602-1.03", 31); }},
    {118, "CUSA10602 1.04 [real image]", [] { SupportedBuild("CUSA10602-1.04", 30); }},
    {119, "CUSA18093 VERSION 01.01 [real image]", [] { SupportedBuild("CUSA18093-1.00", 31); }},
    {120, "other packaging of CUSA19620", AlternateEurope},
    {121, "equivalent executables", EquivalentExecutable},
    {122, "unknown build", UnknownBuild},
    {123, "CUSA18093 VERSION 01.02 not supported", AsiaVersion102},
    {124, "signature absent", AbsentSignature},
    {125, "signature there twice", DuplicatedSignature},
    {126, "signature changed", ChangedSignature},
    {127, "image cut off", CutImage},
    {128, "no overlap", NoOverlap},
    {129, "all places or none", PartialInstall},
    {130, "rollback", Rollback},
    {164, "Xbox icons", [] { OtherSettings("controller_icons = xbox\n"); }},
    {165, "PlayStation icons", [] { OtherSettings("controller_icons = playstation\n"); }},
    {166, "Japanese Menu Buttons", MenuButtons},
    {167, "cheats [real image]", Cheats},
    {168, "mods", [] { OtherSettings("enabled_mods = second, first\n"); }},
    {169, "Russian translation", [] { OtherSettings("enabled_mods = russian\ntext_language = russian\n"); }},
    {170, "Brazilian Portuguese", [] { OtherSettings("enabled_mods = pt-br\ntext_language = pt-br\n"); }},
    {171, "Skip Intro [real image]", SkipIntro},
    {172, "CPU compatibility [real image]", [] { Beside({kLzcnt}); }},
    {173, "shareable diagnosis", Diagnosis},
    {174, "the same on Windows and Linux", SameOnBothSystems},
    {194, "counterproof: unknown build changed", UnknownBuild},
    {195, "counterproof: ambiguous signature accepted", [] { DuplicatedSignature(); MovedSignature(); }},
    {196, "counterproof: changed in part", PartialInstall},
    {206, "conversion in each of the nine builds [real image]", ConversionsOfEachBuild},
    {207, "counterproof: conversion address of another build [real image]", ConversionOfAnotherBuild},
    {208, "counterproof: conversion beside its place [real image]", ConversionBesideItsPlace},
    {211, "conversion not found, and what is said of it [real image]", ConversionNotFound},
    {212, "transitions that share instructions", SharedInstructions},
    {213, "counterproof: ambiguous code refused", AmbiguousCode},
    {214, "MATCHED for a reason [real image]", MatchedForAReason},
    {215, "AMBIGUOUS for a reason", AmbiguousForAReason},
    {216, "shareable reports agree with the survey", ReportsAgree},
    {217, "no hooks in an unknown build [real image]", UnknownWithoutHooks},
    {224, "with cheats and every earlier patch [real image]", WithEverythingElse},
    {225, "rollback after the hooks were in [real image]", FailureAfterTheHooks},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("ultrawide hooks", argc, argv); }
