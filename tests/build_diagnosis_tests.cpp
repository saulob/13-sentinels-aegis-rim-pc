// Issues 3 and 5: what the port finds in a version it does not support, and the one report of it that a player can read,
// save or send. The pages are drawn without a window, and nothing connects to the service.
#include "edition_lab.h"
#include "feature_lab.h"

#include <memory>
#include <type_traits>

#include "controller_prompts.h"
#include "cpk_patch.h"
#include "game_install_ui.h"
#include "headless_ui.h"
#include "incident_page.h"
#include "incident_report.h"
#include "install_report.h"
#include "json_lite.h"
#include "log_scrubber.h"

using namespace edition;

namespace {

using State = SurveyState;
using Status = InstallStatus;

constexpr InstallSource kSources[] = {kFolder, kPackage};
constexpr char kLibc[] = "sce_module/libc.prx", kCanonicalLine[] = "  canonical identity (13S-CANON-EXE-V1): ";
constexpr char kInBase[] = "expected in the base game, which is not part of this update: ";
constexpr const char* kCodeFeatures[] = {kSurveyCpu, kSurveySkipIntro, kSurveyExitGame, kSurveyResolution, kSurveyThumbnails, kSurveyMenuButtons,
                                         kSurveyCheats, kSurveyWideView};

size_t Count(std::string_view text, std::string_view part) {
    size_t count = 0;
    for (size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, at + part.size())) {
        ++count;
    }
    return count;
}
bool Lacks(const std::vector<std::string>& lines, std::string_view line) {
    return std::find(lines.begin(), lines.end(), line) == lines.end();
}

Files EditionWith(const std::string& eboot) { return WithEboot(TheEdition(), eboot); }
Files EditionNamed(const std::string& sfo) { return Overlay(TheEdition(), {{"sce_sys/param.sfo", sfo}}); }

std::vector<std::string> SectionOf(const std::vector<std::string>& lines, const std::string& feature) {
    auto line = std::find_if(lines.begin(), lines.end(), [&](const std::string& text) { return text.starts_with("  " + feature + ": "); });
    std::vector<std::string> section;
    for (; line != lines.end() && (section.empty() || line->starts_with("    ")); ++line) {
        section.push_back(*line);
    }
    return section;
}

using States = std::vector<std::pair<std::string, State>>;
States StatesOf(const BuildSurvey& survey) {
    States states;
    for (const FeatureSurvey& feature : survey.features) {
        states.emplace_back(feature.name, feature.state);
    }
    return states;
}

// ------------------------------------------------------------- the executables ---

void KnownBuild() {
    for (const GameBuild& build : Labs()) {
        const About made_up(std::string("the made-up ") + build.label);
        const Files game = LabGame(build);
        const UnsupportedReport report = Diagnose(game);
        CHECK(report.recognized && !report.game.edition && report.game.name == build.label);
        CHECK(HasLine(report.lines, std::string("  eboot.bin is the executable of ") + build.label));
        CHECK(HasLine(report.lines, "  recognized as: official"));
        CHECK(HasLine(report.lines, "  compatibility proven: the supported file itself"));
        const BuildSurvey survey = SurveyOf(game);
        for (const char* name : {kSurveyBootImage, kSurveyModules, kSurveyLanguages}) {
            CHECK(Is(survey, name, State::kVerified));
        }
        for (const char* name : kCodeFeatures) { // the made-up executables do not hold the registered code
            CHECK(Is(survey, name, State::kUnsupported));
        }
    }
    size_t real = 0;
    std::string updates;
    for (const GameBuild& build : SupportedBuilds()) {
        const fs::path game = RealGame(build);
        if (game.empty()) {
            continue;
        }
        ++real;
        const About folder(std::string(build.label) + " in " + Relative(game, SourceFolder()));
        const BuildSurvey survey = SurveyOf(*OpenFolderSource(game), ReadWhole(game / "sce_sys" / "param.sfo"), SupportedBuilds());
        for (const char* name : {kSurveyBootImage, kSurveyImports, kSurveyModules}) {
            CHECK(Is(survey, name, State::kVerified));
        }
        const bool archives = std::any_of(build.text_languages.begin(), build.text_languages.end(),
                                          [&](const TextLanguage& language) { return Exists(game / language.archive); });
        const FeatureSurvey& languages = FeatureOf(survey, kSurveyLanguages);
        CHECK(survey.update_alone == (IsUpdateBuild(build) && !archives));
        if (survey.update_alone) {
            updates += (updates.empty() ? "" : ", ") + std::string(build.label);
            CHECK(Is(languages, State::kNotChecked) && BeginsWith(languages, kInBase));
        } else {
            CHECK(Is(languages, State::kVerified));
        }
        for (const char* name : kCodeFeatures) {
            CHECK(Is(survey, name, State::kVerified));
            CHECK(Because(FeatureOf(survey, name), "the registered code of " + CodeBuildKey(build)));
        }
        CHECK(HasLine(FeatureOf(survey, kSurveyBootImage).details, "size and entry of " + CodeBuildKey(build)));
        CHECK(survey.patch_sites > 0 && survey.overlapping_sites == 0);
    }
    if (!real) {
        Skip("no local game files (game\\prepared, game\\work): the survey of real supported builds");
    }
    if (!updates.empty()) {
        Skip("the languages of the real " + updates + ": the local folders hold the update without the archives of its base game");
    }
}

void EquivalentVariant() {
    for (const char* key : {kUsa100, kAsia100}) {
        const GameBuild& build = LabBuild(key);
        const Files official = LabGame(build), variant = WithEboot(official, LabEboot(build, kSameSizeComment));
        CHECK(variant.at("eboot.bin") != official.at("eboot.bin"));
        const std::vector<std::string> lines = Diagnose(variant).lines;
        CHECK(HasLine(lines, std::string("  eboot.bin is another packaging of the executable of ") + build.label));
        CHECK(HasLine(lines, "  recognized as: equivalent"));
        CHECK(HasLine(lines, "  compatibility proven: everything the loader uses is the supported executable's"));
        CHECK(StatesOf(SurveyOf(variant)) == StatesOf(SurveyOf(official)));
    }
    const GameBuild& europe = LabBuild("CUSA19620-1.01");
    const std::vector<std::string> lines = Diagnose(WithEboot(LabGame(europe), LabEboot(europe, size_t(1)))).lines;
    CHECK(HasLine(lines, "  recognized as: known variant"));
    CHECK(HasLine(lines, "  compatibility proven: a known packaging of the supported executable"));
}

void UnknownVariant() {
    for (const char* key : {kUsa100, kAsia100}) {
        const GameBuild& build = LabBuild(key);
        for (const char* change : {kCodeByte, kConstantsByte, kDataByte, kSdkVersion}) {
            const Files game = WithEboot(LabGame(build), LabEboot(build, change));
            const UnsupportedReport report = Diagnose(game);
            CHECK(report.game.name == build.label);
            CHECK(Says(report.lines, "  eboot.bin matches no supported executable ("));
            CHECK(HasLine(report.lines, "  recognized as: unknown"));
            CHECK(HasLine(report.lines, "  compatibility unknown: code or data the loader uses is no supported executable's"));
            CHECK(SurveyOf(game).Count(State::kVerified) == 0);
        }
    }
}

void IncompatibleExecutable() {
    const Files text = EditionWith("not an executable");
    const std::vector<std::string> lines = Diagnose(text).lines;
    CHECK(HasLine(lines, "  recognized as: unsupported format"));
    CHECK(HasLine(lines, "  compatibility unknown: only a decrypted PS4 executable can be read"));
    const BuildSurvey survey = SurveyOf(text);
    CHECK(Is(survey, kSurveyBootImage, State::kUnsupported));
    for (const char* name : kCodeFeatures) {
        CHECK(Is(survey, name, State::kNotChecked));
        CHECK(Has(FeatureOf(survey, name).reason, "eboot.bin: expected PS4 SELF"));
    }
    const Files other = EditionWith(LabEboot(LabBuild(kUsa100)));
    CHECK(HasLine(Diagnose(other).lines, "  recognized as: another build's"));
    CHECK(HasLine(Diagnose(other).lines, "  compatibility refused: the executable of another build than param.sfo names"));
    const Port port;
    for (const Files& game : {text, other}) {
        for (const InstallSource from : kSources) {
            Refused(port, from, Put(port, from, "game", game), kBase, Status::kUnsupportedBuild);
        }
    }
}

// The lines that do not depend on where the game was read from.
std::vector<std::string> OfTheGame(const std::vector<std::string>& lines) {
    std::vector<std::string> kept;
    for (const std::string& line : lines) {
        if (line.starts_with("Files: ")) {
            break;
        }
        if (!line.starts_with("  source: ")) {
            kept.push_back(line);
        }
    }
    return kept;
}

void DiagnosedFrom(InstallSource from) {
    const Port port;
    const InstallResult result = Refused(port, from, Put(port, from, "game", TheEdition()), kBase, Status::kUnsupportedBuild);
    CHECK(!result.diagnostics.empty() && result.diagnostics.front() == kDiagnosticsBegin && result.diagnostics.back() == kDiagnosticsEnd);
    CHECK(HasLine(result.diagnostics, from == kFolder ? "  source: game folder" : "  source: package"));
    CHECK(OfTheGame(result.diagnostics) == OfTheGame(Diagnose(TheEdition()).lines));
    CHECK(result.diagnosed.name == kEditionLabel && result.diagnosed.title_id == "CUSA18093");
    CHECK(result.diagnosed.app_ver == "01.00" && result.diagnosed.sfo_version == "01.02");
    CHECK(result.diagnosed.eboot_sha256 == Sha256(TheEdition().at("eboot.bin")));
}
void ByPackage() { DiagnosedFrom(kPackage); }
void ByFolder() { DiagnosedFrom(kFolder); }

void CanonicalIdentity() {
    const std::string own = kCanonicalLine + Canonical(TheEdition().at("eboot.bin"));
    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    CHECK(HasLine(lines, own));
    for (const char* module : kBundledModules) {
        CHECK(HasLine(lines, kCanonicalLine + Canonical(TheEdition().at(std::string("sce_module/") + module))));
    }
    for (const Change& change : kPackagingChanges) {
        const Files game = EditionWith(Changed(EditionSpec(), change));
        CHECK(game.at("eboot.bin") != TheEdition().at("eboot.bin"));
        CHECK(HasLine(Diagnose(game).lines, own));
    }
    for (const LoadedChange& loaded : kLoadedChanges) {
        CHECK(Lacks(Diagnose(EditionWith(Changed(EditionSpec(), loaded.change))).lines, own));
    }
}

void SegmentHashes() {
    Spec spec = EditionSpec();
    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    size_t segments = 0;
    for (const Part& part : spec.parts) {
        if (part.inside < 0 && !part.bytes.empty() && part.type != kVersions) {
            ++segments;
            CHECK(Says(lines, ", SHA-256 " + Sha256(part.bytes)));
        }
    }
    CHECK(segments >= 6);
    const std::string code = PartOf(spec, kLoad).bytes, data = PartOf(spec, kLoad, 1).bytes;
    PartOf(spec, kLoad).bytes[0x80] ^= 1;
    const std::string changed = Joined(Diagnose(EditionWith(Pack(spec).file)).lines);
    CHECK(!Has(changed, Sha256(code)) && Has(changed, Sha256(PartOf(spec, kLoad).bytes)) && Has(changed, Sha256(data)));
}

void Modules() {
    const Files old = LabModules(LabBuild(kAsia100)), usa = LabModules(LabBuild("CUSA19610-1.02"));
    CHECK(old.at(kLibc) != usa.at(kLibc));
    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    for (const char* module : kBundledModules) {
        const std::string path = std::string("sce_module/") + module, file = TheEdition().at(path);
        CHECK(HasLine(lines, path + ": " + std::to_string(file.size()) + " bytes, SHA-256 " + Sha256(file)));
    }
    struct Case {
        Files game;
        State state;
        const char* reason;
    };
    const Case cases[] = {
        {TheEdition(), State::kAmbiguous, "whole, but of no supported build: libc.prx, libSceFios2.prx, libSceNpToolkit2.prx"},
        {Overlay(TheEdition(), old), State::kMatched, "the ones of CUSA18093 1.00 Asia"},
        {Overlay(TheEdition(), usa), State::kMatched, "the ones of CUSA19610 1.02 USA, CUSA10602 1.04 Japan"},
        {Overlay(Overlay(TheEdition(), old), {{kLibc, usa.at(kLibc)}}), State::kAmbiguous,
         "each is known, but no supported build has them together"},
        {Overlay(TheEdition(), {{kLibc, TheEdition().at(kLibc).substr(0, 500)}}), State::kUnsupported, "libc.prx ("},
        {Without(TheEdition(), kLibc), State::kMissing, "missing or unreadable: libc.prx"}};
    for (const Case& c : cases) {
        const BuildSurvey survey = SurveyOf(c.game);
        CHECK(Is(survey, kSurveyModules, c.state));
        CHECK(BeginsWith(FeatureOf(survey, kSurveyModules), c.reason));
    }
}

void ClosestProfile() {
    const BuildSurvey survey = SurveyOf(TheEdition());
    CHECK(survey.closest == std::vector<std::string>{"CUSA10602-1.04"} && survey.shared_forms == 4 && survey.compared_forms == 4);
    CHECK(HasLine(Diagnose(TheEdition()).lines,
                  "  closest structural profile: CUSA10602-1.04, 4 of 4 code forms; none of its patches is used for this game"));
    const Files without = EditionGame([](FeatureCode& code) { code.Put(FeatureCode::kScene, "cc"); });
    CHECK(HasLine(Diagnose(without).lines, "  closest structural profile: CUSA10602-1.04, CUSA19610-1.02, 3 of 4 code forms; none of its "
                                           "patches is used for this game"));
    const Files nothing = EditionWith(LabEboot(LabBuild(kUsa100), kCodeByte));
    CHECK(SurveyOf(nothing).closest.empty());
    CHECK(HasLine(Diagnose(nothing).lines, "  closest structural profile: none"));
}

void AmbiguousMatch() {
    struct Case {
        const char* feature;
        CodeChange change;
        const char* reason;
    };
    const Case cases[] = {
        {kSurveySkipIntro, [](FeatureCode& code) { code.Scene(0x1000); }, "not told apart: logo scene code"},
        {kSurveyExitGame, [](FeatureCode& code) { code.Copy(FeatureCode::kDispatch, 0x1100, 9); }, "not told apart: confirm dispatch"},
        {kSurveyResolution, [](FeatureCode& code) { code.Copy(FeatureCode::kResolution, 0x1200, 0x25); }, "not told apart: colour target size"},
        {kSurveyThumbnails, [](FeatureCode& code) { code.Copy(FeatureCode::kDetiler, 0x3000, 0x60); code.Call(0x1300, 0x3000); },
         "not told apart: surface detiler"},
        {kSurveyCpu, [](FeatureCode& code) { code.Put(FeatureCode::kLzcnt, "909090909090"); }, "not told apart: LZCNT instructions"}};
    for (const Case& c : cases) {
        const Files game = EditionGame(c.change);
        const BuildSurvey survey = SurveyOf(game);
        for (const char* name : kCodeFeatures) {
            CHECK(Is(survey, name, name == std::string_view(c.feature) ? State::kAmbiguous : State::kMatched));
        }
        CHECK(Because(FeatureOf(survey, c.feature), c.reason));
        CHECK(HasLine(Diagnose(game).lines, std::string("  ") + c.feature + ": AMBIGUOUS: " + c.reason));
    }
}

// ------------------------------------------------------------ incomplete games ---

void MissingInformation() {
    const std::string unversioned = Sfo({{"APP_VER", "01.00"}, {"CATEGORY", "gd"}, {"CONTENT_ID", kAsiaContentId}, {"TITLE", kGameTitle},
                                         {"TITLE_ID", "CUSA18093"}});
    const UnsupportedReport no_version = Diagnose(EditionNamed(unversioned));
    CHECK(HasLine(no_version.lines, "  VERSION: (missing)"));
    CHECK(no_version.game.name == "CUSA18093 APP_VER 01.00 VERSION (missing)");

    const Files no_eboot = Without(TheEdition(), "eboot.bin");
    CHECK(HasLine(Diagnose(no_eboot).lines, "eboot.bin: missing or unreadable"));
    CHECK(HasLine(Diagnose(no_eboot).lines, "  executable: none: missing or unreadable"));
    const BuildSurvey without_eboot = SurveyOf(no_eboot);
    CHECK(Is(without_eboot, kSurveyBootImage, State::kMissing) && Is(without_eboot, kSurveyImports, State::kNotChecked));
    for (const char* name : kCodeFeatures) {
        CHECK(Is(without_eboot, name, State::kNotChecked));
        CHECK(Because(FeatureOf(without_eboot, name), "eboot.bin is missing or cannot be read"));
    }

    Files no_archives = TheEdition();
    std::erase_if(no_archives, [](const auto& file) { return file.first.ends_with(".CPK"); });
    CHECK(HasLine(Diagnose(no_archives).lines, "Archives: none"));
    const BuildSurvey without_archives = SurveyOf(no_archives);
    for (const char* name : {kSurveyPrompts, kSurveyText, kSurveyInterface, kSurveyVoices}) {
        CHECK(Is(without_archives, name, State::kNotChecked));
        CHECK(Because(FeatureOf(without_archives, name), "no archive could be listed"));
    }
    CHECK(Is(without_archives, kSurveyLanguages, State::kMissing) && Is(without_archives, kSurveyKorean, State::kMissing));

    const std::string other_title = Sfo({{"APP_VER", "01.00"}, {"CATEGORY", "gd"}, {"CONTENT_ID", "XX0000-CUSA99999_00-0000000000000000"},
                                         {"TITLE", kGameTitle}, {"TITLE_ID", "CUSA99999"}, {"VERSION", "01.00"}});
    CHECK(HasLine(Diagnose(EditionNamed(other_title)).lines, "  region: unknown"));
    const FeatureSurvey languages = FeatureOf(SurveyOf(EditionNamed(other_title)), kSurveyLanguages);
    CHECK(Is(languages, State::kNotChecked) && Because(languages, "no supported build has this TITLE_ID"));

    const std::string other_game = Sfo({{"CATEGORY", "gd"}, {"TITLE", "Another Game"}, {"TITLE_ID", "CUSA00001"}});
    for (const std::string& sfo : {other_game, std::string("no param.sfo"), std::string()}) {
        const UnsupportedReport report = Diagnose(EditionNamed(sfo));
        CHECK(!report.recognized && report.lines.empty());
    }
}

void NothingFoundIn(const std::string& eboot, const char* kind, const char* compatibility) {
    const Files game = EditionWith(eboot);
    const std::vector<std::string> lines = Diagnose(game).lines;
    CHECK(HasLine(lines, std::string("  recognized as: ") + kind));
    CHECK(HasLine(lines, std::string("  compatibility ") + compatibility));
    const BuildSurvey survey = SurveyOf(game);
    CHECK(Is(survey, kSurveyBootImage, State::kUnsupported) && Is(survey, kSurveyImports, State::kNotChecked));
    for (const char* name : kCodeFeatures) {
        CHECK(Is(survey, name, State::kNotChecked));
        CHECK(BeginsWith(FeatureOf(survey, name), "eboot.bin: "));
    }
    CHECK(survey.closest.empty() && survey.patch_sites == 0);
}

void IncompleteFile() {
    const std::string& whole = TheEdition().at("eboot.bin");
    for (const size_t size : {whole.size() / 2, size_t(40), size_t(0)}) {
        NothingFoundIn(whole.substr(0, size), "incomplete", "none: the file is empty, cut off or lacks a segment");
    }
    const Files game = Overlay(TheEdition(), {{"ROBO_CN.CPK", TheEdition().at("ROBO_CN.CPK").substr(0, 0x900)}});
    CHECK(Says(Diagnose(game).lines, "  ROBO_CN.CPK: 2304 bytes, contents cannot be listed: "));
    const FeatureSurvey languages = FeatureOf(SurveyOf(game), kSurveyLanguages);
    CHECK(Is(languages, State::kAmbiguous) && Because(languages, "not proven to be read by this executable: Simplified Chinese"));
}

void CorruptedFile() {
    std::string damaged = TheEdition().at("eboot.bin");
    SetValue<uint64_t>(damaged, EntryOf(damaged, 0), uint64_t(200) << 20 | 0x804);
    NothingFoundIn(damaged, "corrupted", "none: the file is damaged");
}

// ------------------------------------------------------------ nothing is changed ---

// The game's code reaches the survey as constant bytes.
static_assert(std::is_same_v<decltype(&skip_intro_survey), void (*)(const uint8_t*, uint64_t, CodeSurvey*)>);
static_assert(std::is_same_v<decltype(&exit_game_survey), void (*)(const uint8_t*, uint64_t, CodeSurvey*)>);
static_assert(std::is_same_v<decltype(&capture_readback_survey), void (*)(const uint8_t*, uint64_t, CodeSurvey*)>);

void NothingExecuted() {
    for (const char* file : {"build_survey.cpp", "build_diagnostics.cpp", "install_report.cpp"}) {
        const std::string source = Read(SourceFolder() / "launcher" / file);
        CHECK(!source.empty());
        for (const char* word : {"_install(", "_apply", "VirtualAlloc", "VirtualProtect", "mprotect", "mmap", "CreateProcess", "ShellExecute",
                                 "posix_spawn", "execv", "system(", "popen", "dlopen", "LoadLibrary", "ofstream", "fopen", "WriteFile"}) {
            CHECK(!Has(source, word));
        }
    }
}

void NotAltered() {
    const TempFolder temp;
    const fs::path folder = temp.path() / "game";
    WriteTree(folder, TheEdition());
    const Snapshot before = Take(folder);
    const std::unique_ptr<GameSource> source = OpenFolderSource(folder);
    CHECK(DiagnoseUnsupportedBuild(*source, AsiaSfo(), Labs()).recognized);
    const GameExecutables files = ReadExecutables(*source, AsiaSfo(), Labs());
    SurveyBuild(*source, AsiaSfo(), files, Labs());
    CHECK(std::string(files.eboot.bytes.begin(), files.eboot.bytes.end()) == TheEdition().at("eboot.bin"));
    CHECK(Take(folder) == before);
}

void NotInstalled() {
    for (const Files& game : {TheEdition(), EditionNamed(AsiaSfo({.version = "01.03"}))}) {
        const Port port;
        for (const InstallSource from : kSources) {
            const fs::path path = Put(port, from, "game", game);
            for (const PackageKind kind : {kBase, kUpdate}) {
                Refused(port, from, path, kind, Status::kUnsupportedBuild);
            }
        }
        CHECK(port.GameFiles().empty() && !LastPreparedBuild(port.roots(), Labs()));
    }
}

// ------------------------------------------------------------------- the report ---

void EveryFeature() {
    const States expected{{kSurveyBootImage, State::kMatched},   {kSurveyImports, State::kMatched},    {kSurveyModules, State::kAmbiguous},
                          {kSurveyCpu, State::kMatched},         {kSurveySkipIntro, State::kMatched},  {kSurveyExitGame, State::kMatched},
                          {kSurveyResolution, State::kMatched},  {kSurveyThumbnails, State::kMatched}, {kSurveyMenuButtons, State::kMatched},
                          {kSurveyCheats, State::kMatched},      {kSurveyWideView, State::kMatched},   {kSurveyPrompts, State::kUnsupported},
                          {kSurveyLanguages, State::kMatched},   {kSurveyKorean, State::kAmbiguous},   {kSurveyText, State::kAmbiguous},
                          {kSurveyInterface, State::kAmbiguous}, {kSurveyVoices, State::kMatched}};
    const BuildSurvey survey = SurveyOf(TheEdition());
    CHECK(StatesOf(survey) == expected);
    std::set<std::string> names;
    for (const State state : {State::kVerified, State::kMatched, State::kAmbiguous, State::kMissing, State::kUnsupported, State::kNotChecked}) {
        names.insert(SurveyStateName(state));
    }
    CHECK((names == std::set<std::string>{"VERIFIED", "MATCHED", "AMBIGUOUS", "MISSING", "UNSUPPORTED", "NOT CHECKED"}));
    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    for (const FeatureSurvey& feature : survey.features) {
        CHECK(!feature.reason.empty());
        CHECK(HasLine(lines, std::string("  ") + feature.name + ": " + SurveyStateName(feature.state) + ": " + feature.reason));
    }
    OnRealEdition([](const GameSource& source, const std::string& sfo) {
        const BuildSurvey real = SurveyOf(source, sfo, SupportedBuilds());
        for (const char* name : kCodeFeatures) { // a match is evidence; only registered code is verified
            CHECK(FeatureOf(real, name).state != State::kVerified);
        }
    });
}

void Summary() {
    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    const std::vector<std::string> expected{
        "Compatibility summary:",
        "  game: CUSA18093 Asia, VERSION 01.02, a known edition awaiting validation",
        "  param.sfo: param.sfo APP_VER 01.00 / VERSION 01.02 is not part of a supported build",
        "  executable: unknown: code or data the loader uses is no supported executable's",
        "  features: 12 MATCHED (Boot image, Runtime imports, CPU compatibility, Skip Intro, Exit Game, Render Resolution, Save thumbnail "
        "readback, Japanese Menu Buttons, Cheats, Ultrawide and Aspect Ratio, Languages, Voices); 4 AMBIGUOUS (Modules, Korean, Text location, Interface files); 1 UNSUPPORTED (Controller prompts)",
        "  closest structural profile: CUSA10602-1.04, 4 of 4 code forms; none of its patches is used for this game",
        "  a match is evidence for adding support, not support"};
    CHECK(std::search(lines.begin(), lines.end(), expected.begin(), expected.end()) != lines.end());
    CHECK(HasLine(Diagnose(EditionNamed(AsiaSfo({.version = "01.03"}))).lines, "  game: CUSA18093 APP_VER 01.00 VERSION 01.03, unknown version"));
    const std::vector<std::string> known = Diagnose(LabGame(LabBuild(kAsia100))).lines;
    CHECK(HasLine(known, "  game: CUSA18093 1.00 Asia") && HasLine(known, "  param.sfo: names a supported build"));
}

// The same text on Windows and Linux: these lines are compared as they are on both.
void SameEverywhere() {
    CHECK(Diagnose(TheEdition()).lines == Diagnose(EditionGame()).lines);
    const std::vector<std::string> lines = Diagnose(TheEdition()).lines;
    const std::string matched = ": MATCHED: every site is there once and they fit together; that they work here is not proven";
    const std::string accepted = "    validator on the sites found: accepts them", fits = "    registered sites that fit: none";
    CHECK((SectionOf(lines, kSurveySkipIntro) ==
           std::vector<std::string>{"  Skip Intro" + matched, "    logo scene code: expected 1, found 1, first at 0x200",
                                    "    button poll call: expected 1, found 1, first at 0x216", "    same form as CUSA10602-1.03, CUSA10602-1.04",
                                    accepted, fits}));
    CHECK((SectionOf(lines, kSurveyExitGame) ==
           std::vector<std::string>{"  Exit Game" + matched, "    title flag getter: expected 1, found 1, first at 0x400",
                                    "    title flag reads: expected 7, found 7, first at 0x500",
                                    "    confirm dispatch: expected 1, found 1, first at 0x700",
                                    "    title layout bind: expected 1, found 1, first at 0x480", "    texture copy: expected 1, found 1, first at 0x783",
                                    "    layout resource getter: expected 1, found 1, first at 0x800",
                                    "    same form as CUSA19610-1.02, CUSA10602-1.04", accepted, fits}));
    CHECK((SectionOf(lines, kSurveyResolution) ==
           std::vector<std::string>{"  Render Resolution" + matched, "    colour target size: expected 1, found 1, first at 0x2400",
                                    "    screen size getters: expected 1, found 1, first at 0x2500",
                                    "    depth target size: expected 1, found 1, first at 0x2600", accepted, fits}));
    CHECK((SectionOf(lines, kSurveyThumbnails) ==
           std::vector<std::string>{"  Save thumbnail readback" + matched, "    surface detiler: expected 1, found 1, first at 0x2000",
                                    "    thumbnail encoder calls: expected 3, found 3, first at 0xa00",
                                    "    same form as CUSA19610-1.02, CUSA10602-1.04", accepted, fits}));
}

// ----------------------------------------------------------------- the features ---

struct CodeCase {
    CodeChange change;
    State state;
    const char* reason;
    const char* detail = nullptr;
};

// Each change is seen by its own feature and by no other.
void Classified(const char* name, std::initializer_list<CodeCase> cases) {
    CHECK(Is(SurveyOf(TheEdition()), name, State::kMatched));
    for (const CodeCase& c : cases) {
        const BuildSurvey survey = SurveyOf(EditionGame(c.change));
        const FeatureSurvey& feature = FeatureOf(survey, name);
        CHECK(Is(feature, c.state));
        CHECK(Because(feature, c.reason));
        CHECK(!c.detail || HasLine(feature.details, c.detail));
        CHECK(HasLine(feature.details, "registered sites that fit: none"));
        for (const char* other : kCodeFeatures) {
            CHECK(other == name || Is(survey, other, State::kMatched));
        }
    }
}

constexpr char kFits[] = "every site is there once and they fit together; that they work here is not proven";
constexpr uint32_t kElsewhere = 0x1000;

void SkipIntro() {
    Classified(kSurveySkipIntro,
               {{[](FeatureCode& code) { code.Put(FeatureCode::kScene, "cc"); code.Scene(kElsewhere); }, State::kMatched, kFits,
                 "logo scene code: expected 1, found 1, first at 0x1000"},
                {[](FeatureCode& code) { code.Scene(kElsewhere); }, State::kAmbiguous, "not told apart: logo scene code",
                 "logo scene code: expected 1, found 2, first at 0x200"},
                {[](FeatureCode& code) { code.Put(FeatureCode::kScene, "cc"); }, State::kMissing, "not found: logo scene code"},
                {[](FeatureCode& code) { code.Call(FeatureCode::kPollCall, 0x40000000); }, State::kMissing, "not found: button poll call"},
                {[](FeatureCode& code) { code.Put(FeatureCode::kPoll, "90"); }, State::kUnsupported, "button poll function at 0x300: code differs"}});
}

void ExitGame() {
    const auto move = [](FeatureCode& code) { code.Copy(FeatureCode::kDispatch, kElsewhere, 9); };
    Classified(kSurveyExitGame,
               {{[=](FeatureCode& code) { move(code); code.Put(FeatureCode::kDispatch, "cc"); }, State::kMatched, kFits,
                 "confirm dispatch: expected 1, found 1, first at 0x1000"},
                {move, State::kAmbiguous, "not told apart: confirm dispatch"},
                {[](FeatureCode& code) { code.Put(FeatureCode::kDispatch, "cc"); }, State::kMissing, "not found: confirm dispatch"},
                {[](FeatureCode& code) { code.Put(FeatureCode::kFlagReads, "cc"); }, State::kMissing, "not found: title flag reads",
                 "title flag reads: expected 7, found 6, first at 0x520"},
                {[](FeatureCode& code) { code.Put(FeatureCode::kFlagReads + 0x40 - 3, "909090"); }, State::kUnsupported, "menu navigation"}});
}

void RenderResolution() {
    const auto move = [](FeatureCode& code) { code.Copy(FeatureCode::kResolution, kElsewhere, 0x25); };
    Classified(kSurveyResolution,
               {{[=](FeatureCode& code) { move(code); code.Put(FeatureCode::kResolution, "cc"); }, State::kMatched, kFits,
                 "colour target size: expected 1, found 1, first at 0x1000"},
                {move, State::kAmbiguous, "not told apart: colour target size"},
                {[](FeatureCode& code) { code.Put(FeatureCode::kResolution + 1, "81"); }, State::kMissing, "not found: colour target size"},
                {[](FeatureCode& code) { code.Put(FeatureCode::kResolution + 0x200, "cc"); }, State::kMissing, "not found: depth target size"}});
    CHECK(RestrictedToNativeResolution(&WithEdition().back()));
}

void SaveThumbnails() {
    Classified(kSurveyThumbnails,
               {{[](FeatureCode& code) { code.Put(FeatureCode::kEncoderCalls, "cc"); }, State::kMatched, kFits,
                 "thumbnail encoder calls: expected 2, found 2, first at 0xa20"},
                {[](FeatureCode& code) { code.Copy(FeatureCode::kDetiler, 0x3000, 0x60); code.Call(0x1300, 0x3000); }, State::kAmbiguous,
                 "not told apart: surface detiler"},
                {[](FeatureCode& code) { code.Copy(FeatureCode::kDetiler, 0x3000, 0x60); }, State::kMatched, kFits, // nothing calls the second
                 "surface detiler: expected 1, found 1, first at 0x2000"},
                {[](FeatureCode& code) { code.Put(FeatureCode::kDetiler, "cc"); }, State::kMissing, "not found: surface detiler"}});
}

// A file of that size and CRC-32: zeros, and four bytes that make up the difference.
std::string WithCrc(uint32_t size, uint32_t wanted) {
    const auto entry = [](uint32_t index) {
        for (int bit = 0; bit < 8; ++bit) {
            index = index & 1 ? (index >> 1) ^ 0xEDB88320u : index >> 1;
        }
        return index;
    };
    std::string data(size - 4, '\0');
    uint32_t state = ~wanted;
    for (int byte = 0; byte < 4; ++byte) {
        uint32_t index = 0;
        while (entry(index) >> 24 != state >> 24) {
            ++index;
        }
        state = (state ^ entry(index)) << 8 | index;
    }
    AppendLe(data, state ^ ~Crc32(Bytes(data)));
    CHECK(data.size() == size && Crc32(Bytes(data)) == wanted);
    return data;
}

void ControllerPrompts() {
    const GameBuild& japan = LabBuild("CUSA10602-1.00");
    const std::optional<BlockPatch> patch = ParseBlockPatch(XboxPromptsPatch(japan));
    CHECK(patch && !patch->targets.empty());
    const auto archive = [&](bool patched, bool one_differs) {
        std::vector<std::pair<std::string, std::string>> entries;
        for (const BlockPatchTarget& target : patch->targets) {
            CHECK(target.archive == "ROBO.CPK");
            entries.emplace_back(target.name, WithCrc(target.size, patched ? target.crc_after : target.crc_before));
        }
        entries.back().second.back() ^= one_differs;
        return Cpk(entries);
    };
    const Files known = Overlay(LabGame(japan), {{"ROBO.CPK", archive(false, false)}});
    const Files unknown = Overlay(known, {{"sce_sys/param.sfo", Sfo({{"APP_VER", "01.05"}, {"CATEGORY", "gp"}, {"CONTENT_ID", japan.content_id},
                                                                     {"TITLE", kGameTitle}, {"TITLE_ID", japan.title_id}, {"VERSION", "01.00"}})}});
    struct Case {
        Files game;
        State state;
        const char* reason;
    };
    const Case cases[] = {
        {known, State::kVerified, "the files of CUSA10602 1.00 Japan"},
        {unknown, State::kMatched, "every file of a known patch is there; the patch stays off for this build"},
        {Overlay(unknown, {{"ROBO.CPK", archive(true, false)}}), State::kMatched,
         "every file of a known patch is there; the patch stays off for this build"},
        {Overlay(unknown, {{"ROBO_PATCH9.CPK", Cpk({{"GUI/Interface.ftx", "a later interface"}})}}), State::kAmbiguous,
         "the patch leaves out ROBO_PATCH9.CPK, and which one the game reads is not proven"},
        {Overlay(unknown, {{"ROBO.CPK", archive(false, true)}}), State::kUnsupported, "no known patch fits every file"},
        {Overlay(unknown, {{"ROBO.CPK", Cpk({{"Sound/voice.acb", "voices"}})}}), State::kMissing, "none of the files of a known patch is there"},
        {Without(unknown, "ROBO.CPK"), State::kNotChecked, "no archive could be listed"}};
    for (const Case& c : cases) {
        const FeatureSurvey prompts = FeatureOf(SurveyOf(c.game), kSurveyPrompts);
        CHECK(Is(prompts, c.state) && Because(prompts, c.reason));
    }
    const FeatureSurvey edition = FeatureOf(SurveyOf(TheEdition()), kSurveyPrompts);
    CHECK(Is(edition, State::kUnsupported) && Because(edition, "no known patch fits every file"));
    CHECK(HasLine(edition.details, "closest patch: CUSA18093-1.00, 0 of 24 files are the ones it was made for, 2 differ, 22 missing, 0 unread"));
}

void NeededModules() {
    for (const char* module : kBundledModules) {
        const std::string path = std::string("sce_module/") + module;
        const Files game = Without(TheEdition(), path);
        CHECK(HasLine(Diagnose(game).lines, path + ": missing or unreadable"));
        const BuildSurvey survey = SurveyOf(game);
        CHECK(Is(survey, kSurveyModules, State::kMissing) && Because(FeatureOf(survey, kSurveyModules), std::string("missing or unreadable: ") + module));
        CHECK(Is(survey, kSurveyBootImage, State::kMissing) && Is(survey, kSurveyImports, State::kNotChecked));
    }
    const BuildSurvey whole = SurveyOf(TheEdition());
    CHECK(Because(FeatureOf(whole, kSurveyBootImage), "links with its modules; it was not run"));
}

void Fingerprints() {
    const BuildSurvey survey = SurveyOf(TheEdition());
    CHECK(HasLine(FeatureOf(survey, kSurveyBootImage).details, "size and entry of no known build"));
    for (const char* name : kCodeFeatures) {
        CHECK(HasLine(FeatureOf(survey, name).details, "registered sites that fit: none"));
    }
    // Code of a supported build is looked up by its identity, whatever param.sfo says, and has to be the registered one.
    const BuildSurvey other = SurveyOf(EditionWith(LabEboot(LabBuild(kUsa100))));
    for (const char* name : kCodeFeatures) {
        CHECK(Is(other, name, State::kUnsupported));
    }
}

void IncompatibleFeatures() {
    const Files game = EditionGame([](FeatureCode& code) {
        code.Put(FeatureCode::kPoll, "90");
        code.Put(FeatureCode::kFlagReads + 0x40 - 3, "909090");
        code.Put(FeatureCode::kResolution + 1, "81");
        code.Put(FeatureCode::kDetiler, "cc");
        code.Put(FeatureCode::kLzcnt, "909090909090");
    });
    const BuildSurvey survey = SurveyOf(game);
    CHECK(Is(survey, kSurveySkipIntro, State::kUnsupported));
    CHECK(Is(survey, kSurveyExitGame, State::kUnsupported));
    CHECK(Is(survey, kSurveyResolution, State::kMissing));
    CHECK(Is(survey, kSurveyThumbnails, State::kMissing));
    CHECK(Is(survey, kSurveyCpu, State::kAmbiguous));
    CHECK(Because(FeatureOf(survey, kSurveyCpu), "not told apart: LZCNT instructions"));
    CHECK(HasLine(Diagnose(game).lines, "  Skip Intro: UNSUPPORTED: button poll function at 0x300: code differs"));
}

Guest EditionGuest() {
    const LinkedImage image = LinkGameImage([](const std::string& path, std::vector<uint8_t>& bytes) {
        const auto file = TheEdition().find(path);
        if (file == TheEdition().end()) {
            return false;
        }
        bytes.assign(file->second.begin(), file->second.end());
        return true;
    });
    CHECK(image.error.empty() && !image.bytes.empty());
    Guest guest;
    guest.bytes = image.bytes;
    guest.size = image.bytes.size();
    guest.entry = image.entry;
    guest.bytes.resize(guest.size + kStubRoom, 0xCC);
    return guest;
}

void NoHooks() {
    skip_intro_claim();
    exit_game_reset();
    Guest guest = EditionGuest();
    const std::vector<uint8_t> before = guest.bytes;
    for (const auto survey_code : {skip_intro_survey, exit_game_survey, capture_readback_survey}) {
        CodeSurvey survey{};
        survey_code(guest.image(), guest.size, &survey);
        CHECK(survey.validated && !survey.problem[0] && survey.range_count > 0);
    }
    CHECK(guest.bytes == before);
    CHECK(Diagnose(TheEdition()).recognized);
    CHECK(skip_intro_claim() == 0 && exit_game_ready() == 0 && exit_game_requested() == 0);
}

// The builds whose code has the form of `key`'s.
std::string GroupOf(std::initializer_list<const char*> groups, const std::string& key) {
    for (const char* group : groups) {
        if (Has(group, key)) {
            return group;
        }
    }
    return "none";
}

void KnownRelations() {
    constexpr char kEarly[] = "CUSA19610-1.00, CUSA19610-1.01, CUSA10602-1.00, CUSA10602-1.03, CUSA18093-1.00";
    constexpr char kLate[] = "CUSA19610-1.02, CUSA10602-1.04";
    const auto whole = [](const CodeSurvey& survey, const std::string& like) {
        bool once = survey.validated && !survey.problem[0] && like == survey.like;
        for (const CodeCheck& check : std::span(survey.checks, survey.check_count)) {
            once = once && check.found == check.expected;
        }
        return once;
    };
    size_t missing = 0;
    for (const GameBuild& real : SupportedBuilds()) {
        std::optional<Guest> guest = OpenGuest(ReadWhole(RealImages() / real.folder / "boot.bin"));
        if (!guest) {
            ++missing;
            continue;
        }
        const std::string key = CodeBuildKey(real);
        CodeSurvey intro{}, exit{}, readback{};
        skip_intro_survey(guest->image(), guest->size, &intro);
        exit_game_survey(guest->image(), guest->size, &exit);
        capture_readback_survey(guest->image(), guest->size, &readback);
        CHECK(whole(intro, GroupOf({"CUSA19610-1.00, CUSA19610-1.01, CUSA19610-1.02", "CUSA10602-1.00, CUSA18093-1.00", "CUSA10602-1.03, CUSA10602-1.04"}, key)));
        CHECK(whole(exit, GroupOf({kEarly, kLate}, key)));
        CHECK(whole(readback, GroupOf({kEarly, kLate}, key)));

        uint32_t poll = 0, detiler = 0;
        ExitGameSites title{};
        CHECK(skip_intro_locate(guest->image(), guest->size, key.c_str(), &poll) == SKIP_INTRO_FOUND && intro.checks[1].offset == poll);
        CHECK(capture_readback_locate(guest->image(), guest->size, key.c_str(), &detiler, nullptr, 0) == CAPTURE_READBACK_FOUND &&
              readback.checks[0].offset == detiler);
        CHECK(exit_game_locate(guest->image(), guest->size, key.c_str(), &title, nullptr) == EXIT_GAME_FOUND);
        const uint32_t sites[] = {title.flag_getter, title.flag_reads[0], title.confirm_dispatch,
                                  title.layout_bind, title.texture_copy,  title.resource_layout_getter};
        CHECK(exit.check_count == std::size(sites));
        for (size_t i = 0; i < std::size(sites) && i < exit.check_count; ++i) {
            CHECK(exit.checks[i].offset == sites[i]);
        }
    }
    if (missing) {
        Skip(std::to_string(missing) + " of the 9 real boot images are not here (cache\\test-images or TSR_TEST_IMAGES)");
    }
}

void Overlaps() {
    const BuildSurvey survey = SurveyOf(TheEdition());
    size_t rewritten = 0;
    for (const LzcntBuild& build : lzcnt_builds) {
        rewritten = std::string_view(build.build) == "CUSA10602-1.04" ? build.count : rewritten;
    }
    const size_t sites = rewritten + 1 + (EXIT_GAME_FLAG_READS + 3) + SupportedBuilds().front().resolution_sites.size() + 1 + CHEAT_SITE_ACTIVE_UNIT +
                         size_t(wide_view_site_count("CUSA10602-1.04"));
    CHECK(rewritten > 0 && survey.patch_sites == sites && survey.overlapping_sites == 0);
    CHECK(HasLine(Diagnose(TheEdition()).lines, "  patch sites found: " + std::to_string(sites) + ", overlapping: 0"));

    std::vector<uint8_t> image(64, 0xB8);
    const std::vector<uint8_t> before = image;
    const TsrResolutionSite apart[] = {{0, 1, {0xB8}, 0xB8B8B8B8u, 0}, {5, 1, {0xB8}, 0xB8B8B8B8u, 1}};
    const TsrResolutionSite together[] = {{0, 1, {0xB8}, 0xB8B8B8B8u, 0}, {4, 1, {0xB8}, 0xB8B8B8B8u, 1}};
    char error[160] = "";
    CHECK(tsr_check_resolution(image.data(), image.size(), apart, std::size(apart), error, sizeof(error)) == 1);
    CHECK(tsr_check_resolution(image.data(), image.size(), together, std::size(together), error, sizeof(error)) == 0);
    CHECK(Has(error, "overlapping sites") && image == before);
}

// ------------------------------------------------------------- the pages, headless ---

constexpr char kRunningLog[] = "13_sentinels_aegis_rim_012.log", kOlderLog[] = "13_sentinels_aegis_rim_011.log";
constexpr char kOlderSession[] = "Runtime: a line of the older session";
// Nothing listens there, and no test confirms a sending.
constexpr char kService[] = "https://127.0.0.1:1";

ReportFacts Installed() {
    return {"0.1.0", "CUSA19610 1.02 USA", "1.02", "CUSA19610", std::string(64, 'a'), "Windows 11 (build 26200)"};
}

// The Play page's notice and the Bug Report page around refused installations, joined as in launcher.cpp.
class Pages {
public:
    explicit Pages(const char* service = kService) : service_(kBugReportUrlVariable, service), ui_({1400, 5000}) {
        Write(logs() / kOlderLog, std::string("[run] 2026-11-08T01:45:44\nLauncher: closed, starting the game\n") + kOlderSession + "\n");
        Write(logs() / kRunningLog, "[run] 2026-11-08T02:45:44\nLauncher: open\n");
        fonts_ = trg::LoadSystemFonts(trg::layout::kTextBody);
        page_ = std::make_unique<IncidentPage>(IncidentPage::Places{logs(), logs() / kRunningLog, folder_.path(), {},
                                                                    [this](const std::string& line) { log.push_back(line); }});
        trg::LauncherConfig config;
        config.settings = &settings_;
        config.theme = trg::Theme::Midnight();
        config.fonts = fonts_;
        trg::Page play, report;
        play.name = "Play";
        play.draw = [this](trg::Ui& ui) {
            Captured([&] {
                if (notice_.Draw(ui)) {
                    OpenBugReport();
                }
            });
        };
        report.name = "Bug Report";
        report.draw = [this](trg::Ui& ui) { Captured([&] { page_->Draw(ui, Installed()); }); };
        config.pages.push_back(std::move(play));
        config.pages.push_back(std::move(report));
        launcher_ = std::make_unique<trg::Launcher>(std::move(config));
        Frames(3);
    }

    std::shared_ptr<const IncidentPackage> Refuse(const InstallResult& result) {
        const std::shared_ptr<const IncidentPackage> package = page_->SetAttempt(ReportOfAttempt(result, kRunningLog), Installed());
        notice_.Show(DescribeInstall(result), package, reports());
        Frames(2);
        return package;
    }
    void StartOver() {
        notice_.Clear();
        page_->SetAttempt(nullptr, Installed());
        Frames(2);
    }

    void OpenBugReport() { launcher_->GoToPage(launcher_->FindPage("Bug Report")); }
    void ShowBugReport() {
        OpenBugReport();
        Frames(3);
    }
    bool OnBugReport() const { return launcher_->page() == launcher_->FindPage("Bug Report"); }

    void Press(const char* button) { Activate(Body().GetID(button)); }
    void PressInRow(const char* label, const char* button) {
        InEveryTable([&](ImGuiID table) { return ImHashStr(button, 0, ImHashStr(label, 0, table)); });
    }
    void UseReport() {
        InEveryTable([](ImGuiID table) { return ImHashStr("Use this report", 0, table); });
    }
    void UseLog(int index) {
        InEveryTable([&](ImGuiID table) { return ImHashStr("Use this log", 0, ImHashData(&index, sizeof(index), table)); });
    }
    bool Asking() const { return ui_.Popup() != nullptr; }
    void PressInPopup(const char* button) {
        CHECK(Asking());
        if (Asking()) {
            Activate(ui_.Popup()->GetID(button));
        }
    }

    const std::string& text() const { return text_; }
    std::vector<std::string> Saved() const {
        std::vector<std::string> texts;
        for (const auto& [name, contents] : ReadTree(reports())) {
            CHECK(name.starts_with("tsr_report_") && name.ends_with(".txt"));
            texts.push_back(contents);
        }
        return texts;
    }
    void ForgetSaved() { CHECK(Remove(reports())); }

    std::vector<std::string> log;

private:
    fs::path logs() const { return folder_.path() / "logs"; }
    fs::path reports() const { return logs() / "reports"; }

    void Frames(int count) {
        for (int i = 0; i < count; ++i) {
            ui_.Frame([this] { launcher_->Frame(); });
        }
    }
    void Captured(const std::function<void()>& draw) {
        ImGui::LogToBuffer();
        draw();
        text_ = ui_.context().LogBuffer.c_str();
        std::erase(text_, '\r');
        ImGui::LogFinish();
    }
    ImGuiWindow& Body() const {
        ImGuiWindow* window = ui_.Window("##page_body");
        if (!window) {
            throw std::runtime_error("no page is shown");
        }
        return *window;
    }
    void Activate(ImGuiID control) {
        ImGui::ActivateItemByID(control);
        Frames(2);
    }
    // A page numbers its tables of rows as it draws them; an ID that no table has presses nothing.
    void InEveryTable(const std::function<ImGuiID(ImGuiID table)>& control) {
        constexpr int kMostTables = 16;
        for (int i = 0; i < kMostTables; ++i) {
            Activate(control(Body().GetID(("##rows" + std::to_string(i)).c_str())));
        }
    }

    TempFolder folder_;
    Environment service_;
    HeadlessUi ui_;
    trg::MemorySettings settings_;
    trg::Fonts fonts_;
    InstallFailureNotice notice_;
    std::unique_ptr<IncidentPage> page_;
    std::unique_ptr<trg::Launcher> launcher_;
    std::string text_;
};

InstallResult Attempt(const Files& game, InstallSource from = kFolder) {
    const Port port;
    return LabInstall(port, from, Put(port, from, "game", game), kBase);
}
const InstallResult& RefusedEdition() {
    static const InstallResult result = Attempt(TheEdition());
    return result;
}

PrivateFacts Private() {
    PrivateFacts facts;
    facts.user_names = {"ana.silva"};
    facts.machine_names = {"DESKTOP-ANA7"};
    facts.profile_folders = {"C:\\Users\\ana.silva"};
    return facts;
}
IncidentPackage PackageOf(const AttemptReport& attempt) {
    std::optional<IncidentPackage> package = BuildAttemptPackage(AttemptDescription(attempt), attempt, Installed(), Private());
    if (!package) {
        throw std::runtime_error("no report");
    }
    return std::move(*package);
}
AttemptReport AttemptOf(const InstallResult& result) {
    const std::shared_ptr<const AttemptReport> attempt = ReportOfAttempt(result, kRunningLog);
    if (!attempt) {
        throw std::runtime_error("the attempt left no report: " + result.detail);
    }
    return *attempt;
}

// Where each run of hexadecimal digits begins and ends; next to every other character there is an empty one.
Ranges HexRuns(std::string_view text) {
    const auto digit = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); };
    Ranges runs;
    for (size_t at = 0; at < text.size();) {
        size_t end = at;
        while (end < text.size() && digit(text[end])) {
            ++end;
        }
        runs.emplace_back(at, end);
        at = end + 1;
    }
    return runs;
}
// A version in param.sfo can be all digits. The report shows the first ones of a long one and says how long it is.
bool IsCutVersion(std::string_view text, size_t at, size_t end) {
    const std::string_view before = text.substr(0, at);
    const bool version = before.ends_with("APP_VER: ") || before.ends_with("APP_VER ") || before.ends_with("VERSION: ") || before.ends_with("VERSION ");
    return version && text.substr(end).starts_with("... (");
}
bool FitsHash(std::string_view text, size_t at, size_t end) { return end - at <= 64 || IsCutVersion(text, at, end); }

std::set<std::string> HashesIn(std::string_view text) {
    std::set<std::string> hashes;
    for (const auto& [at, end] : HexRuns(text)) {
        const bool fits = FitsHash(text, at, end);
        if (!fits) {
            const std::string_view before = text.substr(0, at);
            std::printf("  %zu hexadecimal digits in a row after \"%s\"\n", end - at, std::string(before.substr(before.rfind('\n') + 1)).c_str());
        }
        CHECK(fits);
        if (end - at == 64) {
            hashes.emplace(text.substr(at, 64));
        }
    }
    return hashes;
}

// ------------------------------------------------------------------- the report ---

void ReportMade() {
    for (const InstallSource from : kSources) {
        const InstallResult result = Attempt(TheEdition(), from);
        const AttemptReport attempt = AttemptOf(result);
        CHECK(attempt.text.starts_with(std::string("Installation refused: Known edition, not supported yet: ") + kEditionLabel + "\n"));
        CHECK(Has(attempt.text, Joined(result.diagnostics)));
        CHECK(ScrubText(attempt.text, Private()) == attempt.text);
        const IncidentPackage package = PackageOf(attempt);
        CHECK(package.Value("log_text") == attempt.text && package.Value("log_file") == kRunningLog && package.Value("log_clipped") == "no");
    }
    InstallResult done;
    CHECK(done.ok() && !ReportOfAttempt(done, kRunningLog));
    InstallResult cancelled;
    cancelled.status = Status::kCancelled;
    CHECK(!ReportOfAttempt(cancelled, kRunningLog));
}

void CurrentAttempt() {
    const InstallResult later = Attempt(EditionNamed(AsiaSfo({.version = "01.03"})));
    Pages pages;
    pages.ShowBugReport();
    const std::shared_ptr<const IncidentPackage> first = pages.Refuse(RefusedEdition());
    CHECK(first && first->Value("game_build") == kEditionLabel && first->Value("cusa") == "CUSA18093" && first->Value("game_version") == "01.00");
    CHECK(first && first->Value("eboot_sha256") == Sha256(TheEdition().at("eboot.bin")));
    CHECK(first && first->Value("launcher_version") == Installed().launcher_version);
    CHECK(first && !Has(IncidentPreviewText(*first), Installed().game_build));
    CHECK(Has(pages.text(), "The installation that was just refused") && Has(pages.text(), kEditionLabel));

    const std::shared_ptr<const IncidentPackage> second = pages.Refuse(later);
    CHECK(second && second->Value("game_build") == "CUSA18093 APP_VER 01.00 VERSION 01.03");
    CHECK(Has(pages.text(), "CUSA18093 APP_VER 01.00 VERSION 01.03") && !Has(pages.text(), kEditionLabel));
    pages.StartOver();
    CHECK(!Has(pages.text(), "The installation that was just refused") && !Has(pages.text(), "could not be installed"));
}

void SelectedAlone() {
    Pages pages;
    pages.ShowBugReport();
    CHECK(Count(pages.text(), "(x)") == 1 && Has(pages.text(), "(x) Use this log") && !Has(pages.text(), "Use this report"));
    pages.Refuse(RefusedEdition());
    CHECK(Count(pages.text(), "(x)") == 1 && Has(pages.text(), "(x) Use this report") && Has(pages.text(), "( ) Use this log"));
    CHECK(Has(pages.text(), "The game could not be installed: Known edition, not supported yet"));
    pages.UseLog(0);
    CHECK(Has(pages.text(), "( ) Use this report") && Has(pages.text(), "(x) Use this log"));
    pages.UseReport();
    CHECK(Has(pages.text(), "(x) Use this report") && !Has(pages.text(), "(x) Use this log"));
}

void Preview() {
    Pages pages;
    const std::shared_ptr<const IncidentPackage> package = pages.Refuse(RefusedEdition());
    const std::string preview = IncidentPreviewText(*package);
    CHECK(Has(preview, Joined(RefusedEdition().diagnostics)));
    CHECK(Has(pages.text(), "Known edition, not supported yet") && !Has(pages.text(), preview));
    pages.Press("View diagnostics");
    CHECK(Has(pages.text(), preview));
    pages.Press("Close diagnostics");
    CHECK(!Has(pages.text(), preview));
    pages.Press("Open Bug Report");
    CHECK(pages.OnBugReport());
    pages.PressInRow("Preview", "Open preview");
    CHECK(Has(pages.text(), preview));
    const std::optional<json::Value> request = json::Parse(IncidentRequestJson(*package));
    CHECK(request && request->IsObject());
    size_t bytes = 2;
    for (const IncidentField& field : package->fields) {
        CHECK(Has(preview, field.value) && request->StringOr(field.key) == field.value);
        bytes += json::Quote(field.key).size() + json::Quote(field.value).size() + 2;
    }
    CHECK(IncidentRequestJson(*package).size() == bytes - 1);
}

void SaveReport() {
    Pages pages;
    const std::string preview = IncidentPreviewText(*pages.Refuse(RefusedEdition()));
    CHECK(pages.Saved().empty());
    pages.Press("Save report");
    CHECK(pages.Saved() == std::vector<std::string>{preview});
    CHECK(Has(pages.text(), "Saved in the logs folder, under reports: tsr_report_"));
    pages.ForgetSaved();
    pages.Press("Open Bug Report");
    pages.PressInRow("Save a copy", "Save report");
    CHECK(pages.Saved() == std::vector<std::string>{preview});
}

void Offline() {
    Pages pages("http://127.0.0.1:1");
    const std::string preview = IncidentPreviewText(*pages.Refuse(RefusedEdition()));
    pages.Press("Save report");
    CHECK(pages.Saved() == std::vector<std::string>{preview});
    pages.ForgetSaved();
    pages.Press("Open Bug Report");
    CHECK(Has(pages.text(), "You can still save the report on this PC"));
    pages.PressInRow("Send report", "Send report");
    CHECK(!pages.Asking());
    pages.PressInRow("Preview", "Open preview");
    CHECK(Has(pages.text(), preview));
    pages.PressInRow("Save a copy", "Save report");
    CHECK(pages.Saved() == std::vector<std::string>{preview});
    CHECK(pages.log == std::vector<std::string>{"Bug report: no service configured"});
}

void HashesKept() {
    const AttemptReport attempt = AttemptOf(RefusedEdition());
    const IncidentPackage package = PackageOf(attempt);
    const std::set<std::string> found = HashesIn(package.Value("log_text"));
    CHECK(found == HashesIn(Joined(RefusedEdition().diagnostics)));
    CHECK(HashesIn(IncidentPreviewText(package)) == found && HashesIn(IncidentRequestJson(package)) == found);
    CHECK(package.Value("eboot_sha256") == Sha256(TheEdition().at("eboot.bin")));
    for (const std::string file : {"eboot.bin", "sce_module/libc.prx", "sce_module/libSceFios2.prx", "sce_module/libSceNpToolkit2.prx"}) {
        CHECK(found.contains(Sha256(TheEdition().at(file))) && found.contains(Canonical(TheEdition().at(file))));
    }
    const Spec spec = EditionSpec();
    CHECK(found.contains(Sha256(spec.parts.front().bytes)));
}

void NoPersonalPaths() {
    const Port port;
    const Files game = Overlay(TheEdition(), {{"Ana Silva/private notes.txt", "a diary"}, {"ana.silva.txt", "a letter"}});
    const InstallResult result = LabInstall(port, kFolder, port.Source("games of ana.silva", game), kBase);
    CHECK(Expect(result, Status::kUnsupportedBuild));
    CHECK(HasLine(result.diagnostics, "  2 other files, not named here"));
    AttemptReport attempt = AttemptOf(result);
    const auto unnamed = [&](const std::string& text) {
        for (const std::string& name : {std::string("ana.silva"), std::string("Ana Silva"), std::string("private notes"), std::string("DESKTOP-ANA7"),
                                        Utf8(port.temp()), Utf8(port.temp().filename())}) {
            CHECK(!Has(text, name));
        }
    };
    unnamed(attempt.text);
    attempt.text += "  C:\\Users\\ana.silva\\Games\\eboot.bin on DESKTOP-ANA7\n  /home/ana.silva/games/eboot.bin\n";
    unnamed(IncidentPreviewText(PackageOf(attempt)));
}

void NoCredentials() {
    AttemptReport attempt = AttemptOf(RefusedEdition());
    const std::set<std::string> hashes = HashesIn(attempt.text);
    attempt.text += "token=abcdef0123456789abcdef0123\npassword = hunter2\n";
    const IncidentPackage package = PackageOf(attempt);
    CHECK(!Has(IncidentPreviewText(package), "abcdef0123456789abcdef0123") && !Has(IncidentPreviewText(package), "hunter2"));
    CHECK(HashesIn(package.Value("log_text")) == hashes);
}

void NoGameData() {
    for (const InstallSource from : kSources) {
        const std::string preview = IncidentPreviewText(PackageOf(AttemptOf(Attempt(TheEdition(), from))));
        for (const char* contents : {"made-up", "signed by", "ORBI", "PSMP", "trophies of", "icon of"}) {
            CHECK(!Has(preview, contents));
        }
        HashesIn(preview); // checks the length of every run of hexadecimal digits
    }
}

const Files& LargestGame() {
    static const Files game = [] {
        Files files = Overlay(TheEdition(), {{"sce_sys/param.sfo", Sfo({{"APP_VER", std::string(400, '1')},
                                                                        {"CATEGORY", std::string(400, 'g')},
                                                                        {"CONTENT_ID", std::string(400, 'C')},
                                                                        {"TITLE", kGameTitle + std::string(4000, '!')},
                                                                        {"TITLE_ID", "CUSA18093"},
                                                                        {"VERSION", std::string(400, '2')}})}});
        for (int i = 0; i < 40; ++i) {
            files["ROBO_EXTRA" + std::to_string(i) + "_KO.CPK"] = EditionArchive("ROBO_PATCH2_KO.CPK");
        }
        for (int i = 0; i < 400; ++i) {
            files["sce_sys/trophy/trophy" + std::to_string(i) + ".trp"] = "a trophy";
            files["note " + std::to_string(i) + std::string(100, 'n')] = "a note";
        }
        return files;
    }();
    return game;
}
AttemptReport LargestAttempt() {
    InstallResult result;
    result.status = Status::kUnsupportedBuild;
    result.source = kFolder;
    UnsupportedReport report = Diagnose(LargestGame());
    result.diagnostics = std::move(report.lines);
    result.diagnosed = std::move(report.game);
    return AttemptOf(result);
}

void SizeLimits() {
    const AttemptReport largest = LargestAttempt();
    const IncidentPackage package = PackageOf(largest);
    CHECK(largest.text.size() <= kMostLogBytes && package.Value("log_text") == largest.text && package.Value("log_clipped") == "no");
    CHECK(IncidentRequestJson(package).size() <= 192 * 1024);
    CHECK(package.Value("game_build").size() <= 64 && CountCharacters(package.Value("description")) <= kMostDescriptionCharacters);

    AttemptReport endless = largest;
    endless.text.clear();
    constexpr size_t kLines = 20000;
    for (size_t i = 0; i < kLines; ++i) {
        endless.text += "line " + std::to_string(i) + "\n";
    }
    const IncidentPackage cut = PackageOf(endless);
    const std::string& text = cut.Value("log_text");
    const size_t notice = text.rfind("... ");
    CHECK(text.size() <= kMostLogBytes && cut.Value("log_clipped") == "yes");
    CHECK(notice != std::string::npos && text.substr(0, notice) == endless.text.substr(0, notice) && text[notice - 1] == '\n');
    CHECK(text.substr(notice) == "... " + std::to_string(kLines - Count(text.substr(0, notice), "\n")) + " more lines do not fit this report\n");
}

void EssentialsKept() {
    const std::string text = PackageOf(LargestAttempt()).Value("log_text");
    const BuildSurvey survey = SurveyOf(LargestGame());
    for (const FeatureSurvey& feature : survey.features) {
        CHECK(Has(text, std::string("\n  ") + feature.name + ": " + SurveyStateName(feature.state) + ": "));
    }
    for (const char* part : {kDiagnosticsBegin, "\n  TITLE_ID: CUSA18093\n", "\n  supported build of this TITLE_ID: ", kCanonicalLine, "\n  segment 0 ",
                             "\nRequired files of ", "\nArchives:\n", "\nCompatibility summary:\n", "\nFiles: ", kDiagnosticsEnd}) {
        CHECK(Has(text, part));
    }
    const std::string cut = "... (400 bytes)\n";
    CHECK(Has(text, "\n  APP_VER: " + std::string(120, '1') + cut) && Has(text, "\n  VERSION: " + std::string(120, '2') + cut));
    const std::set<std::string> hashes = HashesIn(text);
    CHECK(hashes.contains(Sha256(TheEdition().at("eboot.bin"))) && hashes == HashesIn(Joined(Diagnose(LargestGame()).lines)));
    CHECK(Has(text, " more files of the game\n") && Has(text, " other files, not named here\n"));
}

void NothingSent() {
    Pages pages;
    const auto silent = [&] {
        return !pages.Asking() && !Has(pages.text(), "Sending") && pages.log == std::vector<std::string>{std::string("Bug report: service ") + kService};
    };
    CHECK(silent());
    pages.Refuse(RefusedEdition());
    CHECK(silent());
    for (const char* button : {"View diagnostics", "Save report", "Open Bug Report"}) {
        pages.Press(button);
        CHECK(silent());
    }
    CHECK(pages.OnBugReport() && Has(pages.text(), "Nothing is sent unless you press Send report."));
    pages.PressInRow("Preview", "Open preview");
    CHECK(silent());
    pages.PressInRow("Save a copy", "Save report");
    CHECK(silent());
    pages.Refuse(RefusedEdition());
    CHECK(silent());
}

void Cancelled() {
    Pages pages;
    const std::string preview = IncidentPreviewText(*pages.Refuse(RefusedEdition()));
    pages.Press("Open Bug Report");
    pages.PressInRow("Send report", "Send report");
    CHECK(pages.Asking() && Has(pages.text(), "Send this report to the developer?"));
    CHECK(Has(pages.text(), preview));
    pages.PressInPopup("Cancel");
    CHECK(!pages.Asking() && !Has(pages.text(), "Sending"));
    CHECK(Has(pages.text(), preview) && Has(pages.text(), "(x) Use this report"));
    CHECK(pages.log.size() == 1);
}

void RefusalReason() {
    const GameBuild& usa = LabBuild(kUsa100);
    const Files game = LabGame(usa);
    const std::string eboot = LabEboot(usa);
    const std::pair<Files, std::string> cases[] = {
        {TheEdition(), std::string("Known edition, not supported yet: ") + kEditionLabel},
        {EditionNamed(AsiaSfo({.version = "01.03"})), "13 Sentinels: Aegis Rim version not supported yet"},
        {WithEboot(game, LabEboot(usa, kCodeByte)), "Executable not recognized"},
        {WithEboot(game, LabEboot(LabBuild(kAsia100))), "Files of different versions"},
        {WithEboot(game, eboot.substr(0, eboot.size() / 2)), "Could not read the game files"}};
    std::set<std::string> reasons;
    for (const auto& [files, title] : cases) {
        const InstallResult result = Attempt(files);
        const AttemptReport attempt = AttemptOf(result);
        CHECK(attempt.reason == title);
        CHECK(attempt.reason == DescribeInstall(result).title && !result.detail.empty());
        CHECK(attempt.text.starts_with("Installation refused: " + attempt.reason + "\n  " + result.detail + "\n"));
        CHECK(Has(attempt.text, result.mixed) && Has(AttemptDescription(attempt), attempt.reason));
        reasons.insert(attempt.reason);
    }
    CHECK(reasons.size() == std::size(cases));
}

// ---------------------------------------------------------------- counterproofs ---

void AnotherRegionsPatches() {
    Guest guest = EditionGuest();
    const std::vector<uint8_t> before = guest.bytes;
    CHECK(SurveyOf(TheEdition()).closest == std::vector<std::string>{"CUSA10602-1.04"});
    std::set<std::string> keys = CodeBuildKeys();
    keys.insert({"", "CUSA18093", kAsia102});
    for (const Feature install : {InstallSkipIntro, InstallExitGame, InstallReadback, InstallResolution}) {
        for (const std::string& key : keys) {
            CHECK(install(guest, key.c_str()) == 0);
        }
        CHECK(install(guest, nullptr) == 0);
    }
    for (const LzcntBuild& known : lzcnt_builds) {
        CHECK(known.image.size != guest.size || known.image.entry != guest.entry);
    }
    CHECK(lzcnt_compat_install(guest.image(), guest.size, guest.entry, guest.stubs(), kStubRoom, nullptr) == LZCNT_COMPAT_UNKNOWN_IMAGE);
    CHECK(guest.bytes == before);
}

void WrongReport() {
    const std::string own = Sha256(TheEdition().at("eboot.bin"));
    Pages pages;
    pages.ShowBugReport();
    pages.Refuse(RefusedEdition());
    // Another session's log is sent only when the player chooses it, and the preview then shows that.
    int older = 0;
    for (; older < 2 && !Has(pages.text(), kOlderSession); ++older) {
        pages.UseLog(older);
        pages.PressInRow("Preview", "Open preview");
    }
    CHECK(Has(pages.text(), kOlderSession) && !Has(pages.text(), own));
    // The next refused installation takes its place without being asked to.
    const std::shared_ptr<const IncidentPackage> package = pages.Refuse(RefusedEdition());
    CHECK(!Has(pages.text(), kOlderSession) && Has(pages.text(), "(x) Use this report"));
    pages.PressInRow("Preview", "Open preview");
    CHECK(Has(pages.text(), IncidentPreviewText(*package)) && Has(pages.text(), own) && !Has(pages.text(), kOlderSession));
}

void HashesLost() {
    const std::string text = PackageOf(AttemptOf(RefusedEdition())).Value("log_text"), hash = Sha256(TheEdition().at("eboot.bin"));
    CHECK(HashesIn(text).contains(hash));
    for (const std::string& instead : {std::string("<secret>"), hash.substr(0, 63), std::string(64, '0')}) {
        std::string changed = text;
        for (size_t at = changed.find(hash); at != std::string::npos; at = changed.find(hash)) {
            changed.replace(at, hash.size(), instead);
        }
        CHECK(HashesIn(changed) != HashesIn(text));
    }
}

std::string RequiredFilesOf(const Files& game) {
    const UnsupportedReport report = Diagnose(game);
    for (const std::string& line : report.lines) {
        if (line.starts_with("Required files of ")) {
            return line;
        }
    }
    throw std::runtime_error("the diagnosis names no required files");
}
bool EndsWith(const std::string& line, std::string_view end) {
    if (!line.ends_with(end)) {
        std::printf("\"%s\" does not end with \"%s\"\n", line.c_str(), std::string(end).c_str());
    }
    return line.ends_with(end);
}

void UpdateTakenForWhole() {
    size_t updates = 0;
    for (const GameBuild& build : Labs()) {
        if (!IsUpdateBuild(build)) {
            continue;
        }
        ++updates;
        const About update(build.label);
        const Files whole = LabGame(build), alone = LabUpdate(build);
        const BuildSurvey of_whole = SurveyOf(whole), of_update = SurveyOf(alone);
        CHECK(!of_whole.update_alone && Is(of_whole, kSurveyLanguages, State::kVerified));
        CHECK(of_update.update_alone);
        for (const char* name : {kSurveyLanguages, kSurveyText, kSurveyInterface, kSurveyVoices, kSurveyKorean}) {
            CHECK(Is(of_update, name, State::kNotChecked));
        }
        for (const char* name : {kSurveyBootImage, kSurveyModules}) {
            CHECK(Is(of_update, name, build.update_modules ? State::kVerified : State::kNotChecked));
        }
        CHECK(FeatureOf(of_update, kSurveyPrompts).state != State::kVerified);
        const FeatureSurvey& languages = FeatureOf(of_update, kSurveyLanguages);
        CHECK(BeginsWith(languages, kInBase));
        for (const TextLanguage& language : build.text_languages) {
            CHECK(Has(languages.reason, std::string(language.name) + " (" + std::string(language.archive) + ")"));
        }

        CHECK(EndsWith(RequiredFilesOf(whole), " present"));
        CHECK(Has(RequiredFilesOf(alone), std::string(" present, ") + kInBase) && !Has(RequiredFilesOf(alone), "missing"));
        CHECK(EndsWith(RequiredFilesOf(Without(whole, "sce_discmap_patch.plt")), " present, missing of the update: sce_discmap_patch.plt"));
        CHECK(EndsWith(RequiredFilesOf(Without(whole, "sce_discmap.plt")), " present, missing of the base game: sce_discmap.plt"));

        // Without the only archive of its base game a game looks like the update alone, and nothing is claimed of it.
        const BuildSurvey incomplete = SurveyOf(Without(whole, std::string(build.text_languages.front().archive)));
        const bool only = build.text_languages.size() == 1;
        CHECK(incomplete.update_alone == only && Is(incomplete, kSurveyLanguages, only ? State::kNotChecked : State::kMissing));
    }
    CHECK(updates == 5);

    const GameBuild& usa = LabBuild("CUSA19610-1.02");
    const Files later = Overlay(LabUpdate(usa), {{"sce_sys/param.sfo", Sfo({{"APP_VER", "01.05"}, {"CATEGORY", "gp"}, {"CONTENT_ID", usa.content_id},
                                                                            {"TITLE", kGameTitle}, {"TITLE_ID", usa.title_id}, {"VERSION", "01.00"}})}});
    CHECK(SurveyOf(later).update_alone && Is(SurveyOf(later), kSurveyLanguages, State::kNotChecked));
    Files base = LabGame(LabBuild(kUsa100));
    std::erase_if(base, [](const auto& file) { return file.first.ends_with(".CPK"); });
    CHECK(!SurveyOf(base).update_alone && Is(SurveyOf(base), kSurveyLanguages, State::kMissing));
}

void ArchiveNotListed() {
    const Files game = LabGame(LabBuild(kAsia100));
    const std::string name = "ROBO_CN.CPK", contents = game.at(name);
    CHECK(Is(SurveyOf(game), kSurveyLanguages, State::kVerified));
    const std::pair<const char*, MemorySource> sources[] = {
        {"cut off", MemorySource(Overlay(game, {{name, contents.substr(0, 0x840)}}))},
        {"shorter than it is listed", MemorySource(game, {{name, contents.size() + 1}})}};
    for (const auto& [what, source] : sources) {
        const About archive(what);
        const FeatureSurvey languages = FeatureOf(SurveyOf(source, game.at("sce_sys/param.sfo")), kSurveyLanguages);
        CHECK(Is(languages, State::kAmbiguous));
        CHECK(BeginsWith(languages, "not proven to be read by this executable: ") && Has(languages.reason, "Simplified Chinese"));
        CHECK(Says(languages.details, "Simplified Chinese: ROBO_CN.CPK present, cannot be listed: "));
    }
}

void DigitsThatAreNoHash() {
    const auto fits = [](const std::string& text) {
        const Ranges runs = HexRuns(text);
        return std::all_of(runs.begin(), runs.end(), [&](const auto& run) { return FitsHash(text, run.first, run.second); });
    };
    const std::string one = Sha256("one"), two = Sha256("two"), digits(120, '1'), cut = "... (400 bytes)";
    for (const std::string& text : {one + two, "SHA-256 " + one + "0", "  VERSION: " + digits + "\n", "SHA-256 " + digits + cut, digits + cut}) {
        CHECK(!fits(text));
    }
    for (const std::string& text : {one + " " + two, "SHA-256 " + one, "  APP_VER: " + digits + cut, "VERSION " + digits + cut}) {
        CHECK(fits(text));
    }
    CHECK(HashesIn("APP_VER " + digits + cut + " VERSION " + digits + cut).empty());
    CHECK((HashesIn(one + "\n" + two) == std::set<std::string>{one, two}));

    std::string report = PackageOf(LargestAttempt()).Value("log_text");
    const std::string own = Sha256(TheEdition().at("eboot.bin"));
    CHECK(fits(report));
    const size_t at = report.find(own);
    REQUIRE(at != std::string::npos);
    report.insert(at, own);
    CHECK(!fits(report));
}

constexpr Scenario kScenarios[] = {
    {18, "a known build", KnownBuild},
    {19, "a proven equivalent variant", EquivalentVariant},
    {20, "an unknown variant", UnknownVariant},
    {21, "an incompatible executable", IncompatibleExecutable},
    {22, "diagnosed from a package", ByPackage},
    {23, "diagnosed from a folder", ByFolder},
    {24, "the canonical identity", CanonicalIdentity},
    {25, "the hashes of the segments", SegmentHashes},
    {26, "the modules", Modules},
    {27, "the closest structural profile", ClosestProfile},
    {28, "sites that cannot be told apart", AmbiguousMatch},
    {29, "missing information", MissingInformation},
    {30, "an incomplete file", IncompleteFile},
    {31, "a corrupted file", CorruptedFile},
    {32, "nothing of the game is run", NothingExecuted},
    {33, "the game is not altered", NotAltered},
    {34, "nothing is installed", NotInstalled},
    {35, "every feature has a state", EveryFeature},
    {36, "the compatibility summary", Summary},
    {37, "the same on Windows and Linux", SameEverywhere},
    {38, "Skip Intro", SkipIntro},
    {39, "Exit Game", ExitGame},
    {40, "Render Resolution", RenderResolution},
    {41, "Save thumbnail readback", SaveThumbnails},
    {42, "Controller prompts", ControllerPrompts},
    {43, "the needed modules", NeededModules},
    {44, "fingerprints", Fingerprints},
    {45, "incompatible features", IncompatibleFeatures},
    {46, "no hook while diagnosing", NoHooks},
    {47, "how the known builds relate", KnownRelations},
    {48, "sites that overlap", Overlaps},
    {49, "the report is made", ReportMade},
    {50, "the report of the current attempt", CurrentAttempt},
    {51, "the report is selected by itself", SelectedAlone},
    {52, "the preview", Preview},
    {53, "Save report", SaveReport},
    {54, "without a service", Offline},
    {55, "the hashes stay", HashesKept},
    {56, "no personal paths", NoPersonalPaths},
    {57, "no credentials", NoCredentials},
    {58, "nothing out of the game's files", NoGameData},
    {59, "size limits", SizeLimits},
    {60, "the essentials stay", EssentialsKept},
    {61, "nothing is sent by itself", NothingSent},
    {62, "cancelled", Cancelled},
    {63, "why it was refused", RefusalReason},
    {98, "counterproof: another region's patches", AnotherRegionsPatches},
    {99, "counterproof: the wrong report", WrongReport},
    {100, "counterproof: hashes lost", HashesLost},
    {107, "counterproof: an update taken for a whole game", UpdateTakenForWhole},
    {108, "counterproof: an archive that cannot be listed", ArchiveNotListed},
    {109, "counterproof: digits that are no hash", DigitsThatAreNoHash},
};

} // namespace

int main() { return RunScenarios("build diagnosis", kScenarios); }
