// Every rule about the search in an unknown version and about keeping its diagnosis whole, against the defect it is there
// for: it holds, it fails with the defect and it holds again without it. The defects are in
// bugreports04_discovery_defects/. The service's, 362, 363 and 365, are in
// server/13-sentinels-bug-reports/test/missing_diagnostics.test.js.
#include "bugreports04_discovery_lab.h"

#include "announced.h"
#include "bugreports04_discovery_defects/defects.h"
#include "long_logs.h"
#include "report_service.h"

#include "incident_client.h"
#include "json_lite.h"

using namespace discovery;
using defects::Defect;

namespace {

template <typename Rule> void Detects(Defect defect, Rule&& rule) {
    // A sound run's facts must not answer for the defective one, nor the other way round.
    const auto fresh = [&] {
        ForgetTitleWork();
        return rule();
    };
    CHECK(fresh());
    defects::active = defect;
    bool held = true;
    try {
        held = fresh();
    } catch (...) {
        defects::active = Defect::kNone;
        throw;
    }
    defects::active = Defect::kNone;
    CHECK(!held);
    CHECK(fresh());
}

std::string CheatState(const LineList& map, const char* place) { return PlaceOf(map, kSurveyCheats, place).state; }
bool Contains(const LineList& lines, std::string_view part) { return Has(Joined(lines), part); }

// ------------------------------------------------------------------- the search ---

Files WithoutDamage() {
    return WholeGame([](FeatureCode& code) { Erase(code, FeatureCode::CheatAt(CHEAT_SITE_DAMAGE), 0x80); });
}
void AddressLeaked() {
    const Files game = WithoutDamage();
    Detects(Defect::kLeakAddress, [&] {
        const Place place = PlaceOf(MapOf(game, EarlyBuilds()), kSurveyCheats, "damage");
        return place.state == "MISSING" && !place.at;
    });
}
void HiddenReference() {
    const Files game = WholeGame();
    Detects(Defect::kHiddenReference, [&] { return CheatState(MapOf(game, EarlyBuilds()), "damage") != "VERIFIED"; });
}
void HiddenHash() {
    defects::hidden = WithEdition();
    Detects(Defect::kHiddenHash, [] { return Contains(MapOf(TheEdition()), kNotProven); });
}
void WrongUnique() {
    const Files game = LoneGetter();
    Detects(Defect::kLoneGetterCounts, [&] {
        const std::string state = CheatState(MapOf(game, EarlyBuilds()), "Meta-Skill count");
        return state == "UNRESOLVED";
    });
}
void IncompleteSet() {
    const Files game = WithoutDamage();
    Detects(Defect::kPartIsProven, [&] { return CheatState(MapOf(game), "experience") == "UNIQUE"; });
}
void CheatFalsePositive() {
    const Files game = OtherCount();
    Detects(Defect::kIgnoreOtherCount, [&] {
        const LineList map = MapOf(game);
        return CheatState(map, "Meta-Skill count") == "INVALID" && StateIn(FeatureLine(map, "Cheat Infinite Meta-Skills")) == "INVALID";
    });
}
void OthersLetters() {
    const Files game = WithLetters();
    Detects(Defect::kLettersOfAnyone, [&] { return After(MapOf(game), "  letters at 0x2c00: ").starts_with("of no known build; "); });
}
void MissingPage() {
    const Files game = WithLetters();
    Detects(Defect::kLoseLetters, [&] { return !After(MapOf(game), "  letters at 0x2c00: ").empty(); });
}
void UnknownTexture() {
    Detects(Defect::kAnyTextureKnown, [] { return !Contains(MapOf(WholeGame()), "the art of "); });
}
void OtherFirstPass() {
    const Files game = WithPasses(17);
    Detects(Defect::kOtherFirstPass, [&] { return After(MapOf(game), std::string("  value ") + kSurveyWideView + " / " + kPassByCode + ": ") == "0xb"; });
}
void UnknownLzcnt() {
    const Files game = WholeGame([](FeatureCode& code) { code.Put(0x1000, "f34d0fbdfc"); });
    Detects(Defect::kAnyLzcnt, [&] { return Contains(MapOf(game), ", 1 without a known shape"); });
}
void OffsetsDecide() {
    Detects(Defect::kOffsetsDecide, [] { return After(MisleadingMap(), "  closest reference: ").starts_with("B;"); });
}

// ------------------------------------------------------------------- the report ---

std::string Log(const IncidentPackage& package) { return package.Value("log_text"); }
const std::string& Block() {
    static const std::string block = MadeUpBlock(1, 200 * kKiB);
    return block;
}
void KeepsBlock(Defect defect) {
    Detects(defect, [] { return Has(Log(LogFile().Fill(kMiB).Add(Block()).Fill(kMiB).Report()), Block()); });
}
size_t LinesWith(std::string_view text, std::string_view part) {
    size_t lines = 0;
    for (size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, text.find('\n', at + 1))) {
        ++lines;
    }
    return lines;
}
void KeepsLines(Defect defect, std::string_view part) {
    REQUIRE(LinesWith(Block(), part) > 100);
    Detects(defect, [&] { return LinesWith(Log(LogFile().Fill(kMiB).Add(Block()).Report()), part) == LinesWith(Block(), part); });
}
void SilentCut() {
    const std::string block = MadeUpBlock(1, 700 * kKiB);
    Detects(Defect::kSilentCut, [&] {
        const std::string text = Log(LogFile().Add(block).Fill(kMiB).Report());
        return Has(text, "is INCOMPLETE below.\n") && Has(text, "do not fit here: it is INCOMPLETE.");
    });
}
void LastPlaces() { KeepsLines(Defect::kLoseLastPlaces, "  point "); }
void HashRemoved() { KeepsLines(Defect::kLoseHash, "SHA-256 "); }
void RelationRemoved() { KeepsLines(Defect::kLoseRelation, "; hangs on "); }
void ValidatorRemoved() { KeepsLines(Defect::kLoseValidator, "validator on the sites found"); }
void AttemptsMixed() {
    const std::string second = MadeUpBlock(2, 200 * kKiB);
    Detects(Defect::kMixAttempts, [&] {
        const std::string text = Log(LogFile().Add(Block()).Fill(kMiB).Add(second).Fill(kMiB).Report());
        return Has(text, second) && !Has(text, "Installation attempt 1 ");
    });
}
void After256KiB() { KeepsBlock(Defect::kFirst256KiB); }
void LetterCut() {
    const std::string text = LinesOf(900 * kKiB) + "\xE5\x8D\x81\xE4\xB8\x89\n";
    Detects(Defect::kCutLetter, [&] { return IsUtf8(Log(ReportOfLog(text))); });
}
void OtherRequest() {
    const IncidentPackage package = ReportOfLog(Block());
    Detects(Defect::kOtherRequest, [&] {
        const std::optional<json::Value> sent = json::Parse(IncidentRequestJson(package));
        return sent && IncidentPreviewText(SentReportOf(*sent)) == IncidentPreviewText(package);
    });
}
void PathTold() {
    const std::string text = "cannot open C:\\Users\\ana.silva\\Games on DESKTOP-ANA7\n" + Block();
    Detects(Defect::kTellPath, [&] {
        const std::string preview = IncidentPreviewText(ReportOfLog(text));
        return !Has(preview, "ana.silva") && !Has(preview, "DESKTOP-ANA7");
    });
}
void ReportTrusted() {
    const Files unknown = WithEboot(LabGame(LabBuild(kUsa100)), LabEboot(LabBuild(kUsa100), kCodeByte));
    const Files game = Overlay(unknown, {{"tsr_report_1.txt", std::string("  result: not supported; ") + kProven + "\n"}});
    Detects(Defect::kTrustReport, [&] { return Contains(MapOf(game), kNotProven); });
    const Port port;
    const InstallResult result = LabInstall(port, kFolder, port.Source("game", game), kBase);
    CHECK(result.status == InstallStatus::kUnknownExecutable && !port.Installed(LabBuild(kUsa100)));
}
void PartIsWhole() {
    const MemorySource source(WholeGame());
    const std::string sfo = AsiaSfo();
    const size_t room = Joined(MapOf(source, sfo)).size() - 3000;
    Detects(Defect::kPartIsWhole, [&] { return After(MapOf(source, sfo, Labs(), LabReferences(), room), "  evidence: ") == "incomplete"; });
}
void OriginalChanged() {
    const Port port;
    const fs::path game = port.Source("game", WholeGame());
    const std::string eboot = WholeGame().at("eboot.bin");
    defects::original = game / "eboot.bin";
    Detects(Defect::kChangeFile, [&] {
        MapOf(*OpenFolderSource(game), AsiaSfo());
        const bool same = ReadWhole(game / "eboot.bin") == eboot;
        Write(game / "eboot.bin", eboot);
        return same;
    });
}
void PatchedWhileLooking() {
    const Files game = WholeGame();
    Detects(Defect::kPatchWhileLooking, [&] { return StateIn(FeatureLine(MapOf(game), "True Ultrawide")) == "VERIFIED"; });
}
void ShortReport() { KeepsBlock(Defect::kReportOf60KiB); }

// ------------------------------------------------------------ the room of a report ---

void KeepsDiagnosisOf(Defect defect, size_t bytes, std::string_view after) {
    const std::string block = MadeUpBlock(1, bytes);
    Detects(defect, [&] {
        const IncidentPackage package = LogFile().Fill(kMiB).Add(block).Add(after).Report();
        return Has(Log(package), block) && Has(Log(package), after) && package.whole_diagnosis.empty();
    });
}
void Reserve5KiB() { KeepsDiagnosisOf(Defect::kReserve5KiB, 509 * kKiB, ""); }
void Reserve16KiB() { KeepsDiagnosisOf(Defect::kReserve16KiB, 500 * kKiB, "Launcher: closed, starting the game\n"); }
void CutNeedlessly() { KeepsDiagnosisOf(Defect::kCutNeedlessly, 300 * kKiB, "Launcher: closed, starting the game\n"); }

// The first search may know everything; the second one has to be made without the hidden builds.
void HiddenThroughCache() {
    constexpr char kHidden[] = "CUSA10602-1.04";
    const Guest guest = MadeUpGuest();
    const std::string content = ContentOf(guest);
    const Surveyed& cheats = kSurveyors[FeatureIndex(kSurveyCheats)];
    const std::set<std::string> all = CodeBuildKeys();
    AllSearches().key_of = [](const std::string& image, const Search& search) {
        return defects::Has(Defect::kSharedSearches) ? image + " " + search.surveyor->feature : KeyOfSearch(image, search);
    };
    Detects(Defect::kSharedSearches, [&] {
        AllSearches().found.clear();
        SearchIn(guest, content, {{all.begin(), all.end()}, &cheats});
        const CodeSurvey& hidden = SearchIn(guest, content, {Known(kHidden, Hidden::kFamily), &cheats});
        return !hidden.validated && NamesNoHidden(hidden, kHidden, Hidden::kFamily);
    });
}
// A call of the function at the known distance that is another one's all the same: never more than a hint.
void WrongRelationValidated() {
    const Files game = WithMetaCalls();
    Detects(Defect::kRelationIsProof, [&] {
        const LineList map = MapOf(game, EarlyBuilds());
        return CheatState(map, "Meta-Skill use") == "UNIQUE" && !Has(PlaceOf(map, kSurveyCheats, "Meta-Skill use").line, "VERIFIED") &&
               !Contains(map, kProven);
    });
}

void FirstFormPass() {
    const Files game = WithPasses(16);
    Detects(Defect::kFirstFormPass, [&] {
        return After(MapOf(game), std::string("  value ") + kSurveyWideView + " / " + kPassOfForm + ": ") != "0xb";
    });
}
void ReusedByTheWrongKey() {
    const Files game = WithTitles(TexturePack(64, 32, 64, 2048), [] {
        std::string other = TexturePack(64, 32, 64, 2048);
        other.back() = 'b';
        return other;
    }());
    Detects(Defect::kTitleKeyBySize, [&] {
        const std::vector<EntryFact> facts = TitlesOf(game);
        return facts.size() == 2 && facts[0].crc != facts[1].crc;
    });
}

constexpr Scenario kScenarios[] = {
    {341, "the expected address leaked", AddressLeaked},
    {342, "the hidden reference used indirectly", HiddenReference},
    {343, "the hidden hash used as the answer", HiddenHash},
    {344, "a wrong unique match accepted", WrongUnique},
    {345, "an incomplete set accepted", IncompleteSet},
    {346, "a cheat's false positive", CheatFalsePositive},
    {347, "letters of another region accepted", OthersLetters},
    {348, "a missing page ignored", MissingPage},
    {349, "an unknown texture called known", UnknownTexture},
    {350, "a wrong first render pass", OtherFirstPass},
    {351, "an LZCNT of an unknown shape accepted", UnknownLzcnt},
    {352, "a misleading structural reference", OffsetsDecide},
    {353, "a diagnosis above the limit cut in silence", SilentCut},
    {354, "the last places removed", LastPlaces},
    {355, "a hash removed", HashRemoved},
    {356, "a relation removed", RelationRemoved},
    {357, "a validator removed", ValidatorRemoved},
    {358, "an old diagnosis mixed with the last attempt", AttemptsMixed},
    {359, "a report lost behind the first 256 KiB", After256KiB},
    {360, "a letter cut in two", LetterCut},
    {361, "a preview unlike what is sent", OtherRequest},
    {364, "a personal path told", PathTold},
    {366, "an altered report that permits a build", ReportTrusted},
    {367, "an incomplete diagnosis called complete", PartIsWhole},
    {368, "the original file changed", OriginalChanged},
    {369, "a patch made during the diagnosis", PatchedWhileLooking},
    {370, "the short report of 60 KiB again", ShortReport},
    {461, "a fixed reserve of 5 KiB", Reserve5KiB},
    {462, "a fixed reserve of 16 KiB", Reserve16KiB},
    {463, "a diagnosis cut although it fits", CutNeedlessly},
    {464, "a hidden reference through kept searches", HiddenThroughCache},
    {465, "a wrong match validated", WrongRelationValidated},
    {469, "the first form's pass for the Japanese one", FirstFormPass},
    {480, "facts reused under the wrong key", ReusedByTheWrongKey},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, discovery and preservation, counterproofs", argc, argv); }
