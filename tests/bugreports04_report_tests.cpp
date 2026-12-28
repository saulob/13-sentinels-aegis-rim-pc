// The build map from a refused installation to the report a player reads, saves or sends: whole, told apart from the
// attempts before it, and without anything of this PC. The pages are drawn without a window; the service is a stand-in.
// Scenarios 246 to 249, the service's half, are in server/13-sentinels-bug-reports/test/build_map.test.js.
#include "bugreports04_map_lab.h"

#include "announced.h"
#include "long_logs.h"

#include "diagnosis_pages.h"
#include "incident_client.h"
#include "json_lite.h"
#include "log_scrubber.h"

using namespace maps;

namespace {

constexpr char kFailed[] = "Launcher: game install failed: a test\n", kSent[] = "13S-ABCDEF";

size_t Count(std::string_view text, std::string_view part) {
    size_t count = 0;
    for (size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, at + part.size())) {
        ++count;
    }
    return count;
}

const InstallResult& Refusal() {
    static const InstallResult result = Attempt(WholeGame());
    return result;
}
const InstallResult& OtherRefusal() {
    static const InstallResult result = Attempt(WithEboot(LabGame(LabBuild(kUsa100)), LabEboot(LabBuild(kUsa100), kCodeByte)));
    return result;
}
// What the launcher's log gets of an attempt.
std::string Logged(const InstallResult& result, size_t attempt) { return Joined(AttemptLogLines(result, attempt)) + kFailed; }
std::string Filler(size_t bytes) {
    std::string text;
    while (text.size() < bytes) {
        text += "Launcher: line " + std::to_string(text.size()) + " of something else\n";
    }
    return text;
}
IncidentPackage FromLog(const std::string& text) {
    const TempFolder folder;
    GameLog log;
    log.path = folder.path() / kRunningLog;
    log.name = kRunningLog;
    log.bytes = text.size();
    Write(log.path, text);
    std::optional<IncidentPackage> package = BuildIncidentPackage("The game could not be installed", log, Installed(), Private());
    REQUIRE(package);
    return std::move(*package);
}

void CompleteBlock() {
    const AttemptReport attempt = AttemptOf(Refusal());
    const IncidentPackage package = PackageOf(attempt);
    CHECK(Has(package.Value("log_text"), Joined(Refusal().diagnostics)) && package.Value("log_clipped") == "no");
    for (const std::string& line : MapIn(Refusal().diagnostics)) {
        CHECK(Has(package.Value("log_text"), line + "\n"));
    }
}
void Version() {
    const LineList map = MapIn(Refusal().diagnostics);
    CHECK(map.front().starts_with(std::string(kBuildMapBegin) + std::to_string(kBuildMapSchema) + ", port ") && map.front().ends_with(":"));
    for (size_t i = 1; i < map.size(); ++i) { // the rest reads as "  name ...: value"
        CHECK(map[i].starts_with("  ") && map[i][2] != ' ' && Has(map[i], ":"));
    }
}
void BeginAndEnd() {
    const std::string text = Joined(Refusal().diagnostics);
    CHECK(Count(text, kDiagnosticsBegin) == 1 && Count(text, kDiagnosticsEnd) == 1 && Count(text, kBuildMapBegin) == 1);
    CHECK(text.starts_with(kDiagnosticsBegin) && text.ends_with(std::string(kDiagnosticsEnd) + "\n"));
}
void SeveralAttempts() {
    const std::string first = Logged(OtherRefusal(), 1), second = Logged(Refusal(), 2);
    CHECK(first.starts_with("Installation attempt 1 of this session was refused: ") && second.starts_with("Installation attempt 2 of this session was refused: "));
    const std::string text = FromLog(Filler(100) + first + second).Value("log_text");
    CHECK(Has(text, second) && Count(text, kDiagnosticsEnd) >= 1);
    CHECK(text.rfind("Installation attempt ") == text.find("Installation attempt 2 "));
    CHECK(AttemptLogLines(InstallResult{}, 3).empty());
}

const Files& LargeGame() {
    static const Files game = [] {
        Files files = WholeGame();
        for (int i = 0; i < 60; ++i) {
            files["ROBO_EXTRA" + std::to_string(i) + "_KO.CPK"] = EditionArchive("ROBO_PATCH2_KO.CPK");
        }
        for (int i = 0; i < 400; ++i) {
            files["sce_sys/trophy/trophy" + std::to_string(i) + ".trp"] = "a trophy";
        }
        return files;
    }();
    return game;
}
void LargeDiagnosis() {
    const std::vector<std::string> report = Diagnose(LargeGame()).lines;
    CHECK(Joined(report).size() <= kMostLogBytes && FeatureCount(MapIn(report)) == kFeatures && !After(MapIn(report), "  result: ").empty());
    const std::string sfo = AsiaSfo();
    const MemorySource source(WholeGame());
    const LineList whole = MapOf(source, sfo);
    CHECK(After(whole, "  evidence: ") == "complete");
    const size_t room = Joined(whole).size() - 3000;
    const LineList cut = MapOf(source, sfo, Labs(), LabReferences(), room);
    const auto single = [](const std::string& line) {
        return line.starts_with("  point ") || line.starts_with("  lzcnt") || (line.starts_with("  title file ") && Has(line, " / "));
    };
    size_t kept = 0;
    for (const std::string& line : cut) {
        kept += single(line);
        CHECK(std::find(whole.begin(), whole.end(), line) != whole.end() || line.starts_with("  unavailable: ") || line == "  evidence: incomplete");
    }
    const size_t places = size_t(std::count_if(whole.begin(), whole.end(), single));
    CHECK(Joined(cut).size() <= room && kept < places && After(cut, "  evidence: ") == "incomplete" && FeatureCount(cut) == kFeatures);
    CHECK(HasLine(cut, "  unavailable: " + std::to_string(places - kept) + " lines of this map did not fit the report"));
}
void NearLimit() {
    const std::string block = Logged(Refusal(), 1);
    REQUIRE(block.size() + 200 < kMostLogBytes);
    std::string text = Filler(kMostLogBytes - block.size() - 100) + block;
    text = std::string(kMostLogBytes - text.size() - 1, 'x') + "\n" + text;
    CHECK(text.size() == kMostLogBytes);
    const IncidentPackage exact = FromLog(text), over = FromLog("one line more\n" + text);
    CHECK(exact.Value("log_text") == text && exact.Value("log_clipped") == "no");
    CHECK(over.Value("log_clipped") == "yes" && over.Value("log_text").size() <= kMostLogBytes && Has(over.Value("log_text"), block));
}
void AboveLimit() {
    const std::string block = Logged(Refusal(), 1), whole = Filler(5000) + block + Filler(700 * 1024);
    const IncidentPackage package = FromLog(whole);
    const std::string& text = package.Value("log_text");
    CHECK(text.size() <= kMostLogBytes && package.Value("log_clipped") == "yes" && Has(text, block));
    CHECK(AccountsFor(text, whole));
}
void LastCompleteKept() {
    const std::string first = Logged(OtherRefusal(), 1), second = Logged(Refusal(), 2);
    const std::string half = second.substr(0, second.find(kBuildMapBegin)); // the launcher ended while it wrote
    const std::string text = FromLog(first + second + Filler(700 * 1024)).Value("log_text");
    CHECK(Has(text, second) && !Has(text, "Installation attempt 1 ") && Count(text, kDiagnosticsEnd) == 1);
    const std::string stopped = FromLog(first + second + Filler(700 * 1024) + half).Value("log_text");
    CHECK(Has(stopped, second) && stopped.ends_with(half) && Has(stopped, "Installation reports without an end: 1."));
    // The game that started afterwards has its lines too.
    const std::string game = "Launcher: closed, starting the game\n" + Filler(700 * 1024);
    const std::string played = FromLog(second + game).Value("log_text");
    CHECK(Has(played, second) && Has(played, "Launcher: closed, starting the game\n") && game.ends_with(LastBytes(played, 100 * 1024)));
}
void Privacy() {
    const std::string text = Joined(Refusal().diagnostics);
    CHECK(ScrubText(text, Private()) == text);
    const Port port;
    const InstallResult named = LabInstall(port, kFolder, port.Source("games of ana.silva", Overlay(WholeGame(), {{"ana.silva.txt", "dear diary"}})), kBase);
    const std::string preview = IncidentPreviewText(PackageOf(AttemptOf(named))), log = Joined(AttemptLogLines(named, 1));
    for (const std::string& name : {std::string("ana.silva"), std::string("dear diary"), Utf8(port.temp()), Utf8(port.temp().filename())}) {
        CHECK(!Has(preview, name) && !Has(log, name));
    }
    CHECK(MapIn(named.diagnostics) == MapIn(Refusal().diagnostics));
}
void Hashes() {
    const std::set<std::string> found = HashesIn(Joined(Refusal().diagnostics));
    const IncidentPackage package = PackageOf(AttemptOf(Refusal()));
    CHECK(found.contains(Sha256(WholeGame().at("eboot.bin"))) && found.contains(Canonical(WholeGame().at("eboot.bin"))));
    CHECK(HashesIn(IncidentPreviewText(package)) == found && HashesIn(IncidentRequestJson(package)) == found);
}
std::vector<std::string> OffsetsIn(const std::string& text) {
    std::vector<std::string> offsets;
    for (size_t at = text.find("0x"); at != std::string::npos; at = text.find("0x", at + 2)) {
        const size_t end = text.find_first_not_of("0123456789abcdef", at + 2);
        const char sign = at ? text[at - 1] : ' ';
        offsets.push_back((sign == '-' || sign == '+' ? std::string(1, sign) : std::string()) + text.substr(at, end - at));
    }
    return offsets;
}
void Offsets() {
    const std::vector<std::string> offsets = OffsetsIn(Joined(Refusal().diagnostics));
    CHECK(offsets.size() > 500 && OffsetsIn(PackageOf(AttemptOf(Refusal())).Value("log_text")) == offsets);
    CHECK(OffsetsIn(FromLog(Logged(Refusal(), 1)).Value("log_text")) == offsets);
}
void Previewed() {
    Pages pages;
    const std::string preview = IncidentPreviewText(*pages.Refuse(Refusal())), map = Joined(MapIn(Refusal().diagnostics));
    CHECK(Has(preview, map));
    pages.Press("View diagnostics");
    CHECK(Has(pages.text(), map));
}
void Saved() {
    Pages pages;
    const std::string preview = IncidentPreviewText(*pages.Refuse(Refusal()));
    pages.Press("Save report");
    CHECK(pages.Saved() == std::vector<std::string>{preview} && Has(preview, "\n  feature 41 ") && Has(preview, "\n  result: not supported"));
}
void Opened() {
    Pages pages;
    const std::string preview = IncidentPreviewText(*pages.Refuse(Refusal()));
    pages.Press("Open Bug Report");
    CHECK(pages.OnBugReport() && Has(pages.text(), "(x) Use this report"));
    pages.PressInRow("Preview", "Open preview");
    CHECK(Has(pages.text(), preview));
}

// The service's place: it keeps what it is sent.
struct StandIn {
    std::vector<std::string> bodies;
    ServiceConfig Config() {
        ServiceConfig config;
        config.endpoint = ResolveEndpoint("https://reports.example", "");
        config.post = [this](const std::string&, const std::string& body, const HttpLimits&) {
            bodies.push_back(body);
            return HttpReply{HttpFailure::kNone, 201, std::string(R"({"ticket":")") + kSent + R"(","receipt":")" + std::string(64, 'b') + R"("})"};
        };
        return config;
    }
};
void SentToStandIn() {
    StandIn service;
    const IncidentPackage package = PackageOf(AttemptOf(Refusal()));
    const ReportReceipt receipt = FileReport(service.Config(), package);
    CHECK(receipt.outcome == ReportOutcome::kSent && receipt.ticket == kSent && service.bodies.size() == 1);
    const std::optional<json::Value> body = json::Parse(service.bodies.front());
    REQUIRE(body);
    const std::string log = body->StringOr("log_text");
    CHECK(log == package.Value("log_text") && Has(log, Joined(MapIn(Refusal().diagnostics))) && service.bodies.front().size() <= kMostRequestBytes);
}
void NothingSent() {
    Pages pages;
    const auto silent = [&] {
        return !pages.Asking() && !Has(pages.text(), "Sending") && pages.log == std::vector<std::string>{std::string("Bug report: service ") + kService};
    };
    pages.Refuse(OtherRefusal());
    CHECK(silent());
    pages.Refuse(Refusal());
    CHECK(silent());
    for (const char* button : {"View diagnostics", "Save report", "Open Bug Report"}) {
        pages.Press(button);
        CHECK(silent());
    }
}

constexpr Scenario kScenarios[] = {
    {231, "the whole block", CompleteBlock},
    {232, "the version of the format", Version},
    {233, "where it begins and ends", BeginAndEnd},
    {234, "several attempts in one session", SeveralAttempts},
    {235, "a large diagnosis", LargeDiagnosis},
    {236, "a log that just fits", NearLimit},
    {237, "a log that does not fit", AboveLimit},
    {238, "the last complete diagnosis is kept", LastCompleteKept},
    {239, "nothing of this PC", Privacy},
    {240, "the hashes are kept", Hashes},
    {241, "the offsets are kept", Offsets},
    {242, "the preview", Previewed},
    {243, "Save report", Saved},
    {244, "Open Bug Report", Opened},
    {245, "sent to a stand-in", SentToStandIn},
    {250, "nothing is sent by itself", NothingSent},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, build map reports", argc, argv); }
