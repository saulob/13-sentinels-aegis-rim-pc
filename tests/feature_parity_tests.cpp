// The nine supported builds have the same features. A matrix is filled by the functions the loader and the launcher use: from
// their tables, on made-up images, and on the real boot images where those are here (read only, changed in a copy). Every
// counterproof gives those functions one defect, and the matrix has to name exactly it. Nothing of the game starts.
#include "cheat_lab.h"
#include "wide_lab.h"
#include "announced.h"

#include "controller_prompts.h"
#include "exit_game_assets.h"
#include "lzcnt_compat.h"
#include "menu_buttons.h"
#include "mods/glyph_tables.h"
#include "options.h"
#include "settings.h"
#include "tsr_aspect.h"
#include "tsr_launcher.h"
#include "tsr_options_menu.h"

using namespace fixture;
using namespace lab;
using namespace tsr;

namespace {

bool Has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

constexpr const char* kNine[] = {"CUSA19610-1.00", "CUSA19610-1.01", "CUSA19610-1.02", "CUSA19620-1.00", "CUSA19620-1.01",
                                 "CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04", "CUSA18093-1.00"};
constexpr char kResolution[] = "Render Resolution", kIntro[] = "Skip Intro", kExit[] = "Exit Game", kThumbnails[] = "Save thumbnails",
               kButtons[] = "Japanese Menu Buttons", kCpu[] = "CPU compatibility", kUltrawide[] = "True Ultrawide",
               kAspectRatio[] = "True Aspect Ratio", kPrompts[] = "Xbox icons", kLanguages[] = "Text Language",
               kLetters[] = "translation letters", kModules[] = "identity of the modules";
constexpr const char* kOthers[] = {kResolution, kIntro, kExit, kThumbnails, kButtons, kCpu, kUltrawide, kAspectRatio, kPrompts, kLanguages, kLetters, kModules};

std::vector<std::string> FeatureNames() {
    std::vector<std::string> names(std::begin(kOthers), std::end(kOthers));
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        names.push_back(cheat_info(CheatId(id))->name);
    }
    return names;
}

// "CUSA19610-1.02: Skip Intro".
using Gaps = std::set<std::string>;
std::string Shown(const Gaps& gaps) {
    std::string text;
    for (const std::string& gap : gaps) {
        text += gap + "\n";
    }
    return text.empty() ? "no gap" : text;
}
Gaps GapsOf(std::string_view title, std::initializer_list<const char*> features) {
    Gaps gaps;
    for (const std::string key : kNine) {
        for (const char* feature : features) {
            if (key.starts_with(title)) {
                gaps.insert(key + ": " + feature);
            }
        }
    }
    return gaps;
}

// What the port is given to work with. A counterproof changes one thing in it.
struct World {
    std::vector<GameBuild> builds{SupportedBuilds().begin(), SupportedBuilds().end()};
    // The key a feature looks its table up with.
    std::function<std::string(const GameBuild&, std::string_view feature)> key = [](const GameBuild& build, std::string_view) { return CodeBuildKey(build); };
    std::function<void(const GameBuild&, Guest&)> damage = [](const GameBuild&, Guest&) {};
};
World Without(std::string_view title, std::string_view feature) {
    World world;
    world.key = [=](const GameBuild& build, std::string_view asked) {
        return asked == feature && BuildKey(build).starts_with(title) ? std::string() : CodeBuildKey(build);
    };
    return world;
}

// ------------------------------------------------------------------------ cheats ---

constexpr char kStarting[] = "The game is still starting.", kOtherVersion[] = "Not available for this version of the game.",
               kOtherCode[] = "Not available: the game's code is not the expected one.";

// "Off", the value it has, or why it is unavailable.
std::string StateOf(CheatId id) {
    const char* const why = cheat_unavailable(id);
    return why ? why : cheat_value_name(id, cheat_value(id));
}
std::string CheatStates() {
    std::string text;
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        text += std::string(cheat_info(CheatId(id))->name) + ": " + StateOf(CheatId(id)) + "\n";
    }
    return text + CheatsInEffect();
}
bool EveryCheatIs(std::string_view state) {
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        if (StateOf(CheatId(id)) != state) {
            return false;
        }
    }
    return true;
}
using Choices = std::array<int, CHEAT_COUNT>;
Choices EveryCheatOn() {
    Choices choices{};
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        const CheatInfo& cheat = *cheat_info(CheatId(id));
        choices[id] = cheat.value_count ? cheat.values[1] : 0;
    }
    return choices;
}
Choices InEffect() {
    Choices choices{};
    for (int id = 0; id < CHEAT_COUNT; ++id) {
        choices[id] = cheat_value(CheatId(id));
    }
    return choices;
}
// As a start leaves them: available, off, and each one a player turns on alone.
void CheckReadyAndOff() {
    const About about("the cheats", CheatStates);
    for (int i = 0; i < CHEAT_COUNT; ++i) {
        const CheatId id = CheatId(i);
        const About cheat(cheat_info(id)->name, [id] { return StateOf(id); });
        CHECK(!cheat_unavailable(id));
        CHECK(!cheat_value(id));
    }
    CHECK(max_chips_state() == MAX_CHIPS_IDLE);
    const Choices on = EveryCheatOn();
    for (int i = 0; i < CHEAT_COUNT; ++i) {
        if (!on[i]) {
            continue;
        }
        const About cheat(cheat_info(CheatId(i))->name);
        Choices alone{};
        alone[i] = on[i];
        CHECK(cheat_choose(CheatId(i), on[i]) && InEffect() == alone);
        CHECK(cheat_choose(CheatId(i), 0) && InEffect() == Choices{});
    }
    CHECK(max_chips_request() && max_chips_state() == MAX_CHIPS_WAITING);
    max_chips_dismiss();
}
// The hook in the game's own code of a hit: off as the original, on without damage.
void CheckHookWorks(lab::Game& game) {
    Unit sentinel = game.Sentinel();
    const Unit enemy = game.Enemy();
    CHECK(game.Hit(sentinel, &enemy, 50) == 50);
    CHECK(cheat_choose(CHEAT_INFINITE_HEALTH, 1) && game.Hit(sentinel, &enemy, 50) == 0);
    CHECK(cheat_choose(CHEAT_INFINITE_HEALTH, 0) && game.Hit(sentinel, &enemy, 50) == 50);
}
// What the loader looks the cheats' places up with for an eboot.bin: nothing where the file is not known.
std::optional<std::string> VerifiedCode(const std::string& eboot, const GameBuild& named) {
    const FileIdentity found = Identify(eboot, named);
    return found.accepted() ? std::optional(CodeBuildKey(*found.build)) : std::nullopt;
}

// ------------------------------------------------------------------ from the tables ---

TsrView ViewOf(const char* aspect, TsrSize display) {
    const TsrViewChoice choice{tsr_aspect_index(aspect), 1, 1};
    return tsr_view_select(&choice, &tsr_resolutions[0], display, {});
}
bool KnowsWideView(const std::string& key, const GameBuild& build, TsrAspectKind kind) {
    const TsrView view = kind == TSR_ASPECT_WIDER ? ViewOf("21:9", {3440, 1440}) : ViewOf("16:10", {1280, 800});
    return view.kind == kind && wide_view_known(key.c_str()) && wide_view_layout(key.c_str()) && build.resolution_sites.size() == 12;
}
bool HasExitGameLabels(const GameBuild& build) {
    size_t size = 0;
    const uint8_t* const data = exit_game_embedded_asset(&size);
    static ExitGameAsset asset;
    if (!exit_game_asset_parse(data, size, &asset)) {
        return false;
    }
    return std::ranges::all_of(build.text_languages, [](const TextLanguage& language) {
        return std::any_of(asset.languages, asset.languages + asset.count, [&](const auto& known) { return language.key == known.key; });
    });
}
bool HasLetters(const GameBuild& build) {
    const std::optional<size_t> text = mods::GlyphFontNamed("font"), bold = mods::GlyphFontNamed("fontbt");
    return text && bold && std::ranges::all_of(build.text_languages, [&](const TextLanguage& language) {
        return mods::GlyphPageAddress(build, *text, language.key) && mods::GlyphPageAddress(build, *bold, language.key);
    });
}

// A known key with code that is not there is a mismatch; an unknown key means the build was left out of the table.
Gaps Tables(const World& world) {
    static const std::vector<uint8_t> blank(0x10000);
    const uint8_t* const image = blank.data();
    const uint64_t size = blank.size();
    Gaps gaps;
    std::map<std::string, int> listed;
    for (const GameBuild& build : world.builds) {
        const std::string name = BuildKey(build);
        ++listed[name];
        if (std::ranges::find(kNine, name) == std::end(kNine)) {
            gaps.insert(name + ": not one of the nine");
        }
        const auto has = [&](std::string_view feature, bool there) {
            if (!there) {
                gaps.insert(name + ": " + std::string(feature));
            }
        };
        const auto key = [&](std::string_view feature) { return world.key(build, feature); };
        uint32_t site = 0;
        has(kResolution, !key(kResolution).empty() && build.resolution_sites.size() == 12 && !RestrictedToNativeResolution(&build));
        has(kIntro, skip_intro_locate(image, size, key(kIntro).c_str(), &site) == SKIP_INTRO_MISMATCH);
        has(kExit, exit_game_locate(image, size, key(kExit).c_str(), nullptr, nullptr) == EXIT_GAME_SITE_MISMATCH && HasExitGameLabels(build));
        has(kThumbnails, capture_readback_locate(image, size, key(kThumbnails).c_str(), &site, nullptr, 0) == CAPTURE_READBACK_MISMATCH);
        has(kButtons, menu_buttons_locate(image, size, key(kButtons).c_str(), nullptr, nullptr, 0) == MENU_BUTTONS_MISMATCH);
        has(kCpu, std::ranges::any_of(lzcnt_builds, [&](const LzcntBuild& known) { return key(kCpu) == known.build && known.count; }));
        has(kUltrawide, KnowsWideView(key(kUltrawide), build, TSR_ASPECT_WIDER));
        has(kAspectRatio, KnowsWideView(key(kAspectRatio), build, TSR_ASPECT_TALLER));
        has(kPrompts, !XboxPromptsPatch(build).empty() && !build.prompt_archives.empty());
        has(kLanguages, !build.text_languages.empty() && LanguagesOf({}, &build).text.size() == build.text_languages.size());
        has(kLetters, HasLetters(build));
        has(kModules, build.modules.size() == std::size(kBundledModules) && *build.eboot_canonical_sha256);
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            const char* const cheat = cheat_info(CheatId(id))->name;
            const std::string known = key(cheat);
            bool there = cheat_sites_known(known.c_str()) && cheat_sites_needed(CheatId(id));
            for (int place = 0; there && place < CHEAT_SITE_COUNT; ++place) {
                there = !(cheat_sites_needed(CheatId(id)) >> place & 1) || cheat_site_code(known.c_str(), CheatSite(place));
            }
            has(cheat, there);
        }
    }
    for (const char* key : kNine) {
        if (listed[key] != 1) {
            gaps.insert(std::string(key) + ": not in the matrix");
        }
    }
    return gaps;
}

// ---------------------------------------------------------------------- on an image ---

bool Holds(const uint8_t* image, const GameBuild& build, const TsrResolution& size) {
    return std::ranges::all_of(build.resolution_sites, [&](const TsrResolutionSite& site) {
        uint32_t value = 0;
        std::memcpy(&value, image + site.offset + site.opcode_length, 4);
        return value == uint32_t(site.height ? size.height : size.width);
    });
}
// As the loader's start_wide_view: every place or none.
bool InstallWide(Guest& guest, const GameBuild& build, const std::string& key, uint8_t* stubs, TsrSize target) {
    TsrResolution size = tsr_resolutions[0];
    size.width = target.width;
    size.height = target.height;
    char why[320] = "";
    if (!wide_view_install(guest.image(), guest.size, guest.entry, key.c_str(), target.width, target.height, stubs, wide_view_stub_bytes(), why, sizeof(why))) {
        return false;
    }
    if (!tsr_apply_resolution(guest.image(), guest.size, build.resolution_sites.data(), build.resolution_sites.size(), &size, why, sizeof(why))) {
        wide_view_remove(guest.image());
        return false;
    }
    return Holds(guest.image(), build, size);
}

// Every feature on one image, one after the other as in the loader, each with stubs of its own.
class Session {
public:
    Session(const World& world, const GameBuild& build, const Guest& original, Gaps& gaps)
        : world_(world), build_(build), original_(original), gaps_(gaps) {}

    // `target` is the picture of a True mode; the original size leaves both off and takes the 4K sites alone.
    void Run(TsrSize target) {
        Guest guest = original_;
        world_.damage(build_, guest);
        taken_.clear();
        const TsrAspectKind kind = tsr_aspect_kind(target.width, target.height);
        if (kind == TSR_ASPECT_NONE) {
            Try(guest, kResolution, [&](const std::string& key, uint8_t*) {
                char why[256] = "";
                const TsrResolution& largest = tsr_resolutions[tsr_resolution_index("4K")];
                return !key.empty() && tsr_apply_resolution(guest.image(), guest.size, build_.resolution_sites.data(), build_.resolution_sites.size(), &largest, why, sizeof(why)) == 1 &&
                       Holds(guest.image(), build_, largest);
            });
        } else {
            Try(guest, kind == TSR_ASPECT_WIDER ? kUltrawide : kAspectRatio, [&](const std::string& key, uint8_t* stubs) { return InstallWide(guest, build_, key, stubs, target); });
        }
        Try(guest, kCpu, [&](const std::string& key, uint8_t* stubs) {
            const LzcntBuild* known = nullptr;
            return lzcnt_compat_install(guest.image(), guest.size, guest.entry, stubs, lzcnt_compat_stub_bytes(), &known) == LZCNT_COMPAT_OK && known && key == known->build;
        });
        Try(guest, kIntro, [&](const std::string& key, uint8_t* stubs) { return skip_intro_install(guest.image(), guest.size, guest.entry, key.c_str(), stubs, kPart) == 1; });
        Try(guest, kExit, [&](const std::string& key, uint8_t* stubs) {
            const bool installed = exit_game_install(guest.image(), guest.size, guest.entry, key.c_str(), stubs, kPart) == 1;
            exit_game_reset();
            return installed;
        });
        Try(guest, kThumbnails, [&](const std::string& key, uint8_t* stubs) { return capture_readback_install(guest.image(), guest.size, guest.entry, key.c_str(), stubs, kPart) == 1; });
        Try(guest, kButtons, [&](const std::string& key, uint8_t*) { return menu_buttons_select(guest.image(), guest.size, key.c_str(), 1) == 1; }, false);
        Try(guest, "cheats", [&](const std::string& key, uint8_t* stubs) {
            cheats_start(nullptr);
            HookImage(guest.image(), guest.size, guest.entry, key.c_str(), stubs, cheat_sites_stub_bytes());
            for (int id = 0; id < CHEAT_COUNT; ++id) {
                if (StateOf(CheatId(id)) != "Off") {
                    Miss(cheat_info(CheatId(id))->name);
                }
            }
            ReleaseHooks();
            return true;
        });
    }

private:
    static constexpr size_t kPart = kStubRoom / 8;

    void Miss(std::string_view feature) { gaps_.insert(BuildKey(build_) + ": " + std::string(feature)); }
    void Try(Guest& guest, const char* feature, const std::function<bool(const std::string& key, uint8_t* stubs)>& install, bool changes = true) {
        const std::vector<uint8_t> before = guest.bytes;
        uint8_t* const stubs = guest.stubs() + kPart * std::min<size_t>(taken_.size(), 7);
        if (!install(world_.key(build_, feature), stubs)) {
            Miss(feature);
            return;
        }
        const std::vector<Span> changed = Differences(before.data(), guest.bytes.data(), guest.size);
        CHECK(changed.empty() != changes);
        for (const auto& [other, spans] : taken_) {
            for (const Span& mine : changed) {
                if (std::ranges::any_of(spans, [&](const Span& theirs) { return mine.from < theirs.to && theirs.from < mine.to; })) {
                    gaps_.insert(BuildKey(build_) + ": " + feature + " changes what " + other + " changed");
                }
            }
        }
        taken_.emplace_back(feature, changed);
    }

    const World& world_;
    const GameBuild& build_;
    const Guest& original_;
    Gaps& gaps_;
    std::vector<std::pair<std::string, std::vector<Span>>> taken_;
};

constexpr TsrSize kPictures[] = {{3840, 2160}, {2580, 1080}, {1920, 1200}};

// nullopt: no real image is here. Only the builds whose title starts with `title`.
std::optional<Gaps> RealImages(const World& world, std::string_view title = "", std::span<const TsrSize> pictures = kPictures) {
    Gaps gaps;
    size_t missing = 0, tried = 0;
    for (const GameBuild& build : world.builds) {
        const std::string name = BuildKey(build);
        if (!name.starts_with(title)) {
            continue;
        }
        const About about(name + ", real image");
        const std::optional<Guest> guest = OpenGuest(BootOf(name));
        if (!guest) {
            ++missing;
            continue;
        }
        ++tried;
        for (const TsrSize picture : pictures) {
            Session(world, build, *guest, gaps).Run(picture);
        }
    }
    MissingImages(missing, missing + tried);
    return tried ? std::optional(gaps) : std::nullopt;
}

// The render size places of a build alone, in an image with nothing else in it.
Guest SizesOf(const GameBuild& build) {
    uint32_t end = 0;
    for (const TsrResolutionSite& site : build.resolution_sites) {
        end = std::max(end, site.offset + 16);
    }
    Guest guest = BlankGuest(end);
    for (const TsrResolutionSite& site : build.resolution_sites) {
        std::memcpy(guest.image() + site.offset, site.opcode, site.opcode_length);
        std::memcpy(guest.image() + site.offset + site.opcode_length, &site.value, 4);
    }
    return guest;
}
bool ApplySizes(Guest& guest, std::span<const TsrResolutionSite> sites) {
    char why[256] = "";
    return tsr_apply_resolution(guest.image(), guest.size, sites.data(), sites.size(), &tsr_resolutions[tsr_resolution_index("4K")], why, sizeof(why)) == 1;
}

// ------------------------------------------------------------------- the nine builds ---

void EveryTable() {
    const Gaps gaps = Tables(World{});
    const About about("the matrix", [&] { return Shown(gaps); });
    CHECK(gaps.empty() && SupportedBuilds().size() == std::size(kNine));
    CHECK(CHEAT_COUNT == 11 && FeatureNames().size() == std::size(kOthers) + 11);
    std::set<std::string> codes;
    for (const GameBuild& build : SupportedBuilds()) {
        codes.insert(CodeBuildKey(build));
    }
    CHECK(codes.size() == 7);
}
void MadeUpImages() {
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(BuildKey(build) + ", made-up image");
        const std::string code = CodeBuildKey(build);
        {
            lab::Game game(FormOf(code));
            CHECK(game.Start() == CHEAT_COUNT);
            CheckReadyAndOff();
        }
        WideGame wide(WideFormOf(code));
        for (const TsrSize picture : {TsrSize{2580, 1080}, TsrSize{3840, 1080}, TsrSize{1920, 1200}, TsrSize{1920, 1440}, TsrSize{1920, 1536}}) {
            const About shape(Named(picture));
            CHECK(wide.Install(picture) && !wide.Untouched());
            wide.Remove();
            CHECK(wide.Untouched());
        }
        Guest sizes = SizesOf(build);
        CHECK(ApplySizes(sizes, build.resolution_sites) && Holds(sizes.image(), build, tsr_resolutions[tsr_resolution_index("4K")]));
    }
}
void EveryRealImage() {
    if (const std::optional<Gaps> gaps = RealImages(World{})) {
        const About about("the matrix", [&] { return Shown(*gaps); });
        CHECK(gaps->empty());
        for (const GameBuild& build : SupportedBuilds()) {
            const std::string name = BuildKey(build);
            if (!OpenGuest(BootOf(name))) continue;
            for (const char* feature : {kResolution, kIntro, kExit, kThumbnails, kButtons, kCpu, kUltrawide, kAspectRatio}) {
                if (!gaps->contains(name + ": " + feature)) std::printf("coverage: In the game's own code beside the others: %s | %s\n", feature, name.c_str());
            }
        }
        std::printf("real boot images: every feature of the loader installed together, in 16:9, True Ultrawide and True Aspect Ratio\n");
    }
}
void PutBack() {
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(BuildKey(build) + ", real image");
        const std::optional<Guest> original = OpenGuest(BootOf(BuildKey(build)));
        if (!original) {
            ++missing;
            continue;
        }
        Guest guest = *original;
        // The render size places fail after the hooks are in: the game must be left as it was.
        guest.bytes[build.resolution_sites.back().offset] ^= 1;
        const std::vector<uint8_t> before(guest.bytes.begin(), guest.bytes.begin() + std::ptrdiff_t(guest.size));
        CHECK(!InstallWide(guest, build, CodeBuildKey(build), guest.stubs(), {2580, 1080}));
        CHECK(std::equal(before.begin(), before.end(), guest.bytes.begin()));
    }
    MissingImages(missing, std::size(kNine));
}

// ------------------------------------------------------------- settings and menus ---

void SettingsAlone() {
    const TempFolder temp;
    const fs::path file = temp.path() / "user" / "tsr.ini";
    Write(file, "render_resolution = 1440p\nskip_intro = 1\njapanese_menu_buttons = 1\ndisplay_aspect = 21:9\ntrue_ultrawide = 1\n"
                "true_aspect_ratio = 1\ncheat_infinite_health = 1\ncheat_damage_multiplier = 25\n");
    const std::string path = Utf8(file);
    // What the loader reads when the launcher is not shown takes no build but for the render resolution.
    TsrViewChoice view{};
    tsr_view_choice(path.c_str(), &view);
    CHECK(view.aspect == tsr_aspect_index("21:9") && view.true_ultrawide && view.true_aspect_ratio);
    CHECK(tsr_skip_intro(path.c_str()) == 1 && tsr_japanese_menu_buttons(path.c_str()) == 1);
    CHECK(tsr_render_resolution(path.c_str(), nullptr) == tsr_resolution_index("1440p"));
    int cheats[CHEAT_COUNT] = {};
    tsr_cheats(path.c_str(), cheats);
    CHECK(cheats[CHEAT_INFINITE_HEALTH] == 1 && cheats[CHEAT_DAMAGE_MULTIPLIER] == 25 && !cheats[CHEAT_ONE_HIT_KILL]);
    const LauncherSettings launcher(file);
    CHECK(launcher.Get(kDisplayAspectKey) == "21:9" && launcher.GetBool(kTrueUltrawideKey, false) && launcher.Get(kRenderResolutionKey) == "1440p");
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(BuildKey(build));
        CHECK(!RestrictedToNativeResolution(&build) && TextLanguagesOf(&build).size() == build.text_languages.size());
    }
}

// The in-game menu's rows that a player of a build with these features does not get, for a chosen aspect.
std::set<std::string> HiddenRows(unsigned features, const char* aspect) {
    TsrSettings::Values values;
    values.features = features;
    values.display_aspect = aspect;
    const TsrOptions::Options options(values);
    std::set<std::string> hidden;
    for (const TsrOptions::Setting& setting : TsrOptions::kSettings) {
        const bool other_view = (setting.id == TsrOptions::Id::TrueUltrawide && TsrOptions::TallerAspect(aspect)) ||
                                (setting.id == TsrOptions::Id::TrueAspectRatio && !TsrOptions::TallerAspect(aspect));
        if ((!TsrOptions::Available(setting, values) || !options.Listed(setting.id)) && !other_view) {
            hidden.insert(setting.label);
        }
    }
    return hidden;
}
void MenuRows() {
    for (const TsrAspect& aspect : tsr_aspects) {
        const About about(aspect.name);
        CHECK(HiddenRows(TsrSettings::AllFeatures, aspect.key).empty());
        TsrSettings::Values values;
        values.display_aspect = aspect.key;
        const TsrOptions::Options options(values);
        const TsrAspectKind kind = tsr_aspect_kind(aspect.width, aspect.height);
        CHECK(options.Applies(TsrOptions::Id::TrueUltrawide) == (kind == TSR_ASPECT_WIDER));
        CHECK(options.Applies(TsrOptions::Id::TrueAspectRatio) == (kind == TSR_ASPECT_TALLER));
    }
    CHECK(TsrOptions::VisiblePages().count == TsrOptions::kPages.size());
    CHECK(TsrOptions::SettingOf(TsrOptions::Id::TrueUltrawide).feature == 0 && TsrOptions::SettingOf(TsrOptions::Id::TrueAspectRatio).feature == 0);
}

struct Offered {
    std::string key, name;
};
std::vector<Offered> AspectsOnOffer() {
    std::vector<Offered> offered;
    for (const TsrAspect& aspect : tsr_aspects) {
        offered.push_back({aspect.key, aspect.name});
    }
    for (const TsrOptions::Choice& choice : TsrOptions::kDisplayAspects) {
        offered.push_back({std::string(choice.value), std::string(choice.label)});
    }
    return offered;
}
bool Automatic(const std::vector<Offered>& aspects) {
    return std::ranges::any_of(aspects, [](const Offered& aspect) {
        return aspect.key == "auto" || Has(aspect.name, "Automatic") || Has(aspect.name, "Match Display");
    });
}
void NoAutomatic() {
    CHECK(!Automatic(AspectsOnOffer()) && tsr_aspect_index("auto") == TSR_ASPECT_ORIGINAL);
    const TempFolder temp;
    const fs::path file = temp.path() / "tsr.ini";
    Write(file, "display_aspect = auto\ntrue_ultrawide = 1\n");
    TsrViewChoice view{};
    tsr_view_choice(Utf8(file).c_str(), &view);
    CHECK(view.aspect == TSR_ASPECT_ORIGINAL && tsr_view_select(&view, &tsr_resolutions[0], {3440, 1440}, {}).kind == TSR_ASPECT_NONE);
}

// ------------------------------------------------------------------ texts and sources ---

std::string Lower(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return char(c >= 'A' && c <= 'Z' ? c + 32 : c); });
    return text;
}
std::vector<std::string> Labels(const std::string& text) {
    const std::string lower = Lower(text);
    std::vector<std::string> found;
    for (const char* label : {"experimental", "beta feature", "work in progress", "early preview", "at your own risk"}) {
        if (Has(lower, label)) {
            found.push_back(label);
        }
    }
    return found;
}
constexpr const char* kTexts[] = {"README.md", ".recomp.json", "docs/LINUX.md", "docs/ULTRAWIDE.md", "docs/RENDERERS.md", "docs/FIRST_BOOT.md", "docs/CHEATS.md",
                                  "docs/MODS.md", "docs/LOCALIZATION.md", "docs/BUG_REPORTS.md", "packaging/README.txt", "packaging/README-linux.txt",
                                  "packaging/release-notes.md"};
std::vector<fs::path> PortSources() {
    std::vector<fs::path> files;
    for (const char* folder : {"launcher", "gpu/shim", "src"}) {
        for (auto entry = fs::recursive_directory_iterator(SourceFolder() / folder); entry != fs::recursive_directory_iterator(); ++entry) {
            const std::string extension = entry->path().extension().string();
            if (entry->is_directory() && entry->path().filename() == "third_party") {
                entry.disable_recursion_pending();
            } else if (extension == ".c" || extension == ".cpp" || extension == ".h") {
                files.push_back(entry->path());
            }
        }
    }
    return files;
}
void Wording() {
    for (const char* file : kTexts) {
        const About about(file);
        const std::string text = ReadWhole(SourceFolder() / file);
        CHECK(!text.empty() && Labels(text).empty());
    }
    const std::vector<fs::path> sources = PortSources();
    CHECK(sources.size() > 100);
    for (const fs::path& file : sources) {
        const About about(Utf8(file.lexically_relative(SourceFolder())));
        CHECK(Labels(ReadWhole(file)).empty());
    }
    using TsrOptions::Id;
    const std::string rows = ReadWhole(SourceFolder() / "launcher" / "aspect_rows.cpp"), launcher = ReadWhole(SourceFolder() / "launcher" / "launcher.cpp");
    const std::string_view aspect = "Sets the game's target rendering format and the Window size choices.",
                           ultrawide = "More of the 3D world and a title across the width, nothing cut. Pictures and videos stay 16:9. 21:9, 32:9.",
                           taller = "Expands the vertical view while preserving the original proportions. Available with 16:10, 4:3 and 5:4.",
                           renderer = "Selects the graphics API used to render the game. Changes take effect the next time the game starts.";
    CHECK(TsrOptions::SettingOf(Id::AspectRatio).help == aspect && Has(rows, aspect));
    CHECK(TsrOptions::SettingOf(Id::TrueUltrawide).help == ultrawide && Has(rows, ultrawide));
    CHECK(TsrOptions::SettingOf(Id::TrueAspectRatio).help == taller && Has(rows, taller));
    CHECK(TsrOptions::SettingOf(Id::Renderer).help == renderer && Has(launcher, renderer));
}

// Code that asks for one title or region. The builds' own tables are the only place for that.
std::vector<std::string> RegionalCode(const std::string& name, const std::string& text) {
    static constexpr const char* kTables[] = {"launcher/game_profile.cpp", "launcher/mods/glyph_tables.cpp", "src/capture_readback.c", "src/cheat_sites.c",
                                              "src/exit_game.c", "src/lzcnt_compat.c", "src/menu_buttons.c", "src/skip_intro.c", "src/text_watch.c", "src/wide_view.c"};
    std::vector<std::string> found;
    if (std::ranges::find(kTables, name) != std::end(kTables)) {
        return found;
    }
    for (size_t from = 0; from < text.size();) {
        const size_t end = std::min(text.find('\n', from), text.size());
        std::string line = text.substr(from, end - from);
        from = end + 1;
        line = line.substr(0, std::min(line.find("//"), line.find("/*")));
        if (const size_t first = line.find_first_not_of(' '); first != std::string::npos && line[first] == '*') {
            continue; // of a comment
        }
        const size_t quoted = line.find("\"CUSA1");
        if (quoted != std::string::npos || Has(line, "region ==") || Has(line, "region !=")) {
            found.push_back(line);
        }
    }
    return found;
}
void NoRegionalCode() {
    for (const fs::path& file : PortSources()) {
        const std::string name = Utf8(file.lexically_relative(SourceFolder()).generic_wstring());
        const std::vector<std::string> found = RegionalCode(name, ReadWhole(file));
        const About about(name, [&] { return found.empty() ? std::string() : found.front(); });
        CHECK(found.empty());
    }
    // The menu shows a setting only where the loader names its feature; what it names depends on the tables alone.
    const std::string loader = ReadWhole(SourceFolder() / "src" / "loader.c");
    CHECK(Has(loader, "if (known_build && game_build.resolution_site_count) features|=TSR_GPU_FEATURE_RENDER_RESOLUTION;"));
    size_t named = 0;
    for (size_t at = 0; (at = loader.find("features|=", at)) != std::string::npos; ++at) {
        ++named;
    }
    CHECK(named == 1);
}

// ------------------------------------------------------------------ from file to cheat ---

void CheatsOfEveryFile() {
    size_t files = 0;
    for (const GameBuild& real : SupportedBuilds()) {
        const GameBuild& build = LabBuild(BuildKey(real));
        lab::Game game(FormOf(CodeBuildKey(build)));
        for (size_t packaging = 0; packaging <= build.alternate_eboots.size(); ++packaging) {
            const About about(BuildKey(build) + ", packaging " + std::to_string(packaging));
            const std::optional<std::string> code = VerifiedCode(LabEboot(build, packaging), build);
            REQUIRE(code.has_value());
            game.Uninstall();
            CHECK(game.StartAs(code->c_str()) == CHEAT_COUNT);
            CheckReadyAndOff();
            CheckHookWorks(game);
            ++files;
        }
        const About about(BuildKey(build) + ", a changed file");
        const std::optional<std::string> code = VerifiedCode(LabEboot(build, kCodeByte), build);
        CHECK(!code);
        game.Uninstall();
        const std::vector<uint8_t> before(game.image(), game.image() + game.size());
        const Choices on = EveryCheatOn();
        CHECK(game.StartAs(code ? code->c_str() : nullptr, on.data()) == 0 && EveryCheatIs(kOtherVersion) && InEffect() == Choices{});
        CHECK(std::equal(before.begin(), before.end(), game.image()));
    }
    CHECK(files == std::size(kNine) + 1); // CUSA19620 1.01 comes in two
}
void CheatsOfEveryRealImage() {
    size_t missing = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const About about(BuildKey(build) + ", real image");
        const std::string boot = BootOf(BuildKey(build));
        if (!OpenGuest(boot)) {
            ++missing;
            continue;
        }
        lab::Game game(FormOf(CodeBuildKey(build)), &boot);
        CHECK(game.Start() == CHEAT_COUNT && game.HooksAreHere());
        CheckReadyAndOff();
        CheckHookWorks(game);
        Choices stored{};
        stored[CHEAT_INFINITE_HEALTH] = 1;
        game.Uninstall();
        CHECK(game.Start(stored.data()) == CHEAT_COUNT && InEffect() == stored); // what the launcher stored, and nothing else
    }
    MissingImages(missing, std::size(kNine));
}

void UnknownExecutables() {
    for (const char* key : {"", "CUSA18093-1.02", "CUSA19610-1.03", "CUSA00000-1.00"}) {
        const About about(*key ? key : "no build");
        lab::Copy cheats(std::vector<uint8_t>(0x20000));
        CHECK(cheats.Install(key) == 0 && EveryCheatIs(kOtherVersion));
        WideGame& wide = *GameOf(WideFormOf("CUSA19610-1.02"), false);
        char why[200] = "";
        CHECK(!wide_view_install(wide.image(), wide.size(), wide.entry(), key, 2580, 1080, wide.stubs(), wide_view_stub_bytes(), why, sizeof(why)));
        CHECK(*why && wide.Untouched());
        Guest blank = BlankGuest(0x20000);
        const std::vector<uint8_t> before = blank.bytes;
        CHECK(!InstallSkipIntro(blank, key) && !InstallExitGame(blank, key) && !InstallReadback(blank, key) && !InstallResolution(blank, key));
        CHECK(!menu_buttons_select(blank.image(), blank.size, key, 1) && blank.bytes == before);
    }
    for (const GameBuild& build : SupportedBuilds()) {
        CHECK(std::string_view(FinishedLayer(build).sfo_version) != "01.02"); // CUSA18093 VERSION 01.02 has no build
    }
    CHECK(RecognizedEditions().size() == 2 && std::string_view(RecognizedEditions().front().layer.sfo_version) == "01.02" &&
          std::string_view(RecognizedEditions().back().layer.sfo_version) == "01.00");
}

// --------------------------------------------------------------------- counterproofs ---

// The tables are right as they are, and with the defect the matrix names it and nothing else.
void Names(const World& defect, const Gaps& expected) {
    CHECK(Tables(World{}).empty());
    const Gaps gaps = Tables(defect);
    const About about("the matrix", [&] { return Shown(gaps); });
    CHECK(gaps == expected);
}
void OneBuildWithoutFeature() {
    for (const std::string& feature : FeatureNames()) {
        if (feature == kPrompts || feature == kLanguages || feature == kLetters || feature == kModules) {
            continue; // of the profile, below
        }
        const About about(feature);
        Names(Without("CUSA19610-1.02", feature), {"CUSA19610-1.02: " + feature});
    }
    World world;
    GameBuild& build = *std::ranges::find(world.builds, std::string("CUSA19610-1.02"), [](const GameBuild& each) { return BuildKey(each); });
    build.prompt_patch = "";
    build.text_languages = {};
    build.modules = {};
    const Gaps gaps = Tables(world);
    CHECK(gaps.contains("CUSA19610-1.02: Xbox icons") && gaps.contains("CUSA19610-1.02: Text Language") && gaps.contains("CUSA19610-1.02: identity of the modules"));
}
void RegionWithoutUltrawide() { Names(Without("CUSA10602", kUltrawide), GapsOf("CUSA10602", {kUltrawide})); }
void RegionWithoutAspectRatio() { Names(Without("CUSA18093", kAspectRatio), GapsOf("CUSA18093", {kAspectRatio})); }
void EuropeWithoutThumbnails() { Names(Without("CUSA19620", kThumbnails), GapsOf("CUSA19620", {kThumbnails})); }
void JapanWithoutCheat() {
    const char* const cheat = cheat_info(CHEAT_NO_BRAIN_OVERLOAD)->name;
    Names(Without("CUSA10602", cheat), GapsOf("CUSA10602", {cheat}));
    // The same by the code: the port's own installer takes away that cheat and no other.
    for (const char* key : {"CUSA10602-1.00", "CUSA10602-1.03", "CUSA10602-1.04"}) {
        const About about(key);
        lab::Game game(FormOf(key));
        CHECK(game.Start() == CHEAT_COUNT);
        game.Uninstall();
        CheatSiteFound sites[CHEAT_SITE_COUNT];
        REQUIRE(cheat_sites_locate(game.image(), game.size(), key, sites, nullptr, 0) == CHEAT_SITES_FOUND);
        game.image()[sites[CHEAT_SITE_BRAIN_LOAD].offset] ^= 0xff;
        CHECK(game.StartAs(key) == CHEAT_COUNT - 1);
        const About states("the cheats", CheatStates);
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            CHECK(StateOf(CheatId(id)) == (id == CHEAT_NO_BRAIN_OVERLOAD ? kOtherCode : "Off"));
        }
    }
}
void AnotherBuildsAddress() {
    WideGame& wide = *GameOf(WideFormOf("CUSA19610-1.02"), false);
    char why[200] = "";
    CHECK(wide.Install({2580, 1080}));
    wide.Remove();
    CHECK(!wide_view_install(wide.image(), wide.size(), wide.entry(), "CUSA10602-1.04", 2580, 1080, wide.stubs(), wide_view_stub_bytes(), why, sizeof(why)));
    CHECK(*why && wide.Untouched());
    for (const GameBuild& build : SupportedBuilds()) {
        const GameBuild& other = (BuildKey(build).starts_with("CUSA18093") ? SupportedBuilds().front() : SupportedBuilds().back());
        const About about(BuildKey(build) + " with the addresses of " + BuildKey(other));
        Guest guest = SizesOf(build);
        guest.bytes.resize(std::max(guest.bytes.size(), SizesOf(other).bytes.size()), 0xCC);
        const std::vector<uint8_t> before = guest.bytes;
        CHECK(!ApplySizes(guest, other.resolution_sites) && guest.bytes == before);
        CHECK(ApplySizes(guest, build.resolution_sites));
    }
    // In a real image, every feature but the CPU's, which goes by the image itself.
    World world;
    world.key = [](const GameBuild& build, std::string_view feature) { return feature == kIntro ? std::string("CUSA10602-1.04") : CodeBuildKey(build); };
    if (const std::optional<Gaps> gaps = RealImages(world, "CUSA19610-1.02", std::span(kPictures).first(1))) {
        const About about("the matrix", [&] { return Shown(*gaps); });
        CHECK(*gaps == Gaps{"CUSA19610-1.02: Skip Intro"});
    }
}
void WrongSignature() {
    WideGame& wide = *GameOf(WideFormOf("CUSA18093-1.00"), false);
    uint8_t& byte = wide.image()[wide.At(WIDE_SITE_PROJECTION)];
    byte ^= 0xff;
    CHECK(!wide.Install({2580, 1080}) && *wide.why);
    byte ^= 0xff;
    CHECK(wide.Untouched() && wide.Install({2580, 1080}));
    wide.Remove();
    World world;
    world.damage = [](const GameBuild& build, Guest& guest) {
        uint32_t site = 0;
        REQUIRE(capture_readback_locate(guest.image(), guest.size, CodeBuildKey(build).c_str(), &site, nullptr, 0) == CAPTURE_READBACK_FOUND);
        guest.bytes[site] ^= 0xff;
    };
    if (const std::optional<Gaps> gaps = RealImages(world, "CUSA18093", std::span(kPictures).first(1))) {
        const About about("the matrix", [&] { return Shown(*gaps); });
        CHECK(*gaps == Gaps{"CUSA18093-1.00: Save thumbnails"});
    }
}
void Overlap() {
    const GameBuild& build = SupportedBuilds().front();
    std::vector<TsrResolutionSite> sites(build.resolution_sites.begin(), build.resolution_sites.end());
    Guest guest = SizesOf(build);
    char why[256] = "";
    CHECK(tsr_check_resolution(guest.image(), guest.size, sites.data(), sites.size(), why, sizeof(why)));
    sites[1] = sites[0];
    const std::vector<uint8_t> before = guest.bytes;
    CHECK(!tsr_check_resolution(guest.image(), guest.size, sites.data(), sites.size(), why, sizeof(why)) && *why);
    CHECK(!ApplySizes(guest, sites) && guest.bytes == before);
    // Bytes another feature has changed are no longer the game's: the one that comes later stays out.
    World world;
    world.damage = [](const GameBuild& of, Guest& real) {
        ExitGameSites exit{};
        REQUIRE(exit_game_locate(real.image(), real.size, CodeBuildKey(of).c_str(), &exit, nullptr) == EXIT_GAME_FOUND);
        real.bytes[exit.texture_copy] = 0xe9;
    };
    if (const std::optional<Gaps> gaps = RealImages(world, "CUSA19620-1.00", std::span(kPictures).first(1))) {
        CHECK(*gaps == Gaps{"CUSA19620-1.00: Exit Game"});
    }
}
void PartialInstallation() {
    const GameBuild& build = SupportedBuilds().back();
    const TsrResolution& largest = tsr_resolutions[tsr_resolution_index("4K")];
    Guest guest = SizesOf(build);
    guest.bytes[build.resolution_sites.back().offset] ^= 1;
    const std::vector<uint8_t> before = guest.bytes;
    CHECK(!ApplySizes(guest, build.resolution_sites) && guest.bytes == before);
    guest.bytes[build.resolution_sites.back().offset] ^= 1;
    CHECK(ApplySizes(guest, build.resolution_sites) && Holds(guest.image(), build, largest));
    const TsrResolutionSite& last = build.resolution_sites.back(); // all but one
    std::memcpy(guest.image() + last.offset + last.opcode_length, &last.value, 4);
    CHECK(!Holds(guest.image(), build, largest));
}
void IgnoredBuild() {
    for (size_t left_out = 0; left_out < std::size(kNine); ++left_out) {
        World world;
        const std::string key = BuildKey(world.builds[left_out]);
        world.builds.erase(world.builds.begin() + std::ptrdiff_t(left_out));
        Names(world, {key + ": not in the matrix"});
    }
}
void AutomaticAgain() {
    std::vector<Offered> aspects = AspectsOnOffer();
    CHECK(!Automatic(aspects));
    aspects.insert(aspects.begin(), {"auto", "Automatic (Match Display)"});
    CHECK(Automatic(aspects));
}
void LabelsAgain() {
    const std::string readme = ReadWhole(SourceFolder() / "README.md");
    CHECK(Labels(readme).empty());
    CHECK(Labels(readme + "\nOpenGL (Experimental)\n") == std::vector<std::string>{"experimental"});
    CHECK(Labels("Use at your own RISK") == std::vector<std::string>{"at your own risk"});
}
void HiddenOption() {
    CHECK(HiddenRows(TsrSettings::AllFeatures, "21:9").empty());
    CHECK(HiddenRows(0, "21:9") == std::set<std::string>{"Render resolution"});
    const std::string rule = "if (build.region == Japan) return;\n";
    CHECK(RegionalCode("launcher/launcher.cpp", "int a;\n").empty() && RegionalCode("launcher/launcher.cpp", rule).size() == 1);
    CHECK(RegionalCode("gpu/shim/x.cpp", "if (title == \"CUSA10602\") hide();\n").size() == 1);
}
void SupportWithoutFeatures() {
    World world;
    GameBuild invented = world.builds.back();
    invented.version = "1.02";
    invented.folder = "CUSA18093-1.02";
    invented.code_build = "";
    invented.resolution_sites = {};
    invented.modules = {};
    invented.prompt_patch = "";
    world.builds.push_back(invented);
    const Gaps gaps = Tables(world);
    const About about("the matrix", [&] { return Shown(gaps); });
    CHECK(gaps.contains("CUSA18093-1.02: not one of the nine"));
    for (const std::string& feature : FeatureNames()) {
        const About missing(feature);
        CHECK(gaps.contains("CUSA18093-1.02: " + feature) || feature == kLanguages);
    }
    CHECK(std::ranges::all_of(gaps, [](const std::string& gap) { return gap.starts_with("CUSA18093-1.02: "); }));
}

// Nothing before it in the program may start the cheats, and it leaves them so: a fixture that skips the start is then noticed.
void BeforeAnyStart() {
    const About about("the cheats", CheatStates);
    CHECK(EveryCheatIs(kStarting));
    lab::Game game(FormOf("CUSA19610-1.00"));
    CHECK(game.Install() == CHEAT_COUNT && game.HooksAreHere()); // every hook is in, and still no cheat can be used
    CHECK(EveryCheatIs(kStarting) && InEffect() == Choices{});
    CHECK(!cheat_choose(CHEAT_INFINITE_HEALTH, 1) && !max_chips_request());

    const std::string loader = ReadWhole(SourceFolder() / "src" / "loader.c");
    const size_t stored = loader.find("tsr_cheats("), start = loader.find("cheats_start("), install = loader.find("cheat_sites_install(");
    CHECK(stored < start && start < install && install != std::string::npos);
    CHECK(loader.find("cheats_start(", start + 1) == std::string::npos && loader.find("cheat_sites_install(", install + 1) == std::string::npos);
}
void StartedAgain() {
    const Choices on = EveryCheatOn();
    for (const Form& form : kForms) {
        const About about(form.build, CheatStates);
        lab::Game game(form);
        CHECK(game.Start(on.data()) == CHEAT_COUNT && InEffect() == on);
        cheats_start(on.data()); // in the middle of the session
        CHECK(EveryCheatIs(kStarting) && InEffect() == Choices{});
        CHECK(!cheat_choose(CHEAT_INFINITE_HEALTH, 0) && !max_chips_request());
        Unit sentinel = game.Sentinel();
        const Unit enemy = game.Enemy();
        CHECK(game.Hit(sentinel, &enemy, 50) == 50);
        game.Uninstall();
        CHECK(game.Start() == CHEAT_COUNT);
        CheckReadyAndOff();
    }
}
void HooksNotInstalled() {
    for (const Form& form : kForms) {
        const About about(form.build, CheatStates);
        lab::Game game(form);
        const std::vector<uint8_t> before(game.image(), game.image() + game.size());
        const Choices on = EveryCheatOn();
        const auto start = [&](size_t room) {
            cheats_start(on.data());
            return HookImage(game.image(), game.size(), game.entry(), form.build, game.image() + game.size(), room);
        };
        CHECK(start(0) == 0 && EveryCheatIs(kOtherCode) && InEffect() == Choices{});
        CHECK(std::equal(before.begin(), before.end(), game.image()));
        CHECK(start(guest_hook_stub_size()) == 4); // room for the hook of the damage alone
        for (int id = 0; id < CHEAT_COUNT; ++id) {
            const About cheat(cheat_info(CheatId(id))->name);
            const bool works = cheat_sites_needed(CheatId(id)) & 1u << CHEAT_SITE_DAMAGE;
            CHECK(!cheat_unavailable(CheatId(id)) == works && cheat_value(CheatId(id)) == (works ? on[id] : 0));
        }
        game.Uninstall();
        CHECK(game.Start() == CHEAT_COUNT && EveryCheatIs("Off"));
    }
}
void OneSiteMissing() {
    for (const Form& form : kForms) {
        lab::Game game(form);
        for (int broken = 0; broken < CHEAT_SITE_COUNT; ++broken) {
            const About about(std::string(form.build) + " without " + cheat_site_name(CheatSite(broken)), CheatStates);
            game.Uninstall();
            game.image()[game.SiteOffset(broken)] ^= 0xff;
            CheatSiteFound sites[CHEAT_SITE_COUNT];
            cheat_sites_locate(game.image(), game.size(), form.build, sites, nullptr, 0);
            uint32_t gone = 1u << broken;
            for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
                gone |= uint32_t(!sites[site].right) << site;
            }
            const int available = game.StartAs(form.build);
            CHECK(available < CHEAT_COUNT && available > 0);
            for (int id = 0; id < CHEAT_COUNT; ++id) {
                CHECK(StateOf(CheatId(id)) == (cheat_sites_needed(CheatId(id)) & gone ? kOtherCode : "Off"));
            }
        }
        const About about(std::string(form.build) + " whole again");
        game.Uninstall();
        CHECK(game.Start() == CHEAT_COUNT);
        CheckReadyAndOff();
    }
}
void LeftFromAnotherBuild() {
    const Choices on = EveryCheatOn();
    for (size_t i = 0; i < std::size(kForms); ++i) {
        const Form &before = kForms[i], &form = kForms[(i + 1) % std::size(kForms)];
        const About about(std::string(form.build) + " after " + before.build, CheatStates);
        {
            lab::Game earlier(before);
            CHECK(earlier.Start(on.data()) == CHEAT_COUNT && InEffect() == on && max_chips_request());
        }
        lab::Game game(form);
        CHECK(game.Install() == CHEAT_COUNT && InEffect() == on && max_chips_state() == MAX_CHIPS_WAITING); // no start of its own: all of it stays
        game.Uninstall();
        CHECK(game.Start() == CHEAT_COUNT);
        CheckReadyAndOff();
        CheckHookWorks(game);
        game.Uninstall();
        CHECK(game.StartAs("CUSA18093-1.02", on.data()) == 0 && EveryCheatIs(kOtherVersion));
        game.Uninstall();
        CHECK(game.Start() == CHEAT_COUNT && EveryCheatIs("Off"));
    }
}
void DestroyedAndMadeAgain() {
    for (const Form& form : kForms) {
        const About about(form.build, CheatStates);
        for (int round = 0; round < 3; ++round) {
            lab::Game game(form);
            CHECK(!hooked_image && !game.HooksAreHere());
            CHECK(game.Start() == CHEAT_COUNT && game.HooksAreHere());
            CheckReadyAndOff();
            CheckHookWorks(game);
        }
        CHECK(!hooked_image);
    }
}
void OffIsNotUnavailable() {
    const About about("the cheats", CheatStates);
    Choices stored{};
    stored[CHEAT_NO_BRAIN_OVERLOAD] = 1;
    lab::Game game(FormOf("CUSA19610-1.02"));
    CHECK(game.Start() == CHEAT_COUNT);
    CHECK(!cheat_value(CHEAT_NO_BRAIN_OVERLOAD) && StateOf(CHEAT_NO_BRAIN_OVERLOAD) == "Off");
    CHECK(cheat_choose(CHEAT_NO_BRAIN_OVERLOAD, 1) && StateOf(CHEAT_NO_BRAIN_OVERLOAD) == "On");
    game.Uninstall();
    game.image()[game.SiteOffset(CHEAT_SITE_BRAIN_LOAD)] ^= 0xff;
    CHECK(game.StartAs("CUSA19610-1.02", stored.data()) == CHEAT_COUNT - 1);
    CHECK(!cheat_value(CHEAT_NO_BRAIN_OVERLOAD) && StateOf(CHEAT_NO_BRAIN_OVERLOAD) == kOtherCode); // the same value, for another reason
    CHECK(!cheat_choose(CHEAT_NO_BRAIN_OVERLOAD, 1) && !EveryCheatIs("Off"));
    game.Uninstall();
    CHECK(game.Start(stored.data()) == CHEAT_COUNT && StateOf(CHEAT_NO_BRAIN_OVERLOAD) == "On");
}

constexpr Scenario kScenarios[] = {
    {25, "counterproof: cheats asked for before the port has started them", BeforeAnyStart}, // has to be the first
    {1, "every feature in the tables of the nine builds", EveryTable},
    {2, "cheats, True modes and render sizes of the nine builds [made-up images]", MadeUpImages},
    {3, "every feature together in the nine builds, without overlap [real image]", EveryRealImage},
    {4, "a failed installation leaves the game as it was [real image]", PutBack},
    {5, "settings read without the launcher, whatever the build", SettingsAlone},
    {6, "every row of the Options menu, decided by the shape alone", MenuRows},
    {7, "no Automatic aspect", NoAutomatic},
    {8, "wording of the interface and the shipped texts", Wording},
    {9, "no code for one region outside the builds' tables", NoRegionalCode},
    {10, "unknown executables stay unchanged", UnknownExecutables},
    {11, "counterproof: a feature missing in one build", OneBuildWithoutFeature},
    {12, "counterproof: a region without True Ultrawide", RegionWithoutUltrawide},
    {13, "counterproof: a region without True Aspect Ratio", RegionWithoutAspectRatio},
    {14, "counterproof: a cheat missing in Japan alone", JapanWithoutCheat},
    {15, "counterproof: an improvement missing in Europe alone", EuropeWithoutThumbnails},
    {16, "counterproof: addresses of another build", AnotherBuildsAddress},
    {17, "counterproof: a wrong signature", WrongSignature},
    {18, "counterproof: overlapping patches", Overlap},
    {19, "counterproof: installed in part", PartialInstallation},
    {20, "counterproof: a build left out of the matrix", IgnoredBuild},
    {21, "counterproof: Automatic back in the list", AutomaticAgain},
    {22, "counterproof: a label back in the texts", LabelsAgain},
    {23, "counterproof: an option hidden from a player", HiddenOption},
    {24, "counterproof: support registered without its features", SupportWithoutFeatures},
    {26, "the eleven cheats of every build and packaging, from the file to a hit [made-up images]", CheatsOfEveryFile},
    {27, "the eleven cheats of the nine builds, available and off [real image]", CheatsOfEveryRealImage},
    {28, "counterproof: the cheats started again in the middle of a session", StartedAgain},
    {29, "counterproof: hooks that could not be installed", HooksNotInstalled},
    {30, "counterproof: the code of one cheat missing, in every build", OneSiteMissing},
    {31, "counterproof: choices left from another build", LeftFromAnotherBuild},
    {32, "counterproof: a game destroyed and made again", DestroyedAndMadeAgain},
    {33, "counterproof: off is not unavailable", OffIsNotUnavailable},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("feature parity", argc, argv); }
