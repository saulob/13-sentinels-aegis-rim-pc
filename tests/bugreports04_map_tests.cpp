// The build map of an unsupported game: what its files share with the supported ones, where its code has each feature's
// places, and what the map says of every supported build. Made-up games prove the rules; the real images and game folders,
// where this PC has them, prove that code is found without the registered places of its build.
#include "bugreports04_map_lab.h"

#include "announced.h"
#include "incident_report.h"
#include "real_files.h"

using namespace maps;

namespace {

constexpr char kEboot[] = "  file eboot.bin: ", kLibcLine[] = "  file libc.prx: ", kLibc[] = "sce_module/libc.prx";
constexpr char kResult[] = "  result: ", kEvidence[] = "  evidence: ";

std::string MatchOfEboot(const LineList& map) { return StateIn(After(map, kEboot)); }
bool Proven(const LineList& map) { return Has(After(map, kResult), kProven); }
Files UsaWith(const std::string& eboot) { return WithEboot(LabGame(LabBuild(kUsa100)), eboot); }
Files Named(const std::string& sfo) { return Overlay(WholeGame(), {{"sce_sys/param.sfo", sfo}}); }

// Every part a maintainer needs is there, whatever was found.
bool WholeReport(const LineList& report) {
    const LineList map = MapIn(report);
    const bool parts = std::ranges::none_of(std::array{kEboot, kLibcLine, "  image: ", "  closest reference: ", "  missing features: ", kEvidence},
                                            [&](const char* part) { return After(map, part).empty(); });
    return parts && report.front() == kDiagnosticsBegin && report.back() == kDiagnosticsEnd && FeatureCount(map) == kFeatures &&
           Has(After(map, kResult), "not supported") && Has(After(map, kResult), "nothing was installed, changed or run");
}
LineList DiagnosedMap(const Files& game, std::span<const GameBuild> builds = Labs()) {
    const UnsupportedReport report = Diagnose(game, builds);
    CHECK(report.recognized && WholeReport(report.lines));
    return MapIn(report.lines);
}

// ------------------------------------------------------------------- identities ---

void KnownExecutable() {
    for (const GameBuild& build : Labs()) {
        const LineList map = MapOf(LabGame(build));
        const std::string line = After(map, kEboot);
        CHECK(StateIn(line) == "IDENTICAL" && Has(line.substr(line.rfind(": ")), Letter(BuildKey(build))) && Proven(map));
    }
}
void UnknownExecutable() {
    const LineList map = MapOf(UsaWith(LabEboot(LabBuild(kUsa100), kCodeByte)));
    CHECK(MatchOfEboot(map) == "CONTENTS_DIFFER" && !Proven(map));
    CHECK(Has(After(map, kEboot), "; closest A with "));
}
void OtherPackaging() {
    for (const Change& change : kPackagingChanges) {
        const About about(change.what);
        const LineList map = MapOf(UsaWith(Changed(EbootSpec(LabBuild(kUsa100)), change)));
        CHECK(MatchOfEboot(map) == "REPACKAGED" && Proven(map));
    }
}
void OtherStructure() {
    static constexpr const char* kLayout[] = {"the memory of the data", "the address of the constants", "the rights of the code", "the thread storage",
                                              "no thread storage", "one more segment"};
    static constexpr const char* kHeader[] = {"the entry point", "the alignment of the code", "the ELF type", "the order of the program headers"};
    const auto among = [](const auto& list, std::string_view what) { return std::find(std::begin(list), std::end(list), what) != std::end(list); };
    for (const LoadedChange& loaded : kLoadedChanges) {
        const About about(loaded.change.what);
        const LineList map = MapOf(UsaWith(Changed(EbootSpec(LabBuild(kUsa100)), loaded.change)));
        const char* expected = among(kLayout, loaded.change.what) ? "LAYOUT_DIFFERS" : among(kHeader, loaded.change.what) ? "HEADER_DIFFERS" : "CONTENTS_DIFFER";
        CHECK(MatchOfEboot(map) == expected && !Proven(map));
    }
}
// Only the changed segment has nobody's contents, and its place is still the supported one's.
void LoadedSegmentChanged() {
    const std::pair<const char*, size_t> cases[] = {{kCodeByte, 0}, {kConstantsByte, 1}, {"the interpreter", 5}};
    for (const auto& [change, segment] : cases) {
        const LineList map = MapOf(UsaWith(LabEboot(LabBuild(kUsa100), change)));
        for (size_t i = 0; i < 6; ++i) {
            const std::string line = After(map, "  segment eboot.bin " + std::to_string(i) + ": ");
            CHECK(Has(line, "place and size of A") && Has(line, i == segment ? "contents of none" : "contents of A"));
        }
    }
}
void UnusedSegmentChanged() {
    const LineList map = MapOf(UsaWith(LabEboot(LabBuild(kUsa100), kSameSizeComment)));
    CHECK(MatchOfEboot(map) == "REPACKAGED" && Proven(map) && After(map, "  segment eboot.bin 0: ").empty());
}
void NoCanonicalIdentity() {
    const LineList map = DiagnosedMap(UsaWith("not an executable"));
    CHECK(MatchOfEboot(map) == "INVALID" && !Proven(map) && After(map, kEvidence) == "incomplete");
    CHECK(Says(map, "  unavailable: eboot.bin has no canonical identity: "));
    CHECK(Says(map, "  unavailable: the code was not looked into: "));
    CHECK(Has(After(map, "  image: "), "none: ") && FeatureIs(map, "Skip Intro", "UNRESOLVED"));
}
void UnknownVersions() {
    CHECK(DiagnosedMap(Named(AsiaSfo({.version = "07.77"}))) == DiagnosedMap(WholeGame()));
}
void UnknownAppVer() {
    CHECK(DiagnosedMap(Named(AsiaSfo({.app_ver = "09.99"}))) == DiagnosedMap(WholeGame()));
}
void KnownTitleOtherVersion() {
    const GameBuild& usa = LabBuild(kUsa100);
    const Files game = Overlay(UsaWith(LabEboot(usa, kCodeByte)), {{"sce_sys/param.sfo", Sfo({{"APP_VER", "01.00"}, {"CATEGORY", "gd"}, {"CONTENT_ID", usa.content_id},
                                                                                              {"TITLE", kGameTitle}, {"TITLE_ID", usa.title_id}, {"VERSION", "03.21"}})}});
    CHECK(Diagnose(game).game.name == "CUSA19610 APP_VER 01.00 VERSION 03.21");
    CHECK(MatchOfEboot(MapOf(game)) == "CONTENTS_DIFFER" && !DiagnosedMap(game).empty());
}
void AsianVersion(const char* version, bool supported) {
    const LineList map = DiagnosedMap(repair::Asia(version), europe::Known());
    CHECK((MatchOfEboot(map) == "IDENTICAL") == supported && Proven(map) == supported);
}
void Asia100() { AsianVersion("01.00", false); }
void Asia101() { AsianVersion("01.01", true); }
void Asia102() { AsianVersion("01.02", false); }
void ReportedEuropean() {
    const LineList map = DiagnosedMap(europe::Reported(), europe::Known());
    CHECK(!Proven(map) && StateIn(After(map, kEboot)) == "LAYOUT_DIFFERS"); // the registered segments are the real files'
    CHECK(StateIn(After(map, kLibcLine)) == "LAYOUT_DIFFERS" && StateIn(After(map, "  file libSceFios2.prx: ")) == "IDENTICAL");
}

const char* const kModuleLines[] = {"  file libc.prx: ", "  file libSceFios2.prx: ", "  file libSceNpToolkit2.prx: "};
void KnownModules() {
    const LineList map = MapOf(Overlay(WholeGame(), LabModules(LabBuild("CUSA19610-1.02"))));
    for (const char* line : kModuleLines) {
        CHECK(StateIn(After(map, line)) == "IDENTICAL" && After(map, line).ends_with(": C H"));
    }
}
void UnknownModules() {
    for (const char* line : kModuleLines) {
        CHECK(StateIn(After(WholeMap(), line)) == "CONTENTS_DIFFER");
    }
}
void PartialModule() {
    const LineList cut = MapOf(Overlay(WholeGame(), {{kLibc, WholeGame().at(kLibc).substr(0, 500)}}));
    CHECK(StateIn(After(cut, kLibcLine)) == "INVALID" && After(cut, kEvidence) == "incomplete");
    const LineList absent = MapOf(fixture::Without(WholeGame(), kLibc));
    CHECK(StateIn(After(absent, kLibcLine)) == "UNAVAILABLE" && Says(absent, "  unavailable: libc.prx is not in the selection"));
    CHECK(After(absent, kEvidence) == "incomplete");
    CHECK(IsAt(absent, kSurveySkipIntro, "logo scene code", "VERIFIED", FeatureCode::kScene)); // the code is looked into all the same
}
void MixedModules() {
    const Files asia = LabModules(LabBuild(kAsia100)), usa = LabModules(LabBuild("CUSA19610-1.02"));
    const LineList map = MapOf(Overlay(Overlay(WholeGame(), asia), {{kLibc, usa.at(kLibc)}}));
    CHECK(After(map, kModuleLines[0]).ends_with(": C H") && After(map, kModuleLines[1]).ends_with(": I"));
}
void IncompleteFile() {
    const std::string eboot = LabEboot(LabBuild(kUsa100));
    const LineList map = DiagnosedMap(UsaWith(eboot.substr(0, eboot.size() / 2)));
    CHECK(MatchOfEboot(map) == "INVALID" && !Proven(map) && After(map, kEvidence) == "incomplete");
}
void SourceUnchanged() {
    const Port port;
    for (const InstallSource from : {kFolder, kPackage}) {
        const fs::path path = Put(port, from, "game", WholeGame());
        const Snapshot before = Take(port.temp() / "player");
        CHECK(WholeReport(LabInstall(port, from, path, kBase).diagnostics));
        CHECK(Take(port.temp() / "player") == before);
    }
}

// --------------------------------------------------------------------- the places ---

void SkipIntro() {
    CHECK(IsAt(WholeMap(), kSurveySkipIntro, "logo scene code", "VERIFIED", FeatureCode::kScene));
    CHECK(IsAt(WholeMap(), kSurveySkipIntro, "button poll call", "VERIFIED", FeatureCode::kPollCall));
    CHECK(IsAt(WholeMap(), kSurveySkipIntro, "button poll function", "VERIFIED", FeatureCode::kPoll));
    CHECK(FeatureIs(WholeMap(), "Skip Intro", "VERIFIED"));
}
void ExitGame() {
    const std::pair<const char*, uint32_t> places[] = {{"title flag getter", FeatureCode::kFlagGetter}, {"title flag read 1", FeatureCode::kFlagReads},
                                                       {"title flag read 7", FeatureCode::kFlagReads + 0xC0}, {"confirm dispatch", FeatureCode::kDispatch},
                                                       {"title layout bind", FeatureCode::kLayoutBind}, {"texture copy", FeatureCode::kTextureCopy},
                                                       {"layout resource getter", FeatureCode::kLayoutGetter}};
    for (const auto& [name, at] : places) {
        CHECK(IsAt(WholeMap(), kSurveyExitGame, name, "VERIFIED", at));
    }
    CHECK(After(WholeMap(), "  value Exit Game / title layout resource field: ") == "0x110");
    CHECK(After(WholeMap(), "  value Exit Game / parsed layout field: ") == "0x180");
    CHECK(FeatureIs(WholeMap(), "Exit Game", "VERIFIED"));
}
void RenderResolution() {
    CHECK(IsAt(WholeMap(), kSurveyResolution, "colour target size 1", "VERIFIED", FeatureCode::kResolution));
    for (const char* name : {"Render Resolution", "Render Resolution 480p", "Render Resolution 720p", "Render Resolution 1440p", "Render Resolution 1800p",
                             "Render Resolution 4K"}) {
        CHECK(FeatureIs(WholeMap(), name, "VERIFIED"));
    }
    CHECK(FeatureIs(WholeMap(), "Render Resolution Native", "NOT_APPLICABLE"));
    const LineList without = MapWith([](FeatureCode& code) { Erase(code, FeatureCode::kResolution, 0x100); });
    CHECK(FeatureIs(without, "Render Resolution 4K", "MISSING") && FeatureIs(without, "True Ultrawide", "MISSING"));
}
void WidePlaces() {
    for (int site = 0; site < WIDE_SITE_COUNT; ++site) {
        const uint32_t at = WidePlace(WideSite(site));
        const char* name = wide_site_name(WideSite(site));
        CHECK(at ? IsAt(WholeMap(), kSurveyWideView, name, "VERIFIED", at) : IsAt(WholeMap(), kSurveyWideView, name, "NOT_APPLICABLE"));
    }
}
void Ultrawide() {
    WidePlaces();
    CHECK(FeatureIs(WholeMap(), "True Ultrawide", "VERIFIED") && FeatureIs(WholeMap(), "HUD", "VERIFIED"));
    CHECK(Has(FeatureLine(WholeMap(), "True Ultrawide"), "the first render pass of the world")); // what the code does not tell is said
}
void AspectRatio() {
    CHECK(FeatureIs(WholeMap(), "True Aspect Ratio", "VERIFIED"));
    const LineList map = MapWith([](FeatureCode& code) { Erase(code, WidePlace(WIDE_SITE_FILL), 1); });
    CHECK(FeatureIs(map, "True Aspect Ratio", "MISSING") && FeatureIs(map, "Fades", "MISSING"));
}
// The feature lacks the place, and one that does not need it is still there.
void WideFeature(WideSite site, const char* feature, const char* other, uint32_t lead = 0) {
    const LineList map = MapWith([&](FeatureCode& code) { Erase(code, WidePlace(site) - lead, lead + 1); });
    CHECK(FeatureIs(WholeMap(), feature, "VERIFIED") && FeatureIs(map, feature, "MISSING") && FeatureIs(map, other, "UNIQUE"));
    CHECK(Has(FeatureLine(map, feature), wide_site_name(site)));
    CHECK(IsAt(map, kSurveyWideView, wide_site_name(site), "MISSING"));
}
void Cameras() {
    WideFeature(WIDE_SITE_LIMIT_FOV, "Remembrance camera", "Fades");
    // The code that leads to the render passes finds them by itself.
    const uint32_t passes = WidePlace(WIDE_SITE_PASSES);
    const LineList led = MapWith([&](FeatureCode& code) { Erase(code, passes, 1); });
    CHECK(IsAt(led, kSurveyWideView, wide_site_name(WIDE_SITE_PASSES), "UNIQUE", passes) && FeatureIs(led, "Destruction camera", "UNIQUE"));
    WideFeature(WIDE_SITE_PASSES, "Destruction camera", "Fades", uint32_t(WideCode("CUSA10602-1.04", WIDE_SITE_PASSES).site));
}
void Culling() { WideFeature(WIDE_SITE_MARKER, "Culling", "Fades"); }
void Conversions() {
    CHECK(IsAt(WholeMap(), kSurveyWideView, "conversion of the engine", "UNIQUE", kEngineConversion));
    CHECK(IsAt(WholeMap(), kSurveyWideView, "conversion of the interface", "UNIQUE", kInterfaceConversion));
    CHECK(FeatureIs(WholeMap(), "Coordinate conversion", "UNIQUE"));
    CHECK(FeatureIs(MapOf(TheEdition()), "Coordinate conversion", "MISSING"));
}
void Transitions() { WideFeature(WIDE_SITE_TILE_ROWS, "Transitions", "Fades"); }
void Thumbnails() {
    CHECK(IsAt(WholeMap(), kSurveyThumbnails, "surface detiler", "VERIFIED", FeatureCode::kDetiler));
    for (uint32_t i = 0; i < 3; ++i) {
        CHECK(IsAt(WholeMap(), kSurveyThumbnails, "thumbnail encoder call " + std::to_string(i + 1), "VERIFIED", FeatureCode::kEncoderCalls + 0x20 * i));
    }
    CHECK(FeatureIs(WholeMap(), "Save thumbnails", "VERIFIED"));
}
void MenuButtons() {
    constexpr MenuCode kMenu = FeatureCode::kMenu;
    const std::pair<const char*, uint32_t> places[] = {{"enter button query", kMenu.query}, {"layout test", kMenu.layout}, {"key setup", kMenu.setup},
                                                       {"default Confirm and Cancel", kMenu.defaults}, {"icon picker", kMenu.picker},
                                                       {"Confirm and Cancel icons", kMenu.icons}};
    for (const auto& [name, at] : places) {
        CHECK(IsAt(WholeMap(), kSurveyMenuButtons, name, "VERIFIED", at));
    }
    CHECK(FeatureIs(WholeMap(), "Japanese Menu Buttons", "VERIFIED"));
}
// These go by the files, so the map repeats what the survey of the files says.
void Icons() {
    const SurveyState state = FeatureOf(SurveyOf(WholeGame()), kSurveyPrompts).state;
    CHECK(state != SurveyState::kVerified && state != SurveyState::kMatched);
    CHECK(StateIn(FeatureLine(WholeMap(), "Xbox icons")) != "VERIFIED" && Has(FeatureLine(WholeMap(), "Xbox icons"), "open: Controller prompts: "));
    CHECK(FeatureIs(WholeMap(), "PlayStation icons", "NOT_APPLICABLE"));
}
void Mods() {
    CHECK(FeatureIs(WholeMap(), "Mods", "NOT_APPLICABLE") && Has(FeatureLine(WholeMap(), "Mods"), "names the builds it is for"));
}
void Translations() {
    CHECK(StateIn(FeatureLine(WholeMap(), "Translations")) == "MISSING" && Has(FeatureLine(WholeMap(), "Translations"), "letters of its own"));
    CHECK(Says(WholeMap(), "  title file ROBO_KO.CPK gui/title.ftx: "));
}
void Fonts() {
    CHECK(FeatureIs(WholeMap(), "Fonts", "MISSING") && Has(After(WholeMap(), "  archives with a font: "), "ROBO_CN.CPK"));
    size_t absent = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        const RealImage* image = RealImageOf(build);
        if (!image) {
            ++absent;
            continue;
        }
        const About about(build.label);
        const std::vector<GameBuild> others = AllBut(build);
        const std::vector<mods::GlyphPageForm> forms = mods::FindGlyphPages(std::span(image->guest.bytes).first(image->guest.size), others);
        size_t wrong = 0, found = 0;
        for (const mods::GlyphPageForm& form : forms) {
            for (const TextLanguage& language : build.text_languages) {
                if (form.found && form.sha256 == mods::GlyphPageSha256(build, form.font, language.key)) {
                    ++(form.found == 1 && form.address == mods::GlyphPageAddress(build, form.font, language.key) ? found : wrong);
                }
            }
        }
        // The Asian edition's letters are its own: with it unknown, nothing here has their form.
        CHECK(!wrong && (found == 0) == (std::string_view(build.title_id) == "CUSA18093"));
    }
    if (absent) {
        Skip(std::to_string(absent) + " of the 9 real boot images are not here: their letters");
    }
}
void Lzcnt() {
    const auto known = std::find_if(std::begin(lzcnt_builds), std::end(lzcnt_builds), [](const LzcntBuild& b) { return std::string_view(b.build) == "CUSA10602-1.04"; });
    CHECK(Says(WholeMap(), "  lzcnt: " + std::to_string(known->count) + " places as offset+length=build.shape of its table, 0 without a known shape"));
    CHECK(FeatureIs(WholeMap(), "LZCNT", "UNIQUE"));
    const LineList more = MapWith([](FeatureCode& code) { code.Put(0x1000, "f34d0fbdfc"); });
    CHECK(Says(more, "  lzcnt: " + std::to_string(known->count + 1) + " places ") && Says(more, " 0x1000"));
}
// Each cheat needs its own places and no other cheat's.
void Cheats() {
    const BuildSurvey survey = SurveyOf(WholeGame());
    for (int site = 0; site < CHEAT_SITE_COUNT; ++site) {
        const uint32_t at = FeatureCode::CheatAt(site) + uint32_t(CheatCode("CUSA10602-1.04", CheatSite(site)).site);
        const LineList map = MapWith([&](FeatureCode& code) { Erase(code, FeatureCode::CheatAt(site), 0x80); });
        const auto first = std::find_if(survey.code.points.begin(), survey.code.points.end(),
                                        [](const SurveyedPoint& point) { return std::string_view(point.feature) == kSurveyCheats; });
        const SurveyedPoint& point = *(first + site);
        CHECK(IsAt(WholeMap(), kSurveyCheats, point.found.name, "VERIFIED", at) && IsAt(map, kSurveyCheats, point.found.name, "MISSING"));
        for (int cheat = 0; cheat < CHEAT_COUNT; ++cheat) {
            const std::string name = std::string("Cheat ") + cheat_info(CheatId(cheat))->name;
            const bool needed = cheat_sites_needed(CheatId(cheat)) >> site & 1;
            CHECK(FeatureIs(WholeMap(), name, "VERIFIED") && FeatureIs(map, name, needed ? "MISSING" : "UNIQUE"));
        }
    }
}

void PlaceMissing() {
    const LineList map = MapWith([](FeatureCode& code) { code.Put(FeatureCode::kScene, "cc"); });
    CHECK(IsAt(map, kSurveySkipIntro, "logo scene code", "MISSING") && IsAt(map, kSurveySkipIntro, "button poll call", "UNIQUE", FeatureCode::kPollCall));
    CHECK(Has(PlaceOf(map, kSurveySkipIntro, "button poll call").line, "found by structure"));
    const LineList blind = MapWith([](FeatureCode& code) {
        code.Put(FeatureCode::kScene, "cc");
        code.Put(FeatureCode::kPoll, "cc");
    });
    CHECK(IsAt(blind, kSurveySkipIntro, "button poll call", "UNRESOLVED"));
    CHECK(Has(PlaceOf(blind, kSurveySkipIntro, "button poll call").line, "hangs on logo scene code"));
    CHECK(Has(PlaceOf(map, kSurveySkipIntro, "logo scene code").line, "closest at 0x200, "));
    CHECK(Has(After(map, "  missing features: "), "Skip Intro") && FeatureIs(map, "Exit Game", "VERIFIED"));
}
void PlaceTwice() {
    const LineList map = MapWith([](FeatureCode& code) { code.Scene(0x1000); });
    CHECK(IsAt(map, kSurveySkipIntro, "logo scene code", "AMBIGUOUS") && Has(PlaceOf(map, kSurveySkipIntro, "logo scene code").line, "expected 1, found 2"));
    CHECK(Has(After(map, "  ambiguous features: "), "Skip Intro"));
}
void PlaceInvalid() {
    const LineList map = MapWith([](FeatureCode& code) { code.Put(FeatureCode::kPoll, "cc"); });
    CHECK(IsAt(map, kSurveySkipIntro, "button poll function", "INVALID", FeatureCode::kPoll));
    CHECK(Has(PlaceOf(map, kSurveySkipIntro, "button poll function").line, "code differs"));
    CHECK(Has(After(map, "  refused features: "), "Skip Intro") && FeatureIs(map, "Skip Intro", "INVALID"));
}
void RelationBroken() {
    const LineList map = MapWith([](FeatureCode& code) { code.Call(FeatureCode::kMenu.picker + 0x1e, FeatureCode::kMenu.query); });
    CHECK(IsAt(map, kSurveyMenuButtons, "icon picker", "INVALID", FeatureCode::kMenu.picker));
    CHECK(Has(PlaceOf(map, kSurveyMenuButtons, "icon picker").line, "the icon picker does not ask the layout test"));
    CHECK(FeatureIs(map, "Japanese Menu Buttons", "INVALID"));
}

void Overlapping() {
    CHECK(After(WholeMap(), "  conflicts between features: ") == "none");
    const LineList map = MapOfSurvey(WholeGame(), [](BuildSurvey& survey) {
        survey.code.replaced.push_back({kSurveyExitGame, {FeatureCode::kPollCall + 2, 5}});
    });
    CHECK(After(map, "  conflicts between features: ") == "Skip Intro and Exit Game at 0x218");
}
void PartialMatch() {
    const LineList map = MapWith([](FeatureCode& code) { Erase(code, FeatureCode::kFlagGetter, FeatureCode::kSize - FeatureCode::kFlagGetter); });
    CHECK(FeatureIs(map, "Skip Intro", "VERIFIED") && FeatureIs(map, "Exit Game", "MISSING") && FeatureIs(map, "Japanese Menu Buttons", "MISSING"));
    CHECK(FeatureIs(map, "Cheat Infinite Health", "MISSING") && Has(After(map, kResult), "looked into whole"));
}
void AnotherRegion() {
    const std::string closest = After(WholeMap(), "  closest reference: ");
    CHECK(closest.ends_with("evidence only, none of its tables is used for this game"));
    // Every place of the American 1.01, all moved by the same distance.
    const LineList map = MapOfSurvey(WholeGame(), [](BuildSurvey& survey) {
        const auto of = std::find(survey.code.compared.begin(), survey.code.compared.end(), "CUSA19610-1.01") - survey.code.compared.begin();
        for (SurveyedPoint& point : survey.code.points) {
            const uint32_t there = point.known.at(size_t(of));
            point.found.found = point.found.expected = there != 0;
            point.found.offset = there ? there + 0x20 : 0;
        }
    });
    CHECK(After(map, "  closest reference: ").starts_with("B;"));
    CHECK(Has(After(map, "  reference B: "), "0 places at the same offset, ") && Has(After(map, "  reference B: "), " 1 distances, "));
    CHECK(Has(After(map, kResult), "not supported") && !Proven(map));
}
void NoProfile() {
    const LineList map = DiagnosedMap(UsaWith(LabEboot(LabBuild(kUsa100), kCodeByte)));
    CHECK(After(map, "  closest reference: ") == "none" && FeatureIs(map, "Skip Intro", "MISSING") && !Proven(map));
}

// ------------------------------------------------------------- every supported build ---

void OfRealImage(const GameBuild& build) {
    const RealImage* image = RealImageOf(build);
    if (!image) {
        Skip(std::string("the real boot image of ") + build.label + " is not here (cache\\test-images or TSR_TEST_IMAGES)");
        return;
    }
    for (const Surveyed& surveyor : kSurveyors) {
        const About about(std::string(surveyor.feature) + " of the real " + build.label);
        const Tally tally = Discover(*image, build, surveyor);
        CHECK(!tally.wrong && tally.right && !tally.open);
    }
}

void OfRealSource(const GameBuild& build, const GameSource& source, const std::string& sfo) {
    const std::vector<GameBuild> others = AllBut(build);
    const UnsupportedReport report = DiagnoseUnsupportedBuild(source, sfo, others);
    const LineList map = MapIn(report.lines);
    CHECK(WholeReport(report.lines) && Joined(report.lines).size() <= kMostLogBytes && !Proven(map));
    for (const char* feature : {"Skip Intro", "Exit Game", "Render Resolution 4K", "True Ultrawide", "Save thumbnails", "Japanese Menu Buttons"}) {
        CHECK(FeatureIs(map, feature, "VERIFIED"));
    }
    const BuildSurvey known = SurveyOf(source, sfo, SupportedBuilds()), hidden = SurveyOf(source, sfo, others);
    for (const SurveyedPoint& point : hidden.code.points) {
        const auto same = std::find_if(known.code.points.begin(), known.code.points.end(), [&](const SurveyedPoint& other) {
            return std::string_view(other.feature) == point.feature && std::string_view(other.found.name) == point.found.name;
        });
        CHECK(point.found.found != 1 || (same != known.code.points.end() && same->found.offset == point.found.offset));
    }
    const auto table = std::find_if(std::begin(lzcnt_builds), std::end(lzcnt_builds), [&](const LzcntBuild& b) { return b.build == CodeBuildKey(build); });
    CHECK(hidden.code.lzcnt.size() == table->count);
    for (size_t i = 0; i < table->count; ++i) {
        const uint32_t begin = table->offsets[i], end = begin + table->shapes[i].length;
        CHECK(std::any_of(hidden.code.lzcnt.begin(), hidden.code.lzcnt.end(), [&](const LzcntSite& site) {
            return site.offset < end && begin < site.offset + std::max<uint32_t>(site.length, 1);
        }));
    }
}

// The prepared game, or the version as its packages install it.
void OfRealGame(const GameBuild& build) {
    const About about(std::string("the real ") + build.label);
    if (const fs::path folder = RealGame(build); !folder.empty()) return OfRealSource(build, *OpenFolderSource(folder), ReadWhole(folder / "sce_sys" / "param.sfo"));
    const auto games = realfiles::LayeredGames(build);
    if (games.empty()) return Skip(std::string("neither a local game folder nor all the packages of ") + build.label + ": its whole diagnosis");
    OfRealSource(build, *games.front(), games.front()->Sfo());
}

template <size_t kBuild> void OfBuild() {
    const GameBuild& real = SupportedBuilds()[kBuild];
    const GameBuild& build = LabBuild(BuildKey(real));
    const Files game = WithEboot(LabGame(build), LabEboot(build, kCodeByte));
    const LineList map = MapOf(game);
    CHECK(WholeReport(Diagnose(game).lines) && MatchOfEboot(map) == "CONTENTS_DIFFER" && !Proven(map));
    const std::string eboot = After(map, kEboot);
    CHECK(Has(eboot.substr(eboot.find("; closest ")), " " + Letter(BuildKey(build)) + " ") && StateIn(After(map, kLibcLine)) == "IDENTICAL");
    const Port port;
    const InstallResult result = europe::Refuse(port, kFolder, port.Source("game", game), PackageKind::kAny, Status::kUnknownExecutable, Replacing());
    CHECK(WholeReport(result.diagnostics));
    OfRealImage(real);
    OfRealGame(real);
}

void CanonicalVariant() {
    const LineList map = DiagnosedMap(UsaWith(LabEboot(LabBuild(kUsa100), kSameSizeComment)));
    CHECK(MatchOfEboot(map) == "REPACKAGED" && Proven(map) && Has(After(map, kResult), "not supported"));
}
void KnownAlternative() {
    const GameBuild& build = LabBuild("CUSA19620-1.01");
    const LineList map = MapOf(WithEboot(LabGame(build), LabEboot(build, size_t(1))));
    CHECK(Proven(map) && After(map, kEboot).ends_with(": E"));
}
// Europe runs the American code, so the two are one reference and no proof of each other.
void SharedExecutable() {
    CHECK(After(MapOf(LabGame(LabBuild("CUSA19620-1.01"))), kEboot).ends_with(": B E"));
    CHECK(Has(After(WholeMap(), "  references: "), "D=CUSA19620-1.00 (code of A) E=CUSA19620-1.01 (code of B)"));
    CHECK(After(WholeMap(), "  reference D: ").empty() && !After(WholeMap(), "  reference A: ").empty());
    CHECK(AllBut(SupportedBuilds()[0]).size() == 7 && AllBut(SupportedBuilds()[5]).size() == 8);
}
void NoReference() {
    const LineList map = DiagnosedMap(WholeGame());
    CHECK(!Proven(map) && FeatureIs(map, "Skip Intro", "VERIFIED") && FeatureIs(map, "Cheat One Hit Kill", "VERIFIED"));
}
void ReferenceRemoved() {
    const LineList with = MapOf(TheEdition(), WithEdition()), without = MapOf(TheEdition());
    CHECK(MatchOfEboot(with) == "IDENTICAL" && Proven(with) && MatchOfEboot(without) != "IDENTICAL" && !Proven(without));
    const std::vector<GameBuild> early = [] {
        std::vector<GameBuild> builds(Labs().begin(), Labs().end());
        std::erase_if(builds, [](const GameBuild& build) { return CodeBuildKey(build) == "CUSA10602-1.04" || CodeBuildKey(build) == "CUSA19610-1.02"; });
        return builds;
    }();
    // Without the two builds of the same form, nothing of it is taken for proven.
    const LineList map = MapOf(WholeGame(), early);
    for (const char* feature : {"Cheat Infinite Health", "Japanese Menu Buttons"}) {
        const std::string state = StateIn(FeatureLine(map, feature));
        CHECK(!state.empty() && state != "VERIFIED");
    }
    CHECK(!Has(Joined(map), "CUSA10602-1.04"));
}
void Independent() {
    size_t looked = 0, right = 0;
    for (const GameBuild& build : SupportedBuilds()) {
        if (build.code_build[0]) {
            continue; // it shares an American executable
        }
        const RealImage* image = RealImageOf(build);
        if (!image) {
            Skip(std::string("the real boot image of ") + build.label + " is not here");
            continue;
        }
        ++looked;
        for (const Surveyed& surveyor : kSurveyors) {
            const Tally tally = Discover(*image, build, surveyor);
            right += tally.right;
            CHECK(!tally.wrong);
        }
    }
    CHECK(!looked || right > looked * 50);
}
// The registered places are opened after the search and only compared: the same build again, now known, agrees with them.
void KeptReference() {
    for (const GameBuild& build : SupportedBuilds()) {
        const RealImage* image = RealImageOf(build);
        if (!image) {
            Skip(std::string("the real boot image of ") + build.label + " is not here");
            continue;
        }
        for (const Surveyed& surveyor : kSurveyors) {
            CodeSurvey survey{};
            surveyor.survey(image->guest.bytes.data(), image->guest.size, nullptr, &survey);
            CHECK(survey.validated && !survey.problem[0]);
            for (size_t i = 0; i < survey.point_count; ++i) {
                CHECK(survey.points[i].offset == survey.known(CodeBuildKey(build).c_str(), i));
            }
        }
    }
}

void UpdatePackage() {
    const GameBuild& update = LabBuild("CUSA19610-1.02");
    const Files files = WithEboot(LabUpdate(update), LabEboot(update, kCodeByte));
    const Port port;
    const InstallResult result = Refused(port, kPackage, Put(port, kPackage, "update", files), kUpdate, Status::kUnsupportedBuild);
    const LineList map = MapIn(result.diagnostics);
    CHECK(WholeReport(result.diagnostics) && Says(map, "  unavailable: the archives of the base game are not part of this update"));
    CHECK(After(map, kEvidence) == "incomplete");
}
void ExtractedFolder() {
    const Port port;
    const Files game = WholeGame();
    const InstallResult folder = Refused(port, kFolder, Put(port, kFolder, "game", game), kBase, Status::kUnsupportedBuild);
    const InstallResult package = Refused(port, kPackage, Put(port, kPackage, "game", game), kBase, Status::kUnsupportedBuild);
    CHECK(WholeReport(folder.diagnostics) && MapIn(folder.diagnostics) == MapIn(package.diagnostics));
}
void BaseWithUpdate() {
    const Files update = WithEboot(europe::OlderUpdate(), LabEboot(europe::Update(), kCodeByte));
    const InstallResult result = europe::RefusePair(europe::Reported(), update, Status::kUnsupportedBuild);
    CHECK(WholeReport(result.diagnostics) && !Proven(MapIn(result.diagnostics)));
}
void NothingChanged() {
    const Port port;
    Prepare(port, LabBuild(kUsa100));
    for (const InstallSource from : {kFolder, kPackage}) {
        Refused(port, from, Put(port, from, "game", WholeGame()), kBase, Status::kUnsupportedBuild); // checks games, settings and sources
        CHECK(LabHolds(port, LabBuild(kUsa100), LabGame(LabBuild(kUsa100))));
    }
}

constexpr Scenario kScenarios[] = {
    {166, "a known executable", KnownExecutable},
    {167, "an unknown executable", UnknownExecutable},
    {168, "an equivalent executable in another packaging", OtherPackaging},
    {169, "an executable of another structure", OtherStructure},
    {170, "a loaded segment changed", LoadedSegmentChanged},
    {171, "a segment that is not loaded changed", UnusedSegmentChanged},
    {172, "no canonical identity", NoCanonicalIdentity},
    {173, "an unknown VERSION", UnknownVersions},
    {174, "an unknown APP_VER", UnknownAppVer},
    {175, "a known TITLE_ID with another VERSION", KnownTitleOtherVersion},
    {176, "CUSA18093 VERSION 01.00", Asia100},
    {177, "CUSA18093 VERSION 01.01", Asia101},
    {178, "CUSA18093 VERSION 01.02", Asia102},
    {179, "the European variant of the reports", ReportedEuropean},
    {180, "known modules", KnownModules},
    {181, "unknown modules", UnknownModules},
    {182, "a module cut off or absent", PartialModule},
    {183, "modules of two builds", MixedModules},
    {184, "an incomplete executable", IncompleteFile},
    {185, "the selected game stays as it was", SourceUnchanged},
    {186, "Skip Intro", SkipIntro},
    {187, "Exit Game", ExitGame},
    {188, "the render resolutions", RenderResolution},
    {189, "True Ultrawide", Ultrawide},
    {190, "True Aspect Ratio", AspectRatio},
    {191, "the cameras", Cameras},
    {192, "culling", Culling},
    {193, "coordinate conversion", Conversions},
    {194, "transitions", Transitions},
    {195, "save thumbnails", Thumbnails},
    {196, "Japanese Menu Buttons", MenuButtons},
    {197, "button icons", Icons},
    {198, "mods", Mods},
    {199, "translations", Translations},
    {200, "fonts", Fonts},
    {201, "LZCNT", Lzcnt},
    {202, "the eleven cheats, each by its places", Cheats},
    {203, "a place that is missing", PlaceMissing},
    {204, "a place that is there twice", PlaceTwice},
    {205, "a place with other code", PlaceInvalid},
    {206, "a broken relation", RelationBroken},
    {207, "features that overlap", Overlapping},
    {208, "a partial match", PartialMatch},
    {209, "the structure of another region", AnotherRegion},
    {210, "no known structure", NoProfile},
    {211, "USA 1.00", OfBuild<0>},
    {212, "USA 1.01", OfBuild<1>},
    {213, "USA 1.02", OfBuild<2>},
    {214, "Europe 1.00", OfBuild<3>},
    {215, "Europe 1.01", OfBuild<4>},
    {216, "Japan 1.00", OfBuild<5>},
    {217, "Japan 1.03", OfBuild<6>},
    {218, "Japan 1.04", OfBuild<7>},
    {219, "Asia 1.00, VERSION 01.01", OfBuild<8>},
    {220, "a canonical variant", CanonicalVariant},
    {221, "a registered other packaging", KnownAlternative},
    {222, "an executable two regions share", SharedExecutable},
    {223, "an image without a reference of its own", NoReference},
    {224, "the expected reference removed", ReferenceRemoved},
    {225, "found without the build's own reference", Independent},
    {226, "compared with the reference kept apart", KeptReference},
    {227, "an update package", UpdatePackage},
    {228, "an extracted folder", ExtractedFolder},
    {229, "a base game with its update", BaseWithUpdate},
    {230, "nothing is changed for good", NothingChanged},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, build map", argc, argv); }
