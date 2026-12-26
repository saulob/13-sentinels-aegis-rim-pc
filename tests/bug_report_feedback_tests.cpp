// My Reports without a window: what the launcher makes of the service's answers about a test request, what it keeps across
// restarts, and launcher 0.1.0 working on the same file and the same service in both directions.
#include "install_fixture.h"

#include <algorithm>

#include "incident_client.h"
#include "legacy_report_history/legacy_report_history.h"
#include "report_history.h"
#include "report_service.h"

using namespace fixture;
using namespace tsr;

namespace {

const std::string kReceipt(64, 'b');
constexpr char kTicket[] = "13S-ABCDEF";
constexpr const char* kEveryStatus[] = {"new", "investigating", kAwaitingPlayerTest, "fixed", "cannot_reproduce", "duplicate", "not_a_bug", "closed"};

bool Contains(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

std::string Slurp(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// server/13-sentinels-bug-reports/test/player_answers.test.js proves that the service gives exactly these.
const json::Value& Recorded() {
    static const json::Value root = [] {
        const auto parsed = json::Parse(Slurp(fs::path(TSR_SOURCE_DIR) / "server/13-sentinels-bug-reports/test/fixtures/player_answers.json"));
        if (!parsed || !parsed->Find("answers")) throw std::runtime_error("player_answers.json cannot be read");
        return *parsed;
    }();
    return root;
}
HttpReply Answered(const char* name) {
    const json::Value* answer = Recorded().Find("answers")->Find(name);
    if (!answer) throw std::runtime_error(std::string("no recorded answer: ") + name);
    return {HttpFailure::kNone, int(answer->NumberOr("status")), answer->StringOr("body")};
}
int64_t FirstRequest() { return Recorded().NumberOr("first_revision"); }
int64_t SecondRequest() { return Recorded().NumberOr("second_revision"); }

template <typename Config = ServiceConfig> Config Replying(HttpReply reply, std::vector<ReportService::Call>* calls = nullptr) {
    Config config;
    config.endpoint.url = "https://reports.example";
    config.post = [reply, calls](const std::string& url, const std::string& body, const HttpLimits&) {
        if (calls) calls->push_back({url, body, {}});
        return reply;
    };
    return config;
}
ServiceConfig Using(const ReportService& service, std::vector<std::string>* log = nullptr) {
    ServiceConfig config;
    config.endpoint.url = "https://reports.example";
    config.post = service.Transport();
    if (log) config.log = [log](const std::string& line) { log->push_back(line); };
    return config;
}

ReportFacts Facts() {
    ReportFacts facts;
    facts.launcher_version = "0.2.0";
    facts.game_build = "CUSA19610 1.02 USA";
    return facts;
}

template <typename Report = TrackedReport> Report Sent(const std::string& ticket = kTicket, int64_t at = 100) {
    Report report;
    report.ticket = ticket;
    report.receipt = kReceipt;
    report.submitted_at = at;
    report.status_updated_at = at;
    report.description = "It froze \"hard\"\nna segunda batalha \xE6\x97\xA5\xE6\x9C\xAC";
    report.log_file = "13_sentinels_aegis_rim_040.log";
    report.game_build = "CUSA19610 1.02 USA";
    return report;
}
TrackedReport Awaiting(int64_t revision, const std::string& ticket = kTicket) {
    TrackedReport report = Sent(ticket);
    report.status = kAwaitingPlayerTest;
    report.status_updated_at = revision;
    report.player_message = "Please try 0.2.0.";
    return report;
}
template <typename History> const auto& Only(const History& history) {
    REQUIRE(history.reports().size() == 1);
    return history.reports().front();
}

int Unseen(const ReportHistory& history) {
    return int(std::count_if(history.reports().begin(), history.reports().end(),
                             [](const TrackedReport& report) { return report.unseen || report.message_unseen; }));
}

void TodaysAnswers() {
    const auto check = [](const char* name) {
        const StatusCheck result = FetchReportStatuses(Replying(Answered(name)), {Sent()});
        REQUIRE(result.reached && result.asked == std::vector<std::string>{kTicket});
        return result.statuses;
    };
    const std::vector<ReportStatusUpdate> awaiting = check("awaiting");
    REQUIRE(awaiting.size() == 1);
    CHECK(awaiting[0].status == kAwaitingPlayerTest && awaiting[0].updated_at == FirstRequest() && awaiting[0].test_feedback == "pending");
    CHECK(awaiting[0].player_message == "Install 0.2.0, load the save\nand tell me \xE2\x80\x94 did it freeze? \xE6\x97\xA5\xE6\x9C\xAC");
    CHECK(check("awaiting_answered")[0].test_feedback == kTestNotFixed);
    CHECK(check("awaiting_again")[0].updated_at == SecondRequest());
    CHECK(check("fixed")[0].status == "fixed" && check("fixed")[0].fixed_version == "0.2.1" && check("fixed")[0].test_feedback.empty());
    CHECK(check("removed").empty());

    const auto answer = [](const char* name, int64_t revision, const char* result) {
        return SendTestFeedback(Replying(Answered(name)), Awaiting(revision), result, Facts());
    };
    const FeedbackAnswer saved = answer("saved", FirstRequest(), kTestNotFixed), again = answer("saved_again", FirstRequest(), kTestNotFixed);
    CHECK(saved.outcome == FeedbackOutcome::kSaved && saved.stored == kTestNotFixed);
    CHECK(again.outcome == FeedbackOutcome::kSaved && again.stored == kTestNotFixed);
    const FeedbackAnswer other = answer("already_answered", FirstRequest(), kTestFixed);
    CHECK(other.outcome == FeedbackOutcome::kAlreadyAnswered && other.stored == kTestNotFixed);
    CHECK(answer("stale", FirstRequest(), kTestFixed).outcome == FeedbackOutcome::kStale);
    CHECK(answer("gone", SecondRequest(), kTestFixed).outcome == FeedbackOutcome::kGone);
}

void EarlierServiceAnswers() {
    const StatusCheck check = FetchReportStatuses(Replying(Answered("investigating_0_1_0")), {Sent()});
    REQUIRE(check.reached && check.statuses.size() == 1);
    CHECK(check.statuses[0].status == "investigating" && check.statuses[0].player_message == "Looking into it." && check.statuses[0].test_feedback.empty());
    const FeedbackAnswer answer = SendTestFeedback(Replying(Answered("unsupported_0_1_0")), Awaiting(SecondRequest()), kTestFixed, Facts());
    CHECK(answer.outcome == FeedbackOutcome::kUnsupported && answer.stored.empty());
    REQUIRE(FeedbackNote(answer.outcome) != nullptr);
    CHECK(Contains(FeedbackNote(answer.outcome), "cannot take answers yet"));
}

void WhatAnAnswerHolds() {
    std::vector<ReportService::Call> calls;
    TrackedReport report = Awaiting(SecondRequest());
    report.gpu = "SECRET-GPU";
    SendTestFeedback(Replying(Answered("saved"), &calls), report, kTestFixed, Facts());
    REQUIRE(calls.size() == 1);
    CHECK(calls[0].path == "https://reports.example/v1/reports/feedback");
    const auto body = json::Parse(calls[0].body);
    REQUIRE(body && body->IsObject());
    CHECK(body->object.size() == 6);
    CHECK(body->StringOr("ticket") == kTicket && body->StringOr("receipt") == kReceipt && body->NumberOr("revision") == SecondRequest());
    CHECK(body->StringOr("result") == kTestFixed && body->StringOr("launcher_version") == "0.2.0" && body->StringOr("game_build") == "CUSA19610 1.02 USA");
    CHECK(calls[0].body.size() <= 1024 && !Contains(calls[0].body, "SECRET") && !Contains(calls[0].body, "froze"));
}

void FailedAnswers() {
    const auto outcome = [](HttpReply reply) { return SendTestFeedback(Replying(std::move(reply)), Awaiting(FirstRequest()), kTestFixed, Facts()); };
    for (const HttpFailure failure : {HttpFailure::kUnreachable, HttpFailure::kTimedOut, HttpFailure::kCertificate}) {
        CHECK(outcome({failure, 0, ""}).outcome == FeedbackOutcome::kUnreachable);
    }
    CHECK(outcome({HttpFailure::kNone, 429, R"({"error":"limit"})"}).outcome == FeedbackOutcome::kFailed);
    CHECK(outcome({HttpFailure::kNone, 502, R"({"error":"unavailable"})"}).outcome == FeedbackOutcome::kFailed);
    CHECK(outcome({HttpFailure::kNone, 200, "<html>a portal</html>"}).outcome == FeedbackOutcome::kFailed);
    const std::string other_request = R"({"ticket":"13S-ABCDEF","revision":7,"test_feedback":"fixed"})";
    CHECK(outcome({HttpFailure::kNone, 200, other_request}).outcome == FeedbackOutcome::kFailed);
    const std::string other_answer = "{\"revision\":" + std::to_string(FirstRequest()) + ",\"test_feedback\":\"not_fixed\"}";
    CHECK(outcome({HttpFailure::kNone, 200, other_answer}).outcome == FeedbackOutcome::kFailed);
    for (const FeedbackOutcome each : {FeedbackOutcome::kStale, FeedbackOutcome::kAlreadyAnswered, FeedbackOutcome::kUnsupported,
                                       FeedbackOutcome::kUnreachable, FeedbackOutcome::kFailed}) {
        CHECK(FeedbackNote(each) && *FeedbackNote(each));
    }
    CHECK(!FeedbackNote(FeedbackOutcome::kSaved) && !FeedbackNote(FeedbackOutcome::kGone));
}

void RequestsAndRevisions() {
    const TempFolder folder;
    ReportHistory history(folder.path() / kReportHistoryFile);
    CHECK(history.Add(Sent()));
    CHECK(PlayerTestOf(Only(history)) == PlayerTest::kNone);
    CHECK(history.Apply({{kTicket, kAwaitingPlayerTest, 1000, "", "Try it.", "pending"}}));
    CHECK(PlayerTestOf(Only(history)) == PlayerTest::kAwaitingAnswer);

    CHECK(!history.RecordTestFeedback(kTicket, 999, kTestFixed) && !history.RecordTestFeedback(kTicket, 1000, "maybe"));
    CHECK(!history.RecordTestFeedback("13S-ZZZZZZ", 1000, kTestFixed));
    CHECK(PlayerTestOf(Only(history)) == PlayerTest::kAwaitingAnswer);
    CHECK(history.RecordTestFeedback(kTicket, 1000, kTestNotFixed));
    CHECK(PlayerTestOf(Only(history)) == PlayerTest::kStillHappening);

    CHECK(!history.Apply({{kTicket, kAwaitingPlayerTest, 1000, "", "Try it.", kTestNotFixed}}));
    CHECK(history.Apply({{kTicket, kAwaitingPlayerTest, 2000, "", "Try it.", "pending"}}));
    CHECK(PlayerTestOf(Only(history)) == PlayerTest::kAwaitingAnswer);
    CHECK(history.RecordTestFeedback(kTicket, 2000, kTestFixed) && PlayerTestOf(Only(history)) == PlayerTest::kConfirmedFixed);
    CHECK(history.Apply({{kTicket, "fixed", 3000, "0.2.0", "Try it."}}) && PlayerTestOf(Only(history)) == PlayerTest::kNone);
}

void RepliesAndUpdates() {
    const TempFolder folder;
    ReportHistory history(folder.path() / kReportHistoryFile);
    CHECK(history.Add(Sent()));
    CHECK(history.Apply({{kTicket, "investigating", 1000, "", ""}}));
    CHECK(history.HasUnseen() && !history.HasUnseenMessage() && Unseen(history) == 1);
    CHECK(history.MarkSeen(kTicket) && Unseen(history) == 0);
    CHECK(history.Apply({{kTicket, "investigating", 2000, "", "Which save?"}}) && history.HasUnseenMessage());
    CHECK(history.MarkSeen(kTicket));
    CHECK(history.Apply({{kTicket, "closed", 3000, "", "Which save?"}}) && history.HasUnseen() && !history.HasUnseenMessage());
    CHECK(history.MarkSeen(kTicket));
    CHECK(history.Apply({{kTicket, "closed", 4000, "", ""}}) && !history.HasUnseenMessage());
}

void NoticeOrder() {
    const TempFolder folder;
    ReportHistory history(folder.path() / kReportHistoryFile);
    for (const char* ticket : {"13S-AAAAAA", "13S-BBBBBB", "13S-CCCCCC", "13S-DDDDDD"}) CHECK(history.Add(Sent(ticket)));
    CHECK(history.NextUnseen().empty());
    CHECK(history.Apply({{"13S-AAAAAA", "closed", 9000, "", ""}, {"13S-BBBBBB", "investigating", 2000, "", "First"},
                         {"13S-CCCCCC", "investigating", 5000, "", "Second"}, {"13S-DDDDDD", "fixed", 7000, "", ""}}));
    CHECK(Unseen(history) == 4);
    for (const char* next : {"13S-CCCCCC", "13S-BBBBBB", "13S-AAAAAA", "13S-DDDDDD"}) {
        CHECK(history.NextUnseen() == next);
        CHECK(history.MarkSeen(next));
    }
    CHECK(history.NextUnseen().empty() && Unseen(history) == 0);
}

void AcrossRestarts() {
    const TempFolder folder;
    const fs::path file = folder.path() / kReportHistoryFile;
    {
        ReportHistory history(file);
        CHECK(history.Add(Sent()) && history.Add(Awaiting(1000, "13S-AAAAAA")) && history.Add(Awaiting(1000, "13S-BBBBBB")));
        CHECK(history.Apply({{kTicket, "investigating", 500, "", "Linha 1\nLinha 2 \xE6\x97\xA5\xE6\x9C\xAC"}}));
        CHECK(history.RecordTestFeedback("13S-AAAAAA", 1000, kTestFixed) && history.MarkUnavailable("13S-BBBBBB") && history.Save());
    }
    ReportHistory history(file);
    history.Load();
    REQUIRE(history.reports().size() == 3);
    for (const TrackedReport& report : history.reports()) {
        CHECK(report.receipt == kReceipt);
        if (report.ticket == kTicket) CHECK(report.message_unseen && report.unseen && report.player_message == "Linha 1\nLinha 2 \xE6\x97\xA5\xE6\x9C\xAC");
        if (report.ticket == "13S-AAAAAA") CHECK(PlayerTestOf(report) == PlayerTest::kConfirmedFixed && !report.unavailable);
        if (report.ticket == "13S-BBBBBB") CHECK(PlayerTestOf(report) == PlayerTest::kAwaitingAnswer && report.unavailable);
    }
}

void DeletedOnline() {
    const TempFolder folder;
    ReportService service;
    service.Put({kTicket, kReceipt, "fixed", 1000, "Done.", "0.2.0", ""});
    service.Put({"13S-AAAAAA", kReceipt, "new", 100, "", "", ""});
    ReportHistory history(folder.path() / kReportHistoryFile);
    CHECK(history.Add(Sent()) && history.Add(Sent("13S-AAAAAA")));
    const auto refresh = [&] {
        const StatusCheck check = FetchReportStatuses(Using(service), history.reports());
        return check.reached && history.Apply(check.statuses, check.asked);
    };
    CHECK(refresh() && history.MarkSeen(kTicket));
    service.Delete(kTicket);
    CHECK(refresh());
    REQUIRE(history.reports().size() == 2);
    for (const TrackedReport& report : history.reports()) {
        CHECK(report.unavailable == (report.ticket == kTicket));
        if (report.ticket == kTicket) CHECK(report.status == "fixed" && report.player_message == "Done." && report.receipt == kReceipt);
    }
    CHECK(!refresh());
    CHECK(SendTestFeedback(Using(service), Awaiting(1000), kTestFixed, Facts()).outcome == FeedbackOutcome::kGone);
    service.Fail(HttpFailure::kUnreachable);
    const StatusCheck offline = FetchReportStatuses(Using(service), history.reports());
    CHECK(!offline.reached && offline.statuses.empty() && offline.asked.empty());
}

void LostReply() {
    for (const bool by_retry : {true, false}) {
        const About recovering(by_retry ? "answering again" : "Refresh");
        const TempFolder folder;
        ReportService service;
        service.Put({kTicket, kReceipt, kAwaitingPlayerTest, 1000, "Please try 0.2.0.", "", ""});
        ReportHistory history(folder.path() / kReportHistoryFile);
        CHECK(history.Add(Awaiting(1000)));
        service.LoseReplies(true);
        const FeedbackAnswer lost = SendTestFeedback(Using(service), Only(history), kTestFixed, Facts());
        CHECK(lost.outcome == FeedbackOutcome::kUnreachable && lost.stored.empty());
        CHECK(!history.RecordTestFeedback(kTicket, 1000, lost.stored) && PlayerTestOf(Only(history)) == PlayerTest::kAwaitingAnswer);
        CHECK(service.Stored(kTicket).feedback == kTestFixed);
        service.LoseReplies(false);
        if (by_retry) {
            const FeedbackAnswer other = SendTestFeedback(Using(service), Only(history), kTestNotFixed, Facts());
            CHECK(other.outcome == FeedbackOutcome::kAlreadyAnswered && other.stored == kTestFixed);
            CHECK(history.RecordTestFeedback(kTicket, 1000, other.stored));
        } else {
            const StatusCheck check = FetchReportStatuses(Using(service), history.reports());
            CHECK(history.Apply(check.statuses, check.asked) && Unseen(history) == 0);
        }
        CHECK(PlayerTestOf(Only(history)) == PlayerTest::kConfirmedFixed && service.Stored(kTicket).feedback == kTestFixed);
    }
}

tsr_legacy::ReportHistory LegacyOn(const fs::path& file) {
    tsr_legacy::ReportHistory history(file);
    history.Load();
    return history;
}

std::vector<std::string> FillLegacy(const fs::path& file) {
    std::vector<std::string> tickets;
    tsr_legacy::ReportHistory legacy(file);
    for (const char* status : kEveryStatus) {
        if (std::string_view(status) == kAwaitingPlayerTest) continue;
        auto report = Sent<tsr_legacy::TrackedReport>("13S-AAAAA" + std::string(1, char('A' + tickets.size())), 100 + int64_t(tickets.size()));
        report.status = status;
        report.player_message = "Reply";
        report.unseen = report.message_unseen = tickets.size() % 2 == 0;
        tickets.push_back(report.ticket);
        CHECK(legacy.Add(report));
    }
    return tickets;
}

void LegacyFile() {
    const TempFolder folder;
    const fs::path file = folder.path() / kReportHistoryFile;
    const size_t count = FillLegacy(file).size();
    const tsr_legacy::ReportHistory legacy = LegacyOn(file);
    ReportHistory history(file);
    history.Load();
    REQUIRE(legacy.reports().size() == count && history.reports().size() == count);
    for (size_t i = 0; i < count; ++i) {
        const tsr_legacy::TrackedReport& before = legacy.reports()[i];
        const TrackedReport& now = history.reports()[i];
        CHECK(now.ticket == before.ticket && now.receipt == before.receipt && now.submitted_at == before.submitted_at);
        CHECK(now.description == before.description && now.log_file == before.log_file && now.game_build == before.game_build);
        CHECK(now.status == before.status && now.status_updated_at == before.status_updated_at && now.player_message == before.player_message);
        CHECK(now.unseen == before.unseen && now.message_unseen == before.message_unseen);
        CHECK(now.test_feedback.empty() && !now.unavailable && PlayerTestOf(now) == PlayerTest::kNone);
    }
}

void ReopenedByLegacy() {
    const TempFolder folder;
    const fs::path file = folder.path() / kReportHistoryFile;
    ReportHistory history(file);
    size_t count = 0;
    for (const char* status : kEveryStatus) {
        TrackedReport report = Sent("13S-AAAAA" + std::string(1, char('A' + count)), 100 + int64_t(count));
        report.status = status;
        report.player_message = "Reply";
        report.unavailable = count == 3;
        CHECK(history.Add(report));
        ++count;
    }
    const std::string awaiting = "13S-AAAAAC";
    CHECK(history.RecordTestFeedback(awaiting, 102, kTestFixed) && history.Save());

    tsr_legacy::ReportHistory legacy = LegacyOn(file);
    REQUIRE(legacy.reports().size() == count);
    for (const tsr_legacy::TrackedReport& report : legacy.reports()) {
        CHECK(report.receipt == kReceipt && report.player_message == "Reply");
        if (report.ticket == awaiting) CHECK(report.status == "investigating");
    }
    CHECK(legacy.Save());

    ReportHistory back(file);
    back.Load();
    REQUIRE(back.reports().size() == count);
    CHECK(Unseen(back) == 0);
    ReportService service;
    for (const TrackedReport& report : history.reports()) {
        service.Put({report.ticket, report.receipt, report.status, report.status_updated_at, report.player_message, "",
                     report.ticket == awaiting ? kTestFixed : ""});
    }
    const StatusCheck check = FetchReportStatuses(Using(service), back.reports());
    CHECK(back.Apply(check.statuses, check.asked));
    CHECK(Unseen(back) == 0);
    for (const TrackedReport& report : back.reports()) {
        CHECK(report.receipt == kReceipt);
        if (report.ticket == awaiting) CHECK(PlayerTestOf(report) == PlayerTest::kConfirmedFixed);
    }
}

void LegacyLauncherTodaysService() {
    const TempFolder folder;
    const fs::path file = folder.path() / kReportHistoryFile;
    tsr_legacy::ReportHistory legacy(file);
    CHECK(legacy.Add(Sent<tsr_legacy::TrackedReport>()));
    for (const char* name : {"investigating", "awaiting", "awaiting_answered", "awaiting_again", "fixed"}) {
        const About answer(name);
        const tsr_legacy::StatusCheck check =
            tsr_legacy::FetchReportStatuses(Replying<tsr_legacy::ServiceConfig>(Answered(name)), legacy.reports());
        REQUIRE(check.reached && check.statuses.size() == 1);
        legacy.Apply(check.statuses);
        CHECK(legacy.Save());
        legacy = LegacyOn(file);
        const tsr_legacy::TrackedReport& report = Only(legacy);
        CHECK(report.receipt == kReceipt && tsr_legacy::ReportStatusText(report.status) != nullptr);
        CHECK(report.status == (std::string_view(name) == "fixed" ? "fixed" : "investigating") && !report.player_message.empty());
    }
    const tsr_legacy::StatusCheck removed =
        tsr_legacy::FetchReportStatuses(Replying<tsr_legacy::ServiceConfig>(Answered("removed")), legacy.reports());
    CHECK(removed.reached && !legacy.Apply(removed.statuses) && legacy.reports().size() == 1);
}

// Counter-proof of ReopenedByLegacy: 0.1.0 really loses a report saved under the new status.
void WithoutTheSavedStatus() {
    const TempFolder folder;
    const fs::path file = folder.path() / kReportHistoryFile;
    ReportHistory history(file);
    CHECK(history.Add(Awaiting(1000)));
    std::string text = Slurp(file);
    const std::string safe = "\"status\":\"investigating\"";
    REQUIRE(Contains(text, safe));
    text.replace(text.find(safe), safe.size(), "\"status\":\"awaiting_player_test\"");
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
    CHECK(LegacyOn(file).reports().empty());
}

void NothingPrivate() {
    const TempFolder folder;
    ReportService service;
    service.Put({kTicket, kReceipt, kAwaitingPlayerTest, 1000, "PRIVATE-MESSAGE", "", ""});
    std::vector<std::string> log;
    const ServiceConfig config = Using(service, &log);
    const std::vector<TrackedReport> reports = {Awaiting(1000)};
    FetchReportStatuses(config, reports);
    SendTestFeedback(config, reports[0], kTestFixed, Facts());
    SendTestFeedback(config, reports[0], kTestNotFixed, Facts());
    service.Fail(HttpFailure::kUnreachable);
    SendTestFeedback(config, reports[0], kTestFixed, Facts());
    CHECK(!log.empty());
    for (const std::string& line : log) CHECK(!Contains(line, kReceipt) && !Contains(line, "PRIVATE") && !Contains(line, "froze"));

    ReportHistory history(folder.path() / kReportHistoryFile);
    CHECK(history.Add(reports[0]));
    const auto saved = json::Parse(Slurp(folder.path() / kReportHistoryFile));
    REQUIRE(saved && saved->Find("reports") && saved->Find("reports")->array.size() == 1);
    for (const json::Member& field : saved->Find("reports")->array[0].object) {
        for (const char* admin : {"notes", "priority", "labels", "duplicate_of", "player_id", "install_id", "address"}) CHECK(field.first != admin);
    }
}

constexpr Scenario kScenarios[] = {
    {1, "today's service: statuses, test requests and answers, as recorded", TodaysAnswers},
    {2, "the service of 0.1.0, as recorded", EarlierServiceAnswers},
    {3, "an answer holds the claim, the request, the result and two versions", WhatAnAnswerHolds},
    {4, "answers that fail, and replies about something else", FailedAnswers},
    {5, "an answer belongs to one request; a new request asks again", RequestsAndRevisions},
    {6, "a new message is a reply, a new status is an update", RepliesAndUpdates},
    {7, "the notice leads to unread replies first", NoticeOrder},
    {8, "answers, unread replies and deleted reports across restarts", AcrossRestarts},
    {9, "a report deleted online stays here, marked", DeletedOnline},
    {10, "a reply lost after the service kept the answer", LostReply},
    {11, "bug_reports.json of 0.1.0 opens whole", LegacyFile},
    {12, "0.1.0 opens and saves this launcher's file, and back", ReopenedByLegacy},
    {13, "launcher 0.1.0 with today's service", LegacyLauncherTodaysService},
    {14, "counter-proof: the new status in the file makes 0.1.0 drop the report", WithoutTheSavedStatus},
    {15, "no receipt, message or description in the log, nothing of the developer's in the file", NothingPrivate},
};

} // namespace

int main() { return RunScenarios("bug report feedback", kScenarios); }
