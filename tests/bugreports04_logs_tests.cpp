// Reports of long logs: 512 KiB sent and read back whole, a diagnosis kept wherever it is in a log of any size, and what is
// left out counted. Everything is made up; the service is inside the test and no page is shown. The service's own half,
// scenarios 403 to 406, 409 and 411 to 418, is in server/13-sentinels-bug-reports/test/extended_logs.test.js.
#include "bugreports04_map_lab.h"

#include "announced.h"
#include "long_logs.h"
#include "report_service.h"

#include "incident_client.h"
#include "json_lite.h"
#include "report_history.h"

using namespace maps;

namespace {

constexpr size_t kMost = kMostLogBytes;
constexpr char kSubmit[] = "/v1/reports", kRead[] = "/v1/reports/read";

const InstallResult& Refusal() {
    static const InstallResult result = Attempt(WholeGame());
    return result;
}
const std::string& Log(const IncidentPackage& package) { return package.Value("log_text"); }
bool Shortened(const IncidentPackage& package) { return package.Value("log_clipped") == "yes"; }

ServiceConfig Using(const ReportService& service) {
    ServiceConfig config;
    config.endpoint = ResolveEndpoint("https://reports.example", "");
    config.post = service.Transport();
    return config;
}
TrackedReport Sent(const ServiceConfig& config, const IncidentPackage& package) {
    const ReportReceipt receipt = FileReport(config, package);
    CHECK(receipt.outcome == ReportOutcome::kSent);
    return TrackedReportOf(package, receipt);
}
// Sent, and asked for again, as My Reports does it.
bool ComesBack(const IncidentPackage& package, size_t most_log_bytes = kMost) {
    ReportService service;
    service.Take(most_log_bytes, kMostRequestBytes);
    const ServiceConfig config = Using(service);
    const SentReportRead read = FetchSentReport(config, Sent(config, package));
    return read.reached && read.package && IncidentPreviewText(*read.package) == IncidentPreviewText(package);
}

// ---------------------------------------------------------------- sizes ---

void Fits(size_t bytes) {
    const std::string text = LinesOf(bytes);
    CHECK(text.size() == bytes);
    const IncidentPackage package = ReportOfLog(text);
    CHECK(Log(package) == text && !Shortened(package) && package.whole_diagnosis.empty());
    CHECK(ComesBack(package));
}
void Small() { Fits(2000); }
void Of64KiB() { Fits(64 * kKiB); }
void Of128KiB() { Fits(128 * kKiB); }
void Of256KiB() { Fits(256 * kKiB); }
void Of511KiB() { Fits(511 * kKiB); }
void OneByteLess() { Fits(kMost - 1); }
void ExactlyTheLimit() {
    CHECK(kMost == 524288 && kLogTailBytes == 4194304);
    Fits(kMost);
}

void DoesNotFit(size_t bytes) {
    const std::string text = LinesOf(bytes);
    const IncidentPackage package = ReportOfLog(text);
    CHECK(Shortened(package) && Log(package).size() <= kMost && Log(package).size() > kMost - 64 * kKiB);
    CHECK(Log(package).starts_with(kShortened) && AccountsFor(Log(package), text));
    CHECK(Has(Log(package), "\nline 0 ") && text.ends_with(LastBytes(Log(package), 300 * kKiB)));
    CHECK(ComesBack(package));
}
void OneByteMore() { DoesNotFit(kMost + 1); }
void Of1MiB() { DoesNotFit(kMiB); }
void Of4MiB() { DoesNotFit(4 * kMiB); }
void Of10MiB() { DoesNotFit(10 * kMiB); }

void Of100MiB() {
    const std::string block = BlockOf(Refusal(), 1), end = LinesOf(5000, "of the very end");
    LogFile log;
    log.Add("Launcher: the first line\n").Fill(30 * kMiB).Add(block).Fill(70 * kMiB).Add(end);
    log.path();
    const size_t before = MostMemoryUsed();
    const IncidentPackage package = log.Report();
    const size_t used = MostMemoryUsed() - before;
    std::printf("  %zu KiB more memory at the most\n", used / kKiB);
    CHECK(used < 48 * kMiB);
    CHECK(Shortened(package) && Log(package).size() <= kMost);
    CHECK(Has(Log(package), block) && Has(Log(package), "Launcher: the first line\n") && Log(package).ends_with(end));
}

// ---------------------------------------------------------------- the diagnosis ---

void AtTheStart() {
    const std::string block = BlockOf(Refusal(), 1);
    const IncidentPackage package = LogFile().Add(block).Fill(6 * kMiB).Report();
    CHECK(Has(Log(package), block) && Shortened(package) && Log(package).size() <= kMost);
}
// The last attempt's, with none of the lines of the others.
void InTheMiddle() {
    const std::string first = BlockOf(Refusal(), 1), second = BlockOf(Refusal(), 2);
    const IncidentPackage package = LogFile().Fill(kMiB).Add(first).Fill(2 * kMiB).Add(second).Fill(5 * kMiB).Report();
    CHECK(Has(Log(package), second) && !Has(Log(package), "Installation attempt 1 "));
    CHECK(Has(Log(package), "Installation reports in the log: 2.") && Log(package).size() <= kMost);
    // One attempt's lines that fit only in part stay out as a whole.
    const std::string half = BlockOf(Refusal(), 1, 300 * kKiB), last = BlockOf(Refusal(), 2, 300 * kKiB);
    const std::string text = Log(ReportOfLog(LinesOf(100 * kKiB) + half + last));
    size_t ends = 0;
    for (size_t at = text.find(kDiagnosticsEnd); at != std::string::npos; at = text.find(kDiagnosticsEnd, at + 1)) {
        ++ends;
    }
    CHECK(Has(text, last) && !Has(text, "Installation attempt 1 ") && ends == 1);
}

void WholeDiagnosis(size_t bytes) {
    const std::string block = BlockOf(Refusal(), 1, bytes);
    REQUIRE(block.size() + 200 > bytes && block.size() < bytes + 40 * kKiB);
    for (const bool played : {false, true}) {
        LogFile log;
        log.Add("Launcher: the first line\n").Fill(kMiB).Add(block);
        if (played) {
            log.Add("Launcher: closed, starting the game\nMods: in use: made-up 1.0\n");
        }
        const IncidentPackage package = log.Fill(2 * kMiB).Report();
        CHECK(Has(Log(package), block) && Log(package).size() <= kMost && Shortened(package) && package.whole_diagnosis.empty());
        CHECK(HashesIn(Log(package)) == HashesIn(block) && Has(Log(package), "\n  evidence: "));
        CHECK(!played || Has(Log(package), "Launcher: closed, starting the game\nMods: in use: made-up 1.0\n"));
        for (const char* cheat : {"Infinite Health", "One Hit Kill"}) {
            CHECK(Has(Log(package), std::string("Cheat ") + cheat) == Has(block, std::string("Cheat ") + cheat));
        }
        CHECK(ComesBack(package));
    }
}
void Diagnosis100() { WholeDiagnosis(100 * kKiB); }
void Diagnosis300() { WholeDiagnosis(300 * kKiB); }
void DiagnosisNearLimit() {
    WholeDiagnosis(490 * kKiB);
    const std::string block = BlockOf(Refusal(), 1, kMost - 10);
    const IncidentPackage alone = ReportOfLog(block);
    CHECK(Log(alone) == block && !Shortened(alone));
}

// A diagnosis no report can hold: said so, never called complete, and whole in the copy on this PC.
void DiagnosisAboveLimit() {
    std::string block = BlockOf(Refusal(), 1, 700 * kKiB);
    const size_t evidence = block.find("\n  evidence: ") + 1;
    block.replace(evidence, block.find('\n', evidence) - evidence, "  evidence: complete");
    AttemptReport attempt = AttemptOf(Refusal());
    attempt.text = block;
    for (const IncidentPackage& package : {LogFile().Fill(kMiB).Add(block).Fill(kMiB).Report(), PackageOf(attempt)}) {
        const std::string& text = Log(package);
        CHECK(text.size() <= kMost && text.size() > 300 * kKiB && Shortened(package));
        CHECK(Has(text, "INCOMPLETE") && Has(text, " bytes of this installation report do not fit here"));
        CHECK(!Has(text, "  evidence: complete\n") && Has(text, "\n  evidence: incomplete\n") && Has(text, kDiagnosticsBegin) && Has(text, kDiagnosticsEnd));
        CHECK(Has(text, "Installation attempt 1 ") && Has(text, kWhyRefused) && package.whole_diagnosis == block);
        CHECK(!Has(IncidentRequestJson(package), "place 4500:") && Has(block, "place 4500:"));
        const TempFolder folder;
        const std::string saved = ReadWhole(SaveIncidentReport(package, folder.path() / "reports"));
        CHECK(saved.starts_with(IncidentPreviewText(package)) && saved.ends_with(block));
    }
    // A game was played after it: both are told, and the report still says that the diagnosis is cut.
    const std::string played = Log(LogFile().Add(block).Add("Launcher: closed, starting the game\n").Fill(2 * kMiB).Report());
    CHECK(Has(played, "is INCOMPLETE below.\n") && Has(played, kDiagnosticsBegin) && Has(played, "Launcher: closed, starting the game\n") && played.size() <= kMost);
    CHECK(!Has(played, "  evidence: complete\n"));
}

// ---------------------------------------------------------------- characters ---

void InLanguage(std::string_view words) {
    const std::string text = LinesOf(900 * kKiB, words);
    const IncidentPackage package = ReportOfLog(text);
    CHECK(Shortened(package) && Log(package).size() <= kMost && IsUtf8(Log(package)) && AccountsFor(Log(package), text));
    CHECK(ComesBack(package));
    const std::string fits = LinesOf(400 * kKiB, words);
    CHECK(Log(ReportOfLog(fits)) == fits);
}
void Chinese() { InLanguage("\xE5\x8D\x81\xE4\xB8\x89\xE6\x9C\xBA\xE5\x85\xB5\xE9\x98\xB2\xE5\x8D\xAB\xE5\x9C\x88\xEF\xBC\x9A\xE6\x97\xA0\xE6\xB3\x95\xE5\xAE\x89\xE8\xA3\x85"); }
void Japanese() { InLanguage("\xE5\x8D\x81\xE4\xB8\x89\xE6\xA9\x9F\xE5\x85\xB5\xE9\x98\xB2\xE8\xA1\x9B\xE5\x9C\x8F\xE3\x81\xAE\xE3\x82\xA4\xE3\x83\xB3\xE3\x82\xB9\xE3\x83\x88\xE3\x83\xBC\xE3\x83\xAB"); }
void Korean() { InLanguage("13\xEA\xB8\xB0\xEB\xB3\x91 \xEB\xB0\xA9\xEC\x9C\x84\xEA\xB6\x8C \xEC\x84\xA4\xEC\xB9\x98 \xEC\x8B\xA4\xED\x8C\xA8"); }
void Portuguese() { InLanguage("n\xC3\xA3o foi poss\xC3\xADvel concluir a instala\xC3\xA7\xC3\xA3o \xC3\xA0s tr\xC3\xAAs"); }

void CharactersAtTheLimit() {
    for (const std::string_view character : {"\xC3\xA3", "\xE2\x82\xAC", "\xF0\x9F\x8E\xAE"}) {
        for (size_t shift = 0; shift < 4; ++shift) {
            std::string line(shift, 'a');
            while (line.size() < 600 * kKiB) {
                line += character;
            }
            for (const std::string& text : {line, line + "\n", LinesOf(3000) + line + "\n" + LinesOf(3000), line + line + line + line + line + line + line + line}) {
                const IncidentPackage package = ReportOfLog(text);
                CHECK(IsUtf8(Log(package)) && Log(package).size() <= kMost && Shortened(package) && Has(Log(package), character));
            }
        }
        std::string exact = LinesOf(1000);
        while (exact.size() + character.size() < kMost) {
            exact += character;
        }
        exact += std::string(kMost - exact.size() - 1, 'a') + "\n";
        CHECK(exact.size() == kMost && Log(ReportOfLog(exact)) == exact);
        const std::string few = std::string(character) + std::string(character) + std::string(character);
        for (size_t most = 0; most <= few.size(); ++most) {
            CHECK(IsUtf8(LastBytes(few, most)) && LastBytes(few, most).size() == most / character.size() * character.size());
        }
    }
}

// ---------------------------------------------------------------- the transfer ---

void InJson(std::string_view unit, size_t escaped) {
    std::string text;
    while (text.size() + unit.size() <= kMost) {
        text += unit;
    }
    const IncidentPackage package = WithLog(ReportOfLog("a line\n"), text);
    const std::string body = IncidentRequestJson(package);
    CHECK(body.size() > text.size() / unit.size() * escaped && body.size() <= kMostRequestBytes);
    const std::optional<json::Value> parsed = json::Parse(body);
    CHECK(parsed && parsed->StringOr("log_text") == text && ComesBack(package));
}
void Quotes() { InJson("\"", 2); }
void Backslashes() { InJson("\\", 2); }
void LineBreaks() { InJson("a\n", 3); }

void BodyNearLimit() {
    const IncidentPackage small = ReportOfLog("a line\n");
    const size_t rest = IncidentRequestJson(WithLog(small, "")).size();
    ReportService service;
    service.Take(SIZE_MAX, kMostRequestBytes);
    CHECK(kMostRequestBytes == 4194304);
    const IncidentPackage largest = WithLog(small, std::string(kMostRequestBytes - rest, 'a'));
    CHECK(IncidentRequestJson(largest).size() == kMostRequestBytes);
    CHECK(FileReport(Using(service), largest).outcome == ReportOutcome::kSent && service.Count(kSubmit) == 1);
}
void BodyAboveLimit() {
    const IncidentPackage small = ReportOfLog("a line\n");
    const size_t rest = IncidentRequestJson(WithLog(small, "")).size();
    ReportService service;
    service.Take(SIZE_MAX, SIZE_MAX);
    const ReportReceipt receipt = FileReport(Using(service), WithLog(small, std::string(kMostRequestBytes - rest + 1, 'a')));
    CHECK(receipt.outcome == ReportOutcome::kTooLarge && receipt.ticket.empty() && receipt.credential.empty() && service.Count() == 0);
}

std::string Chunked(std::string_view body, size_t chunk) {
    std::string raw = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
    for (; !body.empty(); body.remove_prefix(std::min(chunk, body.size()))) {
        char size[16];
        std::snprintf(size, sizeof(size), "%zx\r\n", std::min(chunk, body.size()));
        raw.append(size).append(body.substr(0, chunk)).append("\r\n");
    }
    return raw + "0\r\n\r\n";
}
// Received in both forms HTTP has, and never taken for whole before it is.
void Received(size_t bytes) {
    const std::string body = LinesOf(bytes);
    for (const std::string& raw : {"HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(bytes) + "\r\n\r\n" + body, Chunked(body, 16000)}) {
        HttpReply reply;
        bool framed = false;
        CHECK(ParseHttpResponse(raw, reply, &framed) && framed && reply.status == 200 && reply.body == body);
        for (const size_t part : {raw.size() / 3, raw.size() / 2, raw.size() - 1}) {
            CHECK(!ParseHttpResponse(raw.substr(0, part), reply, &framed) || !framed);
        }
    }
}
void LargeReply() {
    Received(300 * kKiB);
    const IncidentPackage package = WithLog(ReportOfLog("a line\n"), LinesOf(300 * kKiB));
    CHECK(IncidentRequestJson(package).size() > 256 * kKiB && ComesBack(package));
}
void ReplyWithinLimit() {
    Received(4 * kMiB);
    CHECK(kReadLimits.most_reply_bytes == 4 * kMiB);
    CHECK(ComesBack(WithLog(ReportOfLog("a line\n"), std::string(3 * kMiB, 'a')), SIZE_MAX));
}

// ---------------------------------------------------------------- the pages ---

const InstallResult& LargeRefusal() {
    static const InstallResult result = WithPlaces(Refusal(), 480 * kKiB);
    return result;
}
struct World {
    World() : pages(kService, service.Transport()) {}
    // The Bug Report page with the large report chosen.
    void Refuse() {
        CHECK(pages.Refuse(LargeRefusal()) == nullptr); // made on a thread, not while the page waits
        CHECK(pages.Until("View diagnostics"));
        pages.Press("Open Bug Report");
        CHECK(pages.OnBugReport());
    }
    void Preview() {
        pages.PressInRow("Preview", "Open preview");
        CHECK(pages.Until("Close preview"));
    }
    void Send() {
        pages.PressInRow("Send report", "Send report");
        CHECK(pages.Asking());
        pages.PressInPopup("Send report");
    }
    std::string Body() const {
        for (const ReportService::Call& call : service.Calls()) {
            if (call.path == kSubmit) {
                return call.body;
            }
        }
        return {};
    }

    ReportService service;
    Pages pages;
};
std::string Expected() { return IncidentPreviewText(PackageOf(AttemptOf(LargeRefusal()))); }
std::string PreviewOf(const std::string& body) {
    const std::optional<json::Value> sent = json::Parse(body);
    return sent ? IncidentPreviewText(SentReportOf(*sent)) : std::string();
}

void WholePreview() {
    CHECK(Expected().size() > 470 * kKiB);
    World world;
    world.Refuse();
    world.Preview();
    CHECK(Has(WithoutSpaces(world.pages.text()), WithoutSpaces(Expected())));
}
void WholeSending() {
    World world;
    world.Refuse();
    world.Preview();
    world.Send();
    CHECK(world.pages.Until("Report sent successfully"));
    CHECK(world.service.Count(kSubmit) == 1 && PreviewOf(world.Body()) == Expected());
}
void InMyReports() {
    World world;
    world.Refuse();
    world.Preview();
    world.Send();
    CHECK(world.pages.Until("Report sent successfully") && world.pages.Until("13S-NEWAAA"));
    world.service.Set("13S-NEWAAA", kAwaitingPlayerTest, "Please try 0.2.0.");
    const StatusCheck check = FetchReportStatuses(Using(world.service), {[] {
        TrackedReport report;
        report.ticket = "13S-NEWAAA";
        report.receipt = std::string(64, 'd');
        return report;
    }()});
    CHECK(check.reached && check.statuses.size() == 1 && check.statuses[0].status == kAwaitingPlayerTest);
}
void WhatWasSent() {
    World world;
    world.Refuse();
    world.Preview();
    world.Send();
    CHECK(world.pages.Until("Report sent successfully"));
    world.pages.StartOver();
    world.pages.OpenSentReport();
    CHECK(world.pages.Until("Hide report"));
    CHECK(world.service.Count(kRead) == 1 && Has(WithoutSpaces(world.pages.text()), WithoutSpaces(Expected())));
}

// The service of today refuses what is longer than 64 KiB: said clearly, nothing lost, nothing sent again.
void OldService() {
    World world;
    world.service.Take(64 * kKiB, 192 * kKiB);
    world.Refuse();
    world.Preview();
    world.Send();
    CHECK(world.pages.Until(OutcomeTitle(ReportOutcome::kTooLarge)));
    CHECK(!Has(world.pages.text(), "Report sent successfully") && Has(world.pages.text(), "nothing was shortened or sent again"));
    CHECK(Has(world.pages.text(), "Close preview") && !Has(world.pages.text(), "13S-NEW"));
    world.pages.PressInRow("Save a copy", "Save report");
    CHECK(world.service.Count(kSubmit) == 1 && world.pages.Saved() == std::vector<std::string>{Expected()});
}

void Filtered() {
    const std::string home = "C:\\Users\\ana.silva\\Games\\13S\\eboot.bin on DESKTOP-ANA7", private_line = "cannot open " + home + "\n";
    const std::string block = BlockOf(Refusal(), 1);
    std::string text = private_line + LinesOf(kMiB, "of " + home) + private_line + block + private_line + "Launcher: closed, starting the game\n" + private_line;
    text += LinesOf(2 * kMiB, "from " + home) + "one line " + std::string(300 * kKiB, 'x') + " " + home + "\n" + private_line;
    const IncidentPackage package = ReportOfLog(text);
    const std::string body = IncidentRequestJson(package), preview = IncidentPreviewText(package);
    for (const char* name : {"ana.silva", "DESKTOP-ANA7", "Users"}) {
        CHECK(!Has(body, name) && !Has(preview, name));
    }
    CHECK(Has(Log(package), block) && Log(package).size() <= kMost && Has(Log(package), "eboot.bin on <computer>"));
}

void NothingSent() {
    World world;
    const auto silent = [&] { return !world.pages.Asking() && world.service.Count() == 0; };
    world.Refuse();
    CHECK(silent());
    world.Preview();
    CHECK(silent());
    world.pages.PressInRow("Preview", "Close preview");
    world.pages.PressInRow("Save a copy", "Save report");
    CHECK(world.pages.Until("Report saved") && silent());
    CHECK(world.pages.Saved() == std::vector<std::string>{Expected()});
    LogFile().Fill(6 * kMiB).Report();
    CHECK(silent());
}

constexpr Scenario kScenarios[] = {
    {371, "a small log", Small},
    {372, "a log of 64 KiB", Of64KiB},
    {373, "a log of 128 KiB", Of128KiB},
    {374, "a log of 256 KiB", Of256KiB},
    {375, "a log of 511 KiB", Of511KiB},
    {376, "a log of 512 KiB less one byte", OneByteLess},
    {377, "a log of exactly 512 KiB", ExactlyTheLimit},
    {378, "a log of 512 KiB and one byte", OneByteMore},
    {379, "a log of 1 MiB", Of1MiB},
    {380, "a log of 4 MiB", Of4MiB},
    {381, "a log of 10 MiB", Of10MiB},
    {382, "a log of 100 MiB, in little memory", Of100MiB},
    {383, "a diagnosis at the start of a log over 4 MiB", AtTheStart},
    {384, "a diagnosis in the middle of a log over 4 MiB, other attempts kept apart", InTheMiddle},
    {385, "a whole diagnosis of 100 KiB", Diagnosis100},
    {386, "a whole diagnosis of 300 KiB", Diagnosis300},
    {387, "a whole diagnosis near 512 KiB", DiagnosisNearLimit},
    {388, "one diagnosis above the limit", DiagnosisAboveLimit},
    {389, "Chinese", Chinese},
    {390, "Japanese", Japanese},
    {391, "Korean", Korean},
    {392, "Portuguese", Portuguese},
    {393, "characters of several bytes at the limit", CharactersAtTheLimit},
    {394, "JSON with many quotes", Quotes},
    {395, "JSON with many backslashes", Backslashes},
    {396, "JSON with many line breaks", LineBreaks},
    {397, "a request near its limit", BodyNearLimit},
    {398, "a request above its limit", BodyAboveLimit},
    {399, "a reply above 256 KiB", LargeReply},
    {400, "a reply within the new limit", ReplyWithinLimit},
    {401, "the whole preview", WholePreview},
    {402, "the whole report sent", WholeSending},
    {407, "My Reports with a large report", InMyReports},
    {408, "What was sent with a large report", WhatWasSent},
    {410, "this launcher and the service of before", OldService},
    {419, "a large report filtered", Filtered},
    {420, "nothing is sent by itself", NothingSent},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, extended logs", argc, argv); }
