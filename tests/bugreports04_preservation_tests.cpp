// An installation's diagnosis kept whole in the report of a log, whatever its size, its place in the log and what came after
// it. The logs are made up; the service is inside the test. Scenarios 338 to 340, the service's half, are in
// server/13-sentinels-bug-reports/test/missing_diagnostics.test.js.
#include "bugreports04_map_lab.h"

#include "announced.h"
#include "long_logs.h"
#include "report_service.h"

#include "incident_client.h"
#include "json_lite.h"
#include "tsr_launcher.h"

using namespace maps;

namespace {

constexpr char kPlayed[] = "Launcher: closed, starting the game\n";

std::string Log(const IncidentPackage& package) { return package.Value("log_text"); }
bool KeepsWhole(const IncidentPackage& package, const std::string& block) {
    return Has(Log(package), block) && Log(package).size() <= kMostLogBytes && package.whole_diagnosis.empty() && !Has(Log(package), "INCOMPLETE");
}

// Alone, between other lines, and followed by a game's session.
void OfSize(size_t bytes) {
    const std::string block = MadeUpBlock(1, bytes);
    REQUIRE(block.size() == bytes);
    CHECK(Log(ReportOfLog(block)) == block);
    CHECK(KeepsWhole(LogFile().Fill(kMiB).Add(block).Fill(kMiB).Report(), block));
    const IncidentPackage played = LogFile().Fill(kMiB).Add(block).Add(kPlayed).Fill(kMiB).Report();
    CHECK(KeepsWhole(played, block) && Has(Log(played), kPlayed));
}
void Of32KiB() { OfSize(32 * kKiB); }
void Of60KiB() { OfSize(60 * kKiB); }
void Of64KiB() { OfSize(64 * kKiB); }
void Above64KiB() { OfSize(64 * kKiB + 1); }
void NearTheLimit() {
    OfSize(485 * kKiB); // the fixed limit was 480 KiB, and a game played afterwards cost 128 KiB more
    const std::string largest = MadeUpBlock(1, 507 * kKiB);
    CHECK(KeepsWhole(LogFile().Fill(kMiB).Add(largest).Fill(kMiB).Report(), largest));
    // What cannot stay whole says so, with the game's lines beside it.
    const std::string over = MadeUpBlock(1, kMostLogBytes);
    const IncidentPackage cut = LogFile().Fill(kMiB).Add(over).Add(kPlayed).Fill(kMiB).Report();
    CHECK(Has(Log(cut), "is INCOMPLETE below.\n") && Has(Log(cut), kPlayed) && cut.whole_diagnosis == over && !Has(Log(cut), "  evidence: complete\n"));
}

void InLogOf(size_t bytes) {
    const std::string block = MadeUpBlock(1, 100 * kKiB);
    const size_t before = (bytes - block.size()) / 2;
    LogFile log;
    log.Add(LinesOf(before)).Add(block).Add(LinesOf(bytes - block.size() - before));
    CHECK(fs::file_size(log.path()) == bytes);
    const IncidentPackage package = log.Report();
    CHECK(KeepsWhole(package, block) && (package.Value("log_clipped") == "yes") == (bytes > kMostLogBytes));
}
void Log256KiB() { InLogOf(256 * kKiB); }
void Log1MiB() { InLogOf(kMiB); }
void Log10MiB() { InLogOf(10 * kMiB); }

void At(size_t before, size_t after) {
    const std::string block = MadeUpBlock(1, 200 * kKiB);
    LogFile log;
    log.Fill(before).Add(block);
    if (after) {
        log.Fill(after);
    }
    CHECK(KeepsWhole(log.Report(), block));
}
void AtTheStart() { At(1, 6 * kMiB); }
void InTheMiddle() { At(3 * kMiB, 3 * kMiB); }
void AtTheEnd() { At(6 * kMiB, 0); }

void SeveralAttempts() {
    const std::string first = MadeUpBlock(1, 150 * kKiB), second = MadeUpBlock(2, 150 * kKiB), third = MadeUpBlock(3, 150 * kKiB);
    const IncidentPackage package = LogFile().Fill(kMiB).Add(first).Fill(kMiB).Add(second).Fill(kMiB).Add(third).Add(kPlayed).Fill(kMiB).Report();
    CHECK(KeepsWhole(package, third) && !Has(Log(package), "Installation attempt 1 ") && !Has(Log(package), "Installation attempt 2 "));
    CHECK(Has(Log(package), "Installation reports in the log: 3."));
}
void LastIncomplete() {
    const std::string whole = MadeUpBlock(1, 100 * kKiB), begun = MadeUpBlock(2, 100 * kKiB).substr(0, 50 * kKiB) + "\n";
    const IncidentPackage package = LogFile().Fill(kMiB).Add(whole).Fill(kMiB).Add(begun).Report();
    CHECK(KeepsWhole(package, whole) && Has(Log(package), "Installation reports without an end: 1.") && Has(Log(package), "Installation attempt 2 "));
}
void EndedAbruptly() {
    const std::string whole = MadeUpBlock(1, 100 * kKiB);
    const IncidentPackage package = LogFile().Fill(kMiB).Add(whole).Fill(kMiB).Add("Launcher: a line that the power").Report();
    CHECK(KeepsWhole(package, whole) && Has(Log(package), "Launcher: a line that the power"));
}
void OtherLetters() {
    const std::string_view words = "\xE5\x8D\x81\xE4\xB8\x89 \xEA\xB8\xB0\xEB\xB3\x91 \xE3\x82\xBB\xE3\x83\xB3 n\xC3\xA3o \xF0\x9F\x8E\xAE";
    const std::string block = MadeUpBlock(1, 300 * kKiB, words);
    const IncidentPackage package = LogFile().Add(LinesOf(kMiB, words)).Add(block).Add(LinesOf(kMiB, words)).Report();
    CHECK(KeepsWhole(package, block) && IsUtf8(Log(package)));
}
// The setting keeps or removes logs of normal sessions; an attempt's report does not come from a log.
void WithoutDetailedLogging() {
    const TempFolder folder;
    const fs::path settings = folder.path() / "settings.ini";
    Write(settings, "detailed_logging=0\n");
    CHECK(tsr_detailed_logging(Utf8(settings).c_str()) == 0);
    const InstallResult result = Attempt(WholeGame());
    CHECK(Has(Log(PackageOf(AttemptOf(result))), Joined(result.diagnostics)));
}

// A real refusal's block between other sessions, and its lines that begin so.
struct Refused {
    std::string block, text;
};
const Refused& TheRefusal() {
    static const Refused refused = [] {
        const std::string block = BlockOf(Attempt(WholeGame()), 1);
        return Refused{block, Log(LogFile().Fill(2 * kMiB).Add(block).Add(kPlayed).Fill(2 * kMiB).Report())};
    }();
    return refused;
}
size_t KeepsEvery(std::string_view part) {
    const auto& [block, text] = TheRefusal();
    size_t kept = 0;
    for (size_t at = 0; at < block.size();) {
        const size_t end = block.find('\n', at) + 1;
        const std::string line = block.substr(at, end - at);
        at = end;
        if (Has(line, part)) {
            CHECK(Has(text, line));
            ++kept;
        }
    }
    return kept;
}
void EveryPlace() { CHECK(KeepsEvery("  point ") > 60 && KeepsEvery("  lzcnt: ") > 1 && KeepsEvery("  feature ") == kFeatures); }
void EveryHash() {
    const std::set<std::string> hashes = HashesIn(TheRefusal().block);
    CHECK(hashes.size() > 5);
    for (const std::string& hash : hashes) {
        CHECK(Has(TheRefusal().text, hash));
    }
}
void EveryRelation() { CHECK(KeepsEvery("  reference ") >= 7 && KeepsEvery("  closest by part: ") == 1 && KeepsEvery("  closest reference: ") == 1 && KeepsEvery(", from ") > 60); }
void EveryValidator() { CHECK(KeepsEvery("validator on the sites found: ") >= 5 && KeepsEvery("registered sites that fit: ") >= 5); }
void OriginalError() {
    CHECK(Has(TheRefusal().text, std::string(kDiagnosticsEnd) + "\n" + kWhyRefused) && Has(TheRefusal().text, "Installation attempt 1 of this session was refused: "));
}

void PreviewIsSent() {
    const IncidentPackage package = LogFile().Fill(kMiB).Add(MadeUpBlock(1, 400 * kKiB)).Add(kPlayed).Fill(kMiB).Report();
    const ReportService service;
    ServiceConfig config;
    config.endpoint = ResolveEndpoint("https://reports.example", "");
    config.post = service.Transport();
    const std::string preview = IncidentPreviewText(package);
    CHECK(FileReport(config, package).outcome == ReportOutcome::kSent);
    const std::vector<ReportService::Call> calls = service.Calls();
    REQUIRE(calls.size() == 1);
    const std::optional<json::Value> sent = json::Parse(calls.front().body);
    REQUIRE(sent);
    CHECK(IncidentPreviewText(SentReportOf(*sent)) == preview && Has(preview, MadeUpBlock(1, 400 * kKiB)));
}

// ------------------------------------------------------------- the room of a report ---

constexpr char kCrash[] = "FATAL a made-up crash at 0x1234\n", kLast[] = "Launcher: the last line\n";

// A long log with the block, then what follows it.
IncidentPackage ReportWith(const std::string& block, std::string_view session) { return LogFile().Fill(kMiB).Add(block).Add(session).Report(); }

void Of507KiB() { OfSize(507 * kKiB); }
void WithSmallSession(size_t bytes) {
    const std::string block = MadeUpBlock(1, bytes), session = std::string(kPlayed) + LinesOf(1000) + kLast;
    const IncidentPackage package = ReportWith(block, session);
    CHECK(KeepsWhole(package, block) && Log(package).ends_with(session));
}
void Of508KiB() { WithSmallSession(508 * kKiB); }
void Of509KiB() { WithSmallSession(509 * kKiB); }

// The largest block that stays whole before `session`; one byte more does not.
size_t LargestKept(std::string_view session, std::string_view words = "made up") {
    size_t kept = 400 * kKiB, cut = kMostLogBytes + 1;
    REQUIRE(KeepsWhole(ReportWith(MadeUpBlock(1, kept, words), session), MadeUpBlock(1, kept, words)));
    while (cut - kept > 1) {
        const size_t middle = kept + (cut - kept) / 2;
        const std::string block = MadeUpBlock(1, middle, words);
        (KeepsWhole(ReportWith(block, session), block) ? kept : cut) = middle;
    }
    return kept;
}
void UpToTheLastByte() {
    const std::string session = std::string(kPlayed) + kCrash + kLast;
    for (const std::string& after : {std::string(kLast), session}) {
        const size_t largest = LargestKept(after);
        const IncidentPackage package = ReportWith(MadeUpBlock(1, largest), after);
        std::printf("  the largest diagnosis kept whole: %zu bytes, %zu of the report beside it\n", largest, Log(package).size() - largest);
        CHECK(Log(package).size() <= kMostLogBytes && Log(package).size() + 16 > kMostLogBytes && Log(package).ends_with(after));
        const IncidentPackage over = ReportWith(MadeUpBlock(1, largest + 1), after);
        CHECK(over.whole_diagnosis == MadeUpBlock(1, largest + 1) && Log(over).size() <= kMostLogBytes && Log(over).ends_with(after));
    }
}

void SessionOf(size_t bytes) {
    const std::string session = kPlayed + LinesOf(bytes) + kLast;
    const std::string small = MadeUpBlock(1, 400 * kKiB), large = MadeUpBlock(1, 500 * kKiB);
    const IncidentPackage roomy = ReportWith(small, session), tight = ReportWith(large, session);
    CHECK(KeepsWhole(roomy, small) && Log(roomy).ends_with(session));
    CHECK(KeepsWhole(tight, large) && Has(Log(tight), kPlayed) && Log(tight).ends_with(kLast));
    CHECK(Log(tight).ends_with(session) || Has(Log(tight).substr(Log(tight).find(kPlayed)), kLeftOut));
}
void SmallSession() { SessionOf(10 * kKiB); }
void LargeSession() { SessionOf(60 * kKiB); }

void PlayedLater() {
    const std::string block = MadeUpBlock(1, 495 * kKiB);
    const std::string session = std::string(kPlayed) + LinesOf(2 * kMiB) + kCrash + LinesOf(kMiB) + kPlayed + LinesOf(kMiB) + kLast;
    const IncidentPackage package = ReportWith(block, session);
    CHECK(KeepsWhole(package, block) && Has(Log(package), kCrash) && Has(Log(package), kPlayed) && Log(package).ends_with(kLast));
}
void FitsOnceFiltered() {
    const std::string block = MadeUpBlock(1, 518 * kKiB, "DESKTOP-ANA7 DESKTOP-ANA7 DESKTOP-ANA7 DESKTOP-ANA7 DESKTOP-ANA7 DESKTOP-ANA7");
    const std::string filtered = ScrubText(block, Private());
    REQUIRE(block.size() > kMostLogBytes && filtered.size() + kKiB < kMostLogBytes);
    const IncidentPackage package = ReportWith(block, std::string(kPlayed) + kLast);
    CHECK(KeepsWhole(package, filtered) && !Has(Log(package), "DESKTOP-ANA7") && Has(Log(package), kPlayed));
}

// The bytes a cut diagnosis says it lacks are the ones it lacks.
void TellsWhatIsMissing(const IncidentPackage& package, const std::string& block) {
    constexpr std::string_view kMissing = " of this installation report do not fit here: it is INCOMPLETE.";
    const std::string& text = Log(package);
    const size_t said = text.find(kMissing), begin = text.rfind("\n... ", said) + 1, end = text.find('\n', said) + 1;
    REQUIRE(said != std::string::npos);
    const size_t missing = std::stoul(text.substr(begin + 4)), first = text.find(kAttemptLine);
    const std::string front = text.substr(first, begin - first);
    CHECK(block.starts_with(front) && missing < block.size());
    const std::string back = block.substr(front.size() + missing);
    CHECK(Has(text.substr(end), kDiagnosticsEnd) && Has(back, kDiagnosticsEnd) && back.substr(0, 200) == text.substr(end, 200));
}
void ReallyOver() {
    for (const size_t bytes : {kMostLogBytes, kMostLogBytes + 1, size_t(700 * kKiB)}) {
        const std::string block = MadeUpBlock(1, bytes);
        const IncidentPackage package = ReportWith(block, kLast);
        CHECK(Log(package).size() <= kMostLogBytes && Log(package).size() > kMostLogBytes - 70 * kKiB && package.whole_diagnosis == block);
        CHECK(Has(Log(package), "is INCOMPLETE below.\n") && !Has(Log(package), "  evidence: complete\n") && Log(package).ends_with(kLast));
        TellsWhatIsMissing(package, block);
        // The attempt's own report, made without the log, has the same limit.
        const ReportLog alone = DiagnosisForReport(block);
        CHECK(alone.text.size() <= kMostLogBytes && alone.shortened == (bytes > kMostLogBytes) && (!alone.shortened || alone.whole_diagnosis == block));
    }
}
void SavedWhole() {
    const std::string block = MadeUpBlock(1, 700 * kKiB);
    LogFile log;
    log.Fill(kMiB).Add(block).Add(kPlayed);
    const std::string before = ReadWhole(log.path());
    const IncidentPackage package = log.Report();
    const TempFolder folder;
    const std::string saved = ReadWhole(SaveIncidentReport(package, folder.path() / "reports"));
    CHECK(saved.starts_with(IncidentPreviewText(package)) && saved.ends_with(block) && ReadWhole(log.path()) == before);
}
void CountedInBytes() {
    const std::string_view words = "\xE5\x8D\x81\xE4\xB8\x89 n\xC3\xA3o \xF0\x9F\x8E\xAE";
    const std::string session = std::string(kPlayed) + "\xE3\x82\xBB\xE3\x83\xB3\n";
    const size_t largest = LargestKept(session, words);
    for (size_t bytes = largest - 4; bytes <= largest + 4; ++bytes) {
        const std::string block = MadeUpBlock(1, bytes, words);
        const IncidentPackage package = ReportWith(block, session);
        CHECK(IsUtf8(Log(package)) && Log(package).size() <= kMostLogBytes && KeepsWhole(package, block) == (bytes <= largest) && Log(package).ends_with(session));
    }
}
void ErrorKept() {
    const std::string attempt = std::string(kAttemptLine) + "1 of this session was refused: a test\n", reason = std::string(kDiagnosticsEnd) + "\n" + kWhyRefused;
    for (const size_t bytes : {size_t(511 * kKiB), size_t(800 * kKiB)}) {
        const std::string text = Log(ReportWith(MadeUpBlock(1, bytes), std::string(kPlayed) + LinesOf(kMiB)));
        CHECK(Has(text, attempt) && Has(text, reason) && text.find(attempt) < text.find(reason) && text.size() <= kMostLogBytes);
    }
}
void EveryPointKept() {
    const std::string block = MadeUpBlock(1, 510 * kKiB);
    const std::string text = Log(ReportWith(block, std::string(kPlayed) + LinesOf(100 * kKiB)));
    const auto points = [](std::string_view of) {
        size_t lines = 0;
        for (size_t at = of.find("  point "); at != std::string_view::npos; at = of.find("  point ", at + 1)) {
            ++lines;
        }
        return lines;
    };
    CHECK(points(block) > 1000 && points(text) == points(block) && HashesIn(text) == HashesIn(block));
}
void NothingReserved() {
    for (size_t size = 500 * kKiB; size <= 511 * kKiB; size += kKiB) {
        const std::string block = MadeUpBlock(1, size);
        const IncidentPackage alone = LogFile().Fill(2 * kMiB).Add(block).Report();
        CHECK(KeepsWhole(alone, block) && Log(alone).size() + 512 > kMostLogBytes); // the rest is the session's, to the last line that fits
    }
}
void AttemptsApart() {
    const std::string first = MadeUpBlock(1, 300 * kKiB), second = MadeUpBlock(2, 510 * kKiB);
    const std::string before = std::string(kPlayed) + LinesOf(5000);
    const IncidentPackage package = LogFile().Add(before).Add(first).Add(LinesOf(5000)).Add(second).Add(kPlayed).Report();
    CHECK(KeepsWhole(package, second) && !Has(Log(package), "Installation attempt 1 ") && Has(Log(package), "Installation reports in the log: 2."));
    std::set<std::string> hashes = HashesIn(Log(package));
    CHECK(hashes == HashesIn(second));
}

constexpr Scenario kScenarios[] = {
    {316, "a diagnosis of 32 KiB", Of32KiB},
    {317, "a diagnosis of 60 KiB", Of60KiB},
    {318, "a diagnosis of 64 KiB", Of64KiB},
    {319, "a diagnosis above 64 KiB", Above64KiB},
    {320, "a diagnosis near the limit of 512 KiB", NearTheLimit},
    {321, "a log of 256 KiB", Log256KiB},
    {322, "a log of 1 MiB", Log1MiB},
    {323, "a log of 10 MiB", Log10MiB},
    {324, "a diagnosis at the start", AtTheStart},
    {325, "a diagnosis in the middle", InTheMiddle},
    {326, "a diagnosis at the end", AtTheEnd},
    {327, "several attempts", SeveralAttempts},
    {328, "the last attempt incomplete", LastIncomplete},
    {329, "a log that ends abruptly", EndedAbruptly},
    {330, "letters of several bytes", OtherLetters},
    {331, "Detailed logging off", WithoutDetailedLogging},
    {332, "every place", EveryPlace},
    {333, "every hash", EveryHash},
    {334, "every relation", EveryRelation},
    {335, "every validator", EveryValidator},
    {336, "the original error", OriginalError},
    {337, "the preview is what is sent", PreviewIsSent},
    {441, "a diagnosis of 507 KiB", Of507KiB},
    {442, "508 KiB and a small session", Of508KiB},
    {443, "509 KiB and a small session", Of509KiB},
    {444, "up to the last byte of 512 KiB", UpToTheLastByte},
    {445, "a session below 16 KiB", SmallSession},
    {446, "a session above 16 KiB", LargeSession},
    {447, "a game played after the diagnosis", PlayedLater},
    {448, "a diagnosis that fits once it is filtered", FitsOnceFiltered},
    {449, "a diagnosis that really is over the limit", ReallyOver},
    {450, "Save report keeps it whole", SavedWhole},
    {451, "the room counted in bytes of UTF-8", CountedInBytes},
    {452, "the original error", ErrorKept},
    {453, "every point", EveryPointKept},
    {454, "no fixed reserve", NothingReserved},
    {455, "attempts kept apart", AttemptsApart},
};

} // namespace

int main(int argc, char** argv) { return RunAnnounced<kScenarios>("bug reports 04, preservation of the diagnosis", argc, argv); }
