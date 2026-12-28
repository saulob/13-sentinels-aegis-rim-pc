// Every rule about the build map and its report against the defect it is there for: it holds, it fails with the defect and
// it holds again without it. The defects are in bugreports04_map_defects/.
#include "bugreports04_map_lab.h"

#include "announced.h"

#include "bugreports04_map_defects/defects.h"
#include "diagnosis_pages.h"
#include "log_scrubber.h"

using namespace maps;
using defects::Defect;

namespace {

constexpr char kEboot[] = "  file eboot.bin: ", kResult[] = "  result: ", kEvidence[] = "  evidence: ", kLibc[] = "sce_module/libc.prx";

template <typename Rule> void Detects(Defect defect, Rule&& rule) {
    CHECK(rule());
    defects::active = defect;
    bool held = true;
    try {
        held = rule();
    } catch (...) {
        defects::active = Defect::kNone;
        throw;
    }
    defects::active = Defect::kNone;
    CHECK(!held);
    CHECK(rule());
}

const Files& Whole() {
    static const Files game = WholeGame();
    return game;
}
const Files& Unknown() {
    static const Files game = WithEboot(LabGame(LabBuild(kUsa100)), LabEboot(LabBuild(kUsa100), kCodeByte));
    return game;
}
bool HasLineSoftly(const LineList& lines, std::string_view line) { return std::find(lines.begin(), lines.end(), line) != lines.end(); }
std::string StateAt(const Files& game, const char* feature, const char* name) { return PlaceOf(MapOf(game), feature, name).state; }

// ---------------------------------------------------------------- the identities ---

void StoppedAtVersion() {
    const Files game = Overlay(Whole(), {{"sce_sys/param.sfo", AsiaSfo({.version = "07.77"})}});
    Detects(Defect::kStopAtVersion, [&] { return FeatureCount(MapIn(Diagnose(game).lines)) == kFeatures; });
}
void WrongCanonical() {
    const std::string line = "  canonical identity (13S-CANON-EXE-V1): " + Canonical(Whole().at("eboot.bin"));
    Detects(Defect::kWrongCanonical, [&] { return HasLineSoftly(Diagnose(Whole()).lines, line); });
}
void FalseMatch() {
    Detects(Defect::kFalseMatch, [] { return Has(After(MapOf(Unknown()), kResult), kNotProven); });
}
void WrongSegment() {
    Detects(Defect::kWrongSegment, [] { return Has(After(MapOf(Unknown()), "  segment eboot.bin 1: "), "contents of A"); });
}
void FalseModule() {
    Detects(Defect::kFalseModule, [] { return StateIn(After(MapOf(Whole()), "  file libc.prx: ")) == "CONTENTS_DIFFER"; });
}

// ------------------------------------------------------------------- the places ---

void TwiceIsUnique() {
    const Files game = WholeGame([](FeatureCode& code) { code.Scene(0x1000); });
    Detects(Defect::kTwiceIsUnique, [&] { return StateAt(game, kSurveySkipIntro, "logo scene code") == "AMBIGUOUS"; });
}
void MissingIsValid() {
    const Files game = WholeGame([](FeatureCode& code) { code.Put(FeatureCode::kScene, "cc"); });
    Detects(Defect::kMissingIsValid, [&] { return StateAt(game, kSurveySkipIntro, "logo scene code") == "MISSING"; });
}
void InvalidIsVerified() {
    const Files game = WholeGame([](FeatureCode& code) { code.Put(FeatureCode::kPoll, "cc"); });
    Detects(Defect::kInvalidIsVerified, [&] { return StateAt(game, kSurveySkipIntro, "button poll function") == "INVALID"; });
}
void RelationIgnored() {
    const Files game = WholeGame([](FeatureCode& code) { code.Call(FeatureCode::kMenu.picker + 0x1e, FeatureCode::kMenu.query); });
    Detects(Defect::kIgnoreRelation, [&] { return StateAt(game, kSurveyMenuButtons, "icon picker") == "INVALID"; });
}
void ProfileIsProof() {
    Detects(Defect::kProfileIsProof, [] {
        const LineList map = MapOf(Whole());
        return Has(After(map, "  closest reference: "), "evidence only") && Has(After(map, kResult), kNotProven);
    });
}
void TableNeeded() {
    Detects(Defect::kNeedTable, [] { return PlaceOf(MapOf(Whole()), kSurveySkipIntro, "logo scene code").at == FeatureCode::kScene; });
}
void ReferenceLeaked() {
    std::vector<GameBuild> builds(Labs().begin(), Labs().end());
    std::erase_if(builds, [](const GameBuild& build) { return CodeBuildKey(build) == "CUSA10602-1.04"; });
    Detects(Defect::kLeakReference, [&] { return !Has(Joined(MapOf(Whole(), builds)), "CUSA10602-1.04"); });
}
void FeaturesClaimed() {
    const Files game = WholeGame([](FeatureCode& code) { Erase(code, FeatureCode::kFlagGetter, FeatureCode::kSize - FeatureCode::kFlagGetter); });
    Detects(Defect::kClaimFeatures, [&] { return StateIn(FeatureLine(MapOf(game), "Exit Game")) == "MISSING"; });
}

// ---------------------------------------------------------------- the selected game ---

// A selection that is not the same all the time: another eboot.bin from the second reading on, or an unreadable module.
class Unsteady final : public GameSource {
public:
    explicit Unsteady(bool changes) : files_(Whole()), changes_(changes) {}
    std::string Kind() const override { return files_.Kind(); }
    std::vector<SourceEntry> Files() const override { return files_.Files(); }
    bool Read(const std::string& path, uint64_t most, std::vector<uint8_t>& out) const override {
        if (!changes_ && path == kLibc) {
            return false;
        }
        const bool read = files_.Read(path, most, out);
        if (changes_ && read && path == "eboot.bin" && reads_++) {
            out.back() ^= 1;
        }
        return read;
    }
    bool ReadRange(const std::string& path, uint64_t offset, size_t length, std::vector<uint8_t>& out) const override {
        return files_.ReadRange(path, offset, length, out);
    }

private:
    MemorySource files_;
    bool changes_;
    mutable int reads_ = 0;
};
void ImageChanged() {
    Detects(Defect::kReadOnce, [] {
        const LineList map = MapOf(Unsteady(true), AsiaSfo());
        return HasLineSoftly(map, "  unavailable: changed or became unreadable during the diagnosis: eboot.bin") && After(map, kEvidence) == "incomplete";
    });
}
void InstallationChanged() {
    const Port port;
    Prepare(port, LabBuild(kUsa100));
    defects::installation = port.Paths(LabBuild(kUsa100)).app0;
    const Files before = port.GameFiles();
    Detects(Defect::kChangeInstallation, [&] {
        LabInstall(port, kPackage, Put(port, kPackage, "game", Whole()), kBase);
        const bool same = port.GameFiles() == before;
        Remove(defects::installation / "diagnosed.txt");
        return same;
    });
}
void ReadErrorHidden() {
    Detects(Defect::kHideReadError, [] { return HasLineSoftly(MapOf(Unsteady(false), AsiaSfo()), "  unavailable: libc.prx cannot be read"); });
}
void ImagePatched() {
    const MemorySource source(Whole());
    const std::string& eboot = Whole().at("eboot.bin");
    Detects(Defect::kPatchImage, [&] {
        GameExecutables files = ReadExecutables(source, AsiaSfo(), Labs());
        SurveyBuild(source, AsiaSfo(), files, Labs());
        return std::string(files.eboot.bytes.begin(), files.eboot.bytes.end()) == eboot;
    });
}

// ------------------------------------------------------------------- the report ---

const InstallResult& Refusal() {
    static const InstallResult result = Attempt(Whole());
    return result;
}
std::string FromLog(const std::string& text) {
    const TempFolder folder;
    GameLog log;
    log.path = folder.path() / kRunningLog;
    log.name = kRunningLog;
    log.bytes = text.size();
    Write(log.path, text);
    const std::optional<IncidentPackage> package = BuildIncidentPackage("The game could not be installed", log, Installed(), Private());
    REQUIRE(package);
    return package->Value("log_text");
}
std::string Filler() {
    std::string text;
    while (text.size() < 700 * 1024) {
        text += "Launcher: line " + std::to_string(text.size()) + " of something else\n";
    }
    return text;
}

void HashesLost() {
    const std::string hash = Sha256(Whole().at("eboot.bin"));
    const AttemptReport attempt = AttemptOf(Refusal());
    Detects(Defect::kLoseHashes, [&] { return Has(PackageOf(attempt).Value("log_text"), hash); });
}
void BlockCut() {
    const std::string block = Joined(AttemptLogLines(Refusal(), 1));
    Detects(Defect::kCutBlock, [&] { return Has(FromLog(block + Filler()), block); });
}
void FirstAttempt() {
    const std::string first = Joined(AttemptLogLines(Refusal(), 1)), second = Joined(AttemptLogLines(Refusal(), 2));
    Detects(Defect::kFirstAttempt, [&] {
        const std::string text = FromLog(first + second + Filler());
        return Has(text, second) && !Has(text, "Installation attempt 1 ");
    });
}
void PathTold() {
    AttemptReport attempt = AttemptOf(Refusal());
    attempt.text += "  C:\\Users\\ana.silva\\Games\\eboot.bin on DESKTOP-ANA7\n";
    Detects(Defect::kTellPath, [&] { return !Has(IncidentPreviewText(PackageOf(attempt)), "ana.silva"); });
}
// An altered report lies beside the next game. The boot image check refuses it too, later, so the refusal is named.
void ReportTrusted() {
    std::string tampered = Joined(Diagnose(Unknown()).lines);
    const size_t verdict = tampered.find(kNotProven);
    REQUIRE(verdict != std::string::npos);
    tampered.replace(verdict, std::string_view(kNotProven).size(), kProven);
    defects::report = tampered;
    Detects(Defect::kTrustReport, [&] {
        const Port port;
        Write(port.temp() / "player" / "tsr_report_1.txt", tampered);
        const InstallResult result = LabInstall(port, kFolder, port.Source("game", Unknown()), kBase);
        return result.status == InstallStatus::kUnknownExecutable && !port.Installed(LabBuild(kUsa100));
    });
}
void PartIsWhole() {
    const Files game = fixture::Without(Whole(), kLibc);
    Detects(Defect::kPartIsWhole, [&] { return After(MapOf(game), kEvidence) == "incomplete"; });
}
void SystemTold() {
    Detects(Defect::kTellSystem, [] { return !Has(Joined(Diagnose(Whole()).lines), repair::ThisSystem()); });
}
void OldReport() {
    Detects(Defect::kOldReport, [] {
        const LineList map = MapIn(Diagnose(Whole()).lines);
        return !After(map, kEboot).empty() && !PlaceOf(map, kSurveySkipIntro, "logo scene code").line.empty() && FeatureCount(map) == kFeatures;
    });
}

constexpr Scenario kScenarios[] = {
    {251, "stopped at the unknown VERSION", StoppedAtVersion},
    {252, "a wrong canonical identity", WrongCanonical},
    {253, "a false match between builds", FalseMatch},
    {254, "a wrong hash of a segment", WrongSegment},
    {255, "a module given to a build", FalseModule},
    {256, "a place that is there twice taken for the one", TwiceIsUnique},
    {257, "a missing place taken for valid", MissingIsValid},
    {258, "an invalid place taken for verified", InvalidIsVerified},
    {259, "a broken relation ignored", RelationIgnored},
    {260, "the closest profile taken for proof", ProfileIsProof},
    {261, "nothing found without a table of the build", TableNeeded},
    {262, "the reference left out leaks into the result", ReferenceLeaked},
    {263, "features claimed", FeaturesClaimed},
    {264, "the executable changed meanwhile", ImageChanged},
    {265, "the installed game changed", InstallationChanged},
    {266, "hashes lost in the privacy filter", HashesLost},
    {267, "the block cut", BlockCut},
    {268, "the report of an earlier attempt", FirstAttempt},
    {269, "a personal path told", PathTold},
    {270, "an altered report taken for permission", ReportTrusted},
    {271, "an incomplete diagnosis called complete", PartIsWhole},
    {272, "a difference between Windows and Linux", SystemTold},
    {273, "a read error hidden", ReadErrorHidden},
    {274, "the image patched", ImagePatched},
    {275, "the short report of 0.1.0", OldReport},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, build map counterproofs", argc, argv); }
