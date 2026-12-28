// Every rule about long logs in a report against the defect it is there for: it holds, it fails with the defect and it holds
// again without it. The defects are in bugreports04_logs_defects/. The service's, 431 to 434, 436, 437 and 439, are in
// server/13-sentinels-bug-reports/test/extended_logs_counterproofs.test.js.
#include "bugreports04_map_lab.h"

#include "announced.h"
#include "bugreports04_logs_defects/defects.h"
#include "long_logs.h"
#include "report_service.h"

#include "incident_client.h"
#include "json_lite.h"

using namespace maps;
using defects::Defect;

namespace {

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

const std::string& Block() {
    static const std::string block = BlockOf(Attempt(WholeGame()), 1, 200 * kKiB);
    return block;
}
std::string Log(const IncidentPackage& package) { return package.Value("log_text"); }

void DiagnosisOf60KiB() {
    Files game = WholeGame();
    for (int i = 0; i < 400; ++i) {
        game["sce_sys/trophy/" + std::string(30, 't') + std::to_string(1000 + i) + ".trp"] = "a trophy";
    }
    Detects(Defect::kDiagnosisOf60KiB, [&] {
        const std::string report = Joined(Diagnose(game).lines);
        return report.size() > 60 * kKiB && !Has(report, "lines of this map did not fit the report");
    });
}
void LogOf64KiB() {
    const std::string text = LinesOf(300 * kKiB);
    Detects(Defect::kLogOf64KiB, [&] { return Log(ReportOfLog(text)) == text; });
}
void KeepsBlock(Defect defect, size_t after) {
    Detects(defect, [&] { return Has(Log(LogFile().Fill(kMiB).Add(Block()).Fill(after).Report()), Block()); });
}
void WindowOf256KiB() { KeepsBlock(Defect::kWindowOf256KiB, 2 * kMiB); }
void OnlyLast4MiB() { KeepsBlock(Defect::kOnlyLast4MiB, 5 * kMiB); }

void CutCharacter() {
    const std::string text = LinesOf(900 * kKiB) + "\xE5\x8D\x81\xE4\xB8\x89\n";
    Detects(Defect::kCutCharacter, [&] { return IsUtf8(Log(ReportOfLog(text))); });
}
void CutHash() {
    Detects(Defect::kCutHash, [] { return HashesIn(Log(ReportOfLog(Block()))) == HashesIn(Block()); });
}
size_t LinesWith(std::string_view text, std::string_view part) {
    size_t lines = 0;
    for (size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, text.find('\n', at + 1))) {
        ++lines;
    }
    return lines;
}
void CutRelation() {
    REQUIRE(LinesWith(Block(), "; hangs on ") > 100);
    Detects(Defect::kCutRelation, [] { return LinesWith(Log(ReportOfLog(Block())), "; hangs on ") == LinesWith(Block(), "; hangs on "); });
}
void LosePlaces() {
    REQUIRE(LinesWith(Block(), "\n  point Cheats") > 0);
    Detects(Defect::kLosePlaces, [] { return LinesWith(Log(ReportOfLog(Block())), "\n  point ") == LinesWith(Block(), "\n  point "); });
}

ServiceConfig Using(const ReportService& service) {
    ServiceConfig config;
    config.endpoint = ResolveEndpoint("https://reports.example", "");
    config.post = service.Transport();
    return config;
}
std::string LogReceived(const ReportService& service) {
    const std::vector<ReportService::Call> calls = service.Calls();
    const std::optional<json::Value> body = calls.empty() ? std::nullopt : json::Parse(calls.back().body);
    return body ? body->StringOr("log_text") : std::string();
}
void CutInJson() {
    const std::string text = LinesOf(500 * kKiB);
    const IncidentPackage package = ReportOfLog(text);
    Detects(Defect::kCutInJson, [&] {
        const ReportService service;
        return FileReport(Using(service), package).outcome == ReportOutcome::kSent && LogReceived(service) == text;
    });
}
void OtherPreview() {
    const IncidentPackage package = ReportOfLog(LinesOf(500 * kKiB));
    Detects(Defect::kOtherPreview, [&] {
        const ReportService service;
        FileReport(Using(service), package);
        return Has(IncidentPreviewText(package), LogReceived(service));
    });
}
void ReplyOf256KiB() {
    const IncidentPackage package = ReportOfLog(LinesOf(500 * kKiB));
    Detects(Defect::kReplyOf256KiB, [&] {
        const ReportService service;
        const ServiceConfig config = Using(service);
        const SentReportRead read = FetchSentReport(config, TrackedReportOf(package, FileReport(config, package)));
        return read.reached && read.package && Log(*read.package) == Log(package);
    });
}
void PathTold() {
    const std::string text = LinesOf(900 * kKiB, "from C:\\Users\\ana.silva\\Games on DESKTOP-ANA7");
    Detects(Defect::kTellPath, [&] {
        const std::string preview = IncidentPreviewText(ReportOfLog(text));
        return !Has(preview, "ana.silva") && !Has(preview, "DESKTOP-ANA7");
    });
}
void SuccessWhenRefused() {
    const IncidentPackage package = ReportOfLog(LinesOf(500 * kKiB));
    Detects(Defect::kSuccessWhenRefused, [&] {
        ReportService service;
        service.Take(64 * kKiB, 192 * kKiB);
        const ReportReceipt receipt = FileReport(Using(service), package);
        return receipt.outcome == ReportOutcome::kTooLarge && receipt.ticket.empty() && service.Count() == 1;
    });
}

constexpr Scenario kScenarios[] = {
    {421, "a diagnosis of at most 60 KiB", DiagnosisOf60KiB},
    {422, "a log of at most 64 KiB", LogOf64KiB},
    {423, "a reply of at most 256 KiB", ReplyOf256KiB},
    {424, "only the last 256 KiB looked at", WindowOf256KiB},
    {425, "a diagnosis before the last 4 MiB lost", OnlyLast4MiB},
    {426, "a character cut in two", CutCharacter},
    {427, "a hash cut", CutHash},
    {428, "a relation cut", CutRelation},
    {429, "the features' places left out", LosePlaces},
    {430, "a log cut while it becomes JSON", CutInJson},
    {435, "a preview unlike what is sent", OtherPreview},
    {438, "a personal path told", PathTold},
    {440, "success told after a refusal", SuccessWhenRefused},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, extended logs, counterproofs", argc, argv); }
